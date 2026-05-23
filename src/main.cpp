// PriceViewer - Win32 GUI メインアプリケーション
// price.py + json_edit.py + jsonl一括まとめ.py の全機能をC++/Win32で移植

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <thread>
#include <mutex>
#include <atomic>
#include <functional>
#include <algorithm>
#include <sstream>
#include <fstream>
#include <filesystem>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#include "price_data.h"
#include "../res/resource.h"

namespace fs = std::filesystem;

// ---------- ユーティリティ ----------

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int sz = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring ws(sz, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &ws[0], sz);
    return ws;
}

static std::string WideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return "";
    int sz = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    std::string s(sz, 0);
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), &s[0], sz, nullptr, nullptr);
    return s;
}

// 数値をカンマ区切り文字列に
static std::wstring FormatNumber(size_t n) {
    std::wstring s = std::to_wstring(n);
    std::wstring result;
    int count = 0;
    for (int i = (int)s.size() - 1; i >= 0; --i) {
        if (count > 0 && count % 3 == 0) result = L',' + result;
        result = s[i] + result;
        ++count;
    }
    return result;
}

// ---------- パネルウィンドウクラス ----------
// サイドバー・メインエリア用の子ウィンドウクラス
// WM_COMMAND/WM_NOTIFY/WM_CTLCOLORSTATIC を親ウィンドウに転送する

static LRESULT CALLBACK PanelWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_DRAWITEM:
    case WM_XBUTTONDOWN:
        return SendMessageW(GetParent(hWnd), msg, wParam, lParam);
    case WM_ERASEBKGND:
    case WM_PRINTCLIENT: {
        HBRUSH hBrush = (HBRUSH)GetClassLongPtrW(hWnd, GCLP_HBRBACKGROUND);
        if (hBrush) {
            HDC hdc = (HDC)wParam;
            RECT rc;
            GetClientRect(hWnd, &rc);
            FillRect(hdc, &rc, hBrush);
            return (msg == WM_ERASEBKGND) ? 1 : 0;
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ---------- アプリケーション定数 ----------

static const int WINDOW_WIDTH = 1200;
static const int WINDOW_HEIGHT = 700;
static const int SIDEBAR_WIDTH = 210;
static const int ITEMS_PER_PAGE = 20;

// コントロールID
enum ControlID {
    ID_HOME_BTN = 1001,
    ID_ADD_CATEGORY_BTN,
    ID_REFRESH_BTN,
    ID_BACK_BTN,
    ID_FIRST_PAGE_BTN,
    ID_PREV_PAGE_BTN,
    ID_NEXT_PAGE_BTN,
    ID_LAST_PAGE_BTN,
    ID_ITEM_SEARCH_EDIT,
    ID_OPTION_SEARCH_EDIT,
    ID_LISTVIEW_MAIN,
    ID_CATEGORY_DESC,
    ID_CATEGORY_BTN_BASE = 2000,    // 2000+
    ID_OPTCAT_BTN_BASE = 3000,      // 3000+
    ID_SEARCH_RESULT_BASE = 4000,   // 4000+ (アイテム検索結果ラベル)
    ID_OPT_SEARCH_RESULT_BASE = 4100, // 4100+ (オプション検索結果ラベル)
    // カテゴリ編集ダイアログ
    ID_CE_RADIO_ITEMS = 5001,
    ID_CE_RADIO_OPTIONS,
    ID_CE_CATEGORY_COMBO,
    ID_CE_NEW_CATEGORY_EDIT,
    ID_CE_ITEM_TEXT,
    ID_CE_SAVE_BTN,
};

// カスタムメッセージ
#define WM_APP_DATA_LOADED (WM_APP + 1)
#define WM_APP_MERGE_DONE  (WM_APP + 2)

// ---------- ビュー状態 ----------

enum ViewType {
    VIEW_LOADING,
    VIEW_HOME,
    VIEW_CATEGORY,
    VIEW_OPTION_CATEGORY,
    VIEW_ITEM_DETAIL,
    VIEW_OPTION_DETAIL,
};

struct ViewState {
    ViewType type = VIEW_HOME;
    std::string category;
    std::string optionCategory;
    std::string item;

    bool operator!=(const ViewState& o) const {
        return type != o.type || category != o.category || optionCategory != o.optionCategory || item != o.item;
    }
};

// ---------- PriceViewerApp クラス ----------

class PriceViewerApp {
public:
    HINSTANCE hInstance;
    HWND hMainWnd = nullptr;
    HWND hSidebar = nullptr;
    HWND hMainArea = nullptr;
    HWND hStatusLabel = nullptr;
    HICON hAppIcon = nullptr;
    HFONT hFontNormal = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontTitle = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hSidebarBrush = nullptr;
    HBRUSH hSearchBgBrush = nullptr;
    HWND hSearchContainer = nullptr;

    // データ
    PriceDataStore dataStore;
    Categories categories;
    std::wstring appDir;
    std::wstring dataDir; // ログ/露店価格
    std::wstring categoriesPath;
    std::wstring mergedJsonlPath;

    // 状態管理
    ViewType currentView = VIEW_LOADING;
    std::string selectedCategory;
    std::string selectedOptionCategory;
    std::string selectedItem;
    std::vector<ViewState> navigationHistory;
    int currentPage = 0;
    int totalItems = 0;
    std::vector<const TradeRecord*> currentData;

    std::atomic<bool> dataLoaded{false};
    std::atomic<bool> heavyLoadingDone{false};
    MergeResult mergeResult;

    // GUIコントロール群（動的に作成・破棄）
    std::vector<HWND> mainAreaControls;
    std::vector<HWND> sidebarCategoryButtons;
    std::vector<HWND> sidebarOptionButtons;
    HWND hListView = nullptr;
    HWND hItemSearchEdit = nullptr;
    HWND hOptionSearchEdit = nullptr;
    std::vector<HWND> searchResultLabels;

    // 検索結果データ
    std::vector<std::string> itemSearchResults;
    std::vector<std::string> optionSearchResults;

    // カテゴリ編集ダイアログ
    HWND hCategoryEditDlg = nullptr;

    // ---------- 初期化 ----------

    bool init(HINSTANCE hInst) {
        hInstance = hInst;

        // アプリディレクトリ
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        appDir = fs::path(exePath).parent_path().wstring();

        // 親ディレクトリ→ログ/露店価格
        fs::path parentDir = fs::path(appDir).parent_path();
        dataDir = (parentDir / L"\x30ED\x30B0" / L"\x9732\x5E97\x4FA1\x683C").wstring(); // ログ/露店価格

        categoriesPath = (fs::path(appDir) / L"categories.json").wstring();
        mergedJsonlPath = (fs::path(dataDir) / L"merged_output.jsonl").wstring();

        // アイコンロード
        hAppIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));

        // フォント作成
        hFontNormal = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
        hFontBold = CreateFontW(-14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
        hFontTitle = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
        hFontSmall = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");

        // サイドバー用ブラシ
        hSidebarBrush = CreateSolidBrush(RGB(232, 235, 240)); // #E8EBF0 cool blue-gray

        // パネルクラス登録（サイドバー用：灰色背景）
        WNDCLASSEXW wcSidebar = {};
        wcSidebar.cbSize = sizeof(wcSidebar);
        wcSidebar.style = CS_HREDRAW | CS_VREDRAW;
        wcSidebar.lpfnWndProc = PanelWndProc;
        wcSidebar.hInstance = hInstance;
        wcSidebar.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wcSidebar.hbrBackground = hSidebarBrush;
        wcSidebar.lpszClassName = L"PriceViewerSidebarPanel";
        RegisterClassExW(&wcSidebar);

        // パネルクラス登録（メインエリア用：白背景）
        WNDCLASSEXW wcMain = {};
        wcMain.cbSize = sizeof(wcMain);
        wcMain.style = CS_HREDRAW | CS_VREDRAW;
        wcMain.lpfnWndProc = PanelWndProc;
        wcMain.hInstance = hInstance;
        wcMain.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wcMain.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wcMain.lpszClassName = L"PriceViewerMainPanel";
        RegisterClassExW(&wcMain);

        // パネルクラス登録（検索コンテナ用：#F0F2F5背景）
        hSearchBgBrush = CreateSolidBrush(RGB(240, 242, 245)); // #F0F2F5 subtle gray
        WNDCLASSEXW wcSearch = {};
        wcSearch.cbSize = sizeof(wcSearch);
        wcSearch.style = CS_HREDRAW | CS_VREDRAW;
        wcSearch.lpfnWndProc = PanelWndProc;
        wcSearch.hInstance = hInstance;
        wcSearch.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wcSearch.hbrBackground = hSearchBgBrush;
        wcSearch.lpszClassName = L"PriceViewerSearchPanel";
        RegisterClassExW(&wcSearch);

        // CommonControls初期化
        INITCOMMONCONTROLSEX icex = { sizeof(icex), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES };
        InitCommonControlsEx(&icex);

        return true;
    }

    void cleanup() {
        if (hFontNormal) DeleteObject(hFontNormal);
        if (hFontBold) DeleteObject(hFontBold);
        if (hFontTitle) DeleteObject(hFontTitle);
        if (hFontSmall) DeleteObject(hFontSmall);
        if (hSidebarBrush) DeleteObject(hSidebarBrush);
        if (hSearchBgBrush) DeleteObject(hSearchBgBrush);
        if (hAppIcon) DestroyIcon(hAppIcon);
    }

    // ---------- ウィンドウ作成 ----------

    bool createMainWindow() {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = MainWndProc;
        wc.hInstance = hInstance;
        wc.hIcon = hAppIcon;
        wc.hIconSm = hAppIcon;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = L"PriceViewerMainClass";
        RegisterClassExW(&wc);

        // 画面中央
        int screenW = GetSystemMetrics(SM_CXSCREEN);
        int screenH = GetSystemMetrics(SM_CYSCREEN);
        int x = (screenW - WINDOW_WIDTH) / 2;
        int y = (screenH - WINDOW_HEIGHT) / 2;

        hMainWnd = CreateWindowExW(0, L"PriceViewerMainClass",
            L"\x30A2\x30A4\x30C6\x30E0\x4FA1\x683C\x8ABF\x67FB", // アイテム価格調査
            WS_OVERLAPPEDWINDOW,
            x, y, WINDOW_WIDTH, WINDOW_HEIGHT,
            nullptr, nullptr, hInstance, this);

        if (!hMainWnd) return false;

        // アイコン設定
        SendMessageW(hMainWnd, WM_SETICON, ICON_BIG, (LPARAM)hAppIcon);
        SendMessageW(hMainWnd, WM_SETICON, ICON_SMALL, (LPARAM)hAppIcon);

        ShowWindow(hMainWnd, SW_SHOW);
        UpdateWindow(hMainWnd);
        return true;
    }

    // ---------- メインレイアウト構築 ----------

    void buildLayout() {
        RECT rc;
        GetClientRect(hMainWnd, &rc);

        // サイドバー（カスタムパネルクラス使用）
        hSidebar = CreateWindowExW(0, L"PriceViewerSidebarPanel", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            0, 0, SIDEBAR_WIDTH, rc.bottom,
            hMainWnd, nullptr, hInstance, nullptr);

        // メインエリア（カスタムパネルクラス使用）
        hMainArea = CreateWindowExW(0, L"PriceViewerMainPanel", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            SIDEBAR_WIDTH + 6, 0, rc.right - SIDEBAR_WIDTH - 6, rc.bottom,
            hMainWnd, nullptr, hInstance, nullptr);

        buildSidebar();
        showLoading();
    }

    void buildSidebar() {
        int y = 10;
        int btnW = SIDEBAR_WIDTH - 20;
        int btnH = 28;

        // HOMEボタン
        HWND hHome = CreateWindowExW(0, L"BUTTON", L"\U0001F3E0 HOME",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, y, btnW, btnH, hSidebar, (HMENU)(INT_PTR)ID_HOME_BTN, hInstance, nullptr);
        SendMessageW(hHome, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        y += btnH + 5;

        // カテゴリー追加ボタン
        HWND hAdd = CreateWindowExW(0, L"BUTTON", L"\u2795 \x30AB\x30C6\x30B4\x30EA\x30FC\x8FFD\x52A0", // ➕ カテゴリー追加
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, y, btnW, btnH, hSidebar, (HMENU)(INT_PTR)ID_ADD_CATEGORY_BTN, hInstance, nullptr);
        SendMessageW(hAdd, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        y += btnH + 5;

        // カテゴリ更新ボタン
        HWND hRef = CreateWindowExW(0, L"BUTTON", L"\U0001F504 \x30AB\x30C6\x30B4\x30EA\x66F4\x65B0", // 🔄 カテゴリ更新
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, y, btnW, btnH, hSidebar, (HMENU)(INT_PTR)ID_REFRESH_BTN, hInstance, nullptr);
        SendMessageW(hRef, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        y += btnH + 10;

        // 区切り線（STATIC）
        HWND hSep = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_ETCHEDHORZ,
            10, y, btnW, 2, hSidebar, nullptr, hInstance, nullptr);
        y += 10;

        // カテゴリラベル
        HWND hCatLabel = CreateWindowExW(0, L"STATIC", L"\x30AB\x30C6\x30B4\x30EA", // カテゴリ
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            10, y, btnW, 20, hSidebar, nullptr, hInstance, nullptr);
        SendMessageW(hCatLabel, WM_SETFONT, (WPARAM)hFontBold, TRUE);
        y += 25;

        // カテゴリボタンエリア開始Y位置を記憶
        int catStartY = y;

        // カテゴリボタン（2列グリッド）
        int halfW = (btnW - 2) / 2;
        int idx = 0;
        for (auto& [catName, items] : categories.items) {
            int row = idx / 2;
            int col = idx % 2;
            int bx = 10 + col * (halfW + 2);
            int by = catStartY + row * (btnH + 2);

            std::wstring wname = Utf8ToWide(catName);
            HWND hBtn = CreateWindowExW(0, L"BUTTON", wname.c_str(),
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                bx, by, halfW, btnH - 2,
                hSidebar, (HMENU)(INT_PTR)(ID_CATEGORY_BTN_BASE + idx), hInstance, nullptr);
            SendMessageW(hBtn, WM_SETFONT, (WPARAM)hFontSmall, TRUE);
            sidebarCategoryButtons.push_back(hBtn);
            idx++;
        }
        y = catStartY + ((idx + 1) / 2) * (btnH + 2) + 10;

        // オプションカテゴリラベル
        HWND hOptLabel = CreateWindowExW(0, L"STATIC",
            L"\x30AA\x30D7\x30B7\x30E7\x30F3\x30AB\x30C6\x30B4\x30EA", // オプションカテゴリ
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            10, y, btnW, 20, hSidebar, nullptr, hInstance, nullptr);
        SendMessageW(hOptLabel, WM_SETFONT, (WPARAM)hFontBold, TRUE);
        y += 25;

        int optStartY = y;
        idx = 0;
        for (auto& [catName, opts] : categories.options) {
            int row = idx / 2;
            int col = idx % 2;
            int bx = 10 + col * (halfW + 2);
            int by = optStartY + row * (btnH + 2);

            std::wstring wname = Utf8ToWide(catName);
            HWND hBtn = CreateWindowExW(0, L"BUTTON", wname.c_str(),
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                bx, by, halfW, btnH - 2,
                hSidebar, (HMENU)(INT_PTR)(ID_OPTCAT_BTN_BASE + idx), hInstance, nullptr);
            SendMessageW(hBtn, WM_SETFONT, (WPARAM)hFontSmall, TRUE);
            sidebarOptionButtons.push_back(hBtn);
            idx++;
        }
    }

    // ---------- メインエリア操作 ----------

    void clearMainArea() {
        for (HWND h : mainAreaControls) {
            if (IsWindow(h)) DestroyWindow(h);
        }
        mainAreaControls.clear();
        searchResultLabels.clear();
        hListView = nullptr;
        hItemSearchEdit = nullptr;
        hOptionSearchEdit = nullptr;
        hSearchContainer = nullptr;
        // 子ウィンドウを全て破棄
        HWND child = GetWindow(hMainArea, GW_CHILD);
        while (child) {
            HWND next = GetWindow(child, GW_HWNDNEXT);
            DestroyWindow(child);
            child = next;
        }
    }

    HWND addLabel(int x, int y, int w, int h, const std::wstring& text, HFONT font = nullptr, DWORD style = SS_LEFT) {
        HWND hw = CreateWindowExW(0, L"STATIC", text.c_str(),
            WS_CHILD | WS_VISIBLE | style,
            x, y, w, h, hMainArea, nullptr, hInstance, nullptr);
        SendMessageW(hw, WM_SETFONT, (WPARAM)(font ? font : hFontNormal), TRUE);
        mainAreaControls.push_back(hw);
        return hw;
    }

    HWND addButton(int x, int y, int w, int h, const std::wstring& text, int id) {
        HWND hw = CreateWindowExW(0, L"BUTTON", text.c_str(),
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            x, y, w, h, hMainArea, (HMENU)(INT_PTR)id, hInstance, nullptr);
        SendMessageW(hw, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        mainAreaControls.push_back(hw);
        return hw;
    }

    HWND addEdit(int x, int y, int w, int h, int id, DWORD exStyle = 0) {
        HWND hw = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | exStyle,
            x, y, w, h, hMainArea, (HMENU)(INT_PTR)id, hInstance, nullptr);
        SendMessageW(hw, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        mainAreaControls.push_back(hw);
        return hw;
    }

    HWND addListView(int x, int y, int w, int h, int id) {
        HWND hw = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            x, y, w, h, hMainArea, (HMENU)(INT_PTR)id, hInstance, nullptr);
        ListView_SetExtendedListViewStyle(hw, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
        SendMessageW(hw, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        mainAreaControls.push_back(hw);
        hListView = hw;
        return hw;
    }

    // クリック可能なラベル（リンク風）
    HWND addClickLabel(int x, int y, int w, int h, const std::wstring& text, int id) {
        HWND hw = CreateWindowExW(0, L"STATIC", text.c_str(),
            WS_CHILD | WS_VISIBLE | SS_NOTIFY | SS_LEFT,
            x, y, w, h, hMainArea, (HMENU)(INT_PTR)id, hInstance, nullptr);
        SendMessageW(hw, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        mainAreaControls.push_back(hw);
        searchResultLabels.push_back(hw);
        return hw;
    }

    // ---------- Loading画面 ----------

    void showLoading() {
        clearMainArea();
        currentView = VIEW_LOADING;
        RECT rc;
        GetClientRect(hMainArea, &rc);
        int cx = rc.right / 2;

        addLabel(cx - 150, 100, 300, 30, L"\x30A2\x30A4\x30C6\x30E0\x4FA1\x683C\x8ABF\x67FB", hFontTitle, SS_CENTER); // アイテム価格調査
        hStatusLabel = addLabel(cx - 150, 180, 300, 25, L"\x8D77\x52D5\x4E2D...", hFontNormal, SS_CENTER); // 起動中...
    }

    void updateStatusText(const std::wstring& text) {
        if (hStatusLabel && IsWindow(hStatusLabel))
            SetWindowTextW(hStatusLabel, text.c_str());
    }

    // ---------- HOME画面 ----------

    void showHome(bool addHistory = true) {
        if (!dataLoaded) return;

        if (addHistory && currentView != VIEW_HOME) {
            ViewState vs = { currentView, selectedCategory, selectedOptionCategory, selectedItem };
            addToHistory(vs);
        }

        currentView = VIEW_HOME;
        selectedCategory.clear();
        selectedOptionCategory.clear();
        selectedItem.clear();
        clearMainArea();

        RECT rc;
        GetClientRect(hMainArea, &rc);
        int areaW = rc.right;
        int cx = areaW / 2;
        int y = 15;

        // タイトル
        addLabel(cx - 200, y, 400, 30, L"\x30A2\x30A4\x30C6\x30E0\x4FA1\x683C\x8ABF\x67FB", hFontTitle, SS_CENTER);
        y += 45;

        // 検索エリア枠（カスタムパネル bg=#f8f8f8）
        int searchBoxW = areaW - 40;
        int searchBoxH = 280;
        hSearchContainer = CreateWindowExW(WS_EX_CLIENTEDGE, L"PriceViewerSearchPanel", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            20, y, searchBoxW, searchBoxH, hMainArea, nullptr, hInstance, nullptr);
        mainAreaControls.push_back(hSearchContainer);

        // --- 以下、hSearchContainer内部（座標は相対座標） ---
        int innerW = searchBoxW - 4; // WS_EX_CLIENTEDGE分
        int sy = 10;

        // 検索機能の説明
        auto addSearchLabel = [&](int sx, int ssy, int sw, int sh, const wchar_t* text, HFONT font, DWORD style = SS_LEFT) -> HWND {
            HWND hw = CreateWindowExW(0, L"STATIC", text,
                WS_CHILD | WS_VISIBLE | style,
                sx, ssy, sw, sh, hSearchContainer, nullptr, hInstance, nullptr);
            SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
            mainAreaControls.push_back(hw);
            return hw;
        };

        addSearchLabel(10, sy, innerW - 20, 22,
            L"\u25A0 \x691C\x7D22\x6A5F\x80FD\x306E\x4F7F\x3044\x65B9", hFontBold); // ■ 検索機能の使い方
        sy += 25;
        addSearchLabel(10, sy, innerW - 20, 80,
            L"\x2022 \x6700\x5927" L"10\x4EF6\x307E\x3067\x5019\x88DC\x3092\x8868\x793A\r\n"
            L"\x2022 \x5B8C\x5168\x4E00\x81F4 \u2192 \x524D\x65B9\x4E00\x81F4 \u2192 \x90E8\x5206\x4E00\x81F4\x306E\x512A\x5148\x9806\x4F4D\r\n"
            L"\x2022 \x5404\x5019\x88DC\x3092\x30AF\x30EA\x30C3\x30AF\x3067\x8A73\x7D30\x753B\x9762\x306B\x9077\x79FB\r\n"
            L"\x2022 \x691C\x7D22\x4F8B\xFF1A\x300C\x62B5\x6297\x300D\x5165\x529B \u2192 \x300C\x7570\x5E38\x62B5\x6297\x300D\x300C\x9B54\x6CD5\x62B5\x6297\x300D\x300C\x706B\x62B5\x6297\x300D\x306A\x3069\x8907\x6570\x8868\x793A",
            hFontNormal);
        sy += 85;

        // 検索入力（横並び）
        int leftX = 30;
        int rightX = innerW / 2 + 10;
        int editW = innerW / 2 - 50;

        addSearchLabel(leftX, sy, 100, 22, L"\x30A2\x30A4\x30C6\x30E0\x540D", hFontNormal); // アイテム名
        addSearchLabel(rightX, sy, 120, 22, L"\x30AA\x30D7\x30B7\x30E7\x30F3\x540D", hFontNormal); // オプション名
        sy += 24;

        hItemSearchEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            leftX, sy, editW, 24, hSearchContainer, (HMENU)(INT_PTR)ID_ITEM_SEARCH_EDIT, hInstance, nullptr);
        SendMessageW(hItemSearchEdit, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        mainAreaControls.push_back(hItemSearchEdit);

        hOptionSearchEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            rightX, sy, editW, 24, hSearchContainer, (HMENU)(INT_PTR)ID_OPTION_SEARCH_EDIT, hInstance, nullptr);
        SendMessageW(hOptionSearchEdit, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        mainAreaControls.push_back(hOptionSearchEdit);

        // 検索結果エリアはsy+30以降にhSearchContainer内に動的追加される

        y += searchBoxH + 10;

        // 説明
        addLabel(20, y, areaW - 40, 22,
            L"\x691C\x7D22\x30DC\x30C3\x30AF\x30B9\x306B\x5165\x529B\x3059\x308B\x304B\x3001\x5DE6\x5074\x306E\x30E1\x30CB\x30E5\x30FC\x304B\x3089\x30AB\x30C6\x30B4\x30EA\x3092\x9078\x629E\x3057\x3066\x304F\x3060\x3055\x3044\x3002",
            hFontNormal, SS_CENTER);
        // 検索ボックスに入力するか、左側のメニューからカテゴリを選択してください。
        y += 25;

        // カテゴリの説明（#666666 テキスト）
        HWND hCatDesc = CreateWindowExW(0, L"STATIC",
            L"\x30AB\x30C6\x30B4\x30EA\x306F\x691C\x7D22\x3068\x306F\x9055\x3044\x3001\x81EA\x5206\x304C\x3088\x304F\x898B\x308B\x9805\x76EE\x3092\x7D5E\x308A\x8FBC\x3080\x305F\x3081\x306E\x3082\x306E\x3067\x3001\r\n"
            L"\x30AB\x30C6\x30B4\x30EA\x8FFD\x52A0\x3067\x81EA\x7531\x306B\x8A2D\x5B9A\x3067\x304D\x307E\x3059\x3002",
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            20, y, areaW - 40, 40, hMainArea, (HMENU)(INT_PTR)ID_CATEGORY_DESC, hInstance, nullptr);
        SendMessageW(hCatDesc, WM_SETFONT, (WPARAM)hFontSmall, TRUE);
        mainAreaControls.push_back(hCatDesc);
        // カテゴリは検索とは違い、自分がよく見る項目を絞り込むためのもので、
        // カテゴリ追加で自由に設定できます。
        y += 50;

        // 統計情報
        if (!dataStore.records.empty()) {
            std::wstring stats = L"\x7DCF\x30EC\x30B3\x30FC\x30C9\x6570: " + FormatNumber(dataStore.totalRecords()) + L"\r\n"
                L"\x7A2E\x985E\x5225\x30A2\x30A4\x30C6\x30E0\x6570: " + FormatNumber(dataStore.uniqueItemCount());
            // 総レコード数: X / 種類別アイテム数: Y
            addLabel(cx - 200, y, 400, 45, stats, hFontNormal, SS_CENTER);
        }
    }

    // ---------- カテゴリ一覧表示 ----------

    void showCategory(const std::string& category, bool addHistory = true) {
        if (!dataLoaded) return;

        if (addHistory) {
            ViewState vs = { currentView, selectedCategory, selectedOptionCategory, selectedItem };
            addToHistory(vs);
        }

        currentView = VIEW_CATEGORY;
        selectedCategory = category;
        clearMainArea();

        RECT rc;
        GetClientRect(hMainArea, &rc);
        int areaW = rc.right;
        int y = 10;

        // タイトル
        std::wstring title = L"\x30AB\x30C6\x30B4\x30EA: " + Utf8ToWide(category); // カテゴリ:
        addLabel(10, y, areaW - 20, 28, title, hFontBold);
        y += 32;

        // 操作説明
        addLabel(10, y, areaW - 20, 40,
            L"\u25A0 \x30A2\x30A4\x30C6\x30E0\x540D\x3092\x30C0\x30D6\x30EB\x30AF\x30EA\x30C3\x30AF\x3067\x8A73\x7D30\x8868\x793A\r\n"
            L"\u25A0 \x76F4\x8FD1\x30C7\x30FC\x30BF\x306E" L"5\x4EF6\x3092\x65B0\x3057\x3044\x3082\x306E\x304B\x3089" L"1-5\x3067\x8868\x793A\x3057\x3066\x3044\x307E\x3059",
            hFontSmall);
        // ■ アイテム名をダブルクリックで詳細表示
        // ■ 直近データの5件を新しいものから1-5で表示しています
        y += 45;

        auto it = findIn(categories.items, category);
        if (it == categories.items.end() || it->second.empty()) {
            addLabel(10, y, areaW - 20, 25,
                L"\x3053\x306E\x30AB\x30C6\x30B4\x30EA\x306B\x306F\x30A2\x30A4\x30C6\x30E0\x304C\x767B\x9332\x3055\x308C\x3066\x3044\x307E\x305B\x3093\x3002",
                hFontNormal);
            return;
        }

        // ListView作成
        HWND hLV = addListView(0, y, areaW, rc.bottom - y, ID_LISTVIEW_MAIN);

        // カラム設定
        auto addCol = [&](int idx, const wchar_t* text, int width) {
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = LVCFMT_LEFT;
            col.cx = width;
            col.pszText = (LPWSTR)text;
            ListView_InsertColumn(hLV, idx, &col);
        };

        addCol(0, L"\x30A2\x30A4\x30C6\x30E0\x540D", 200); // アイテム名
        addCol(1, L"\x30ED\x30B0" L"1", 140); // ログ1
        addCol(2, L"\x30ED\x30B0" L"2", 140);
        addCol(3, L"\x30ED\x30B0" L"3", 140);
        addCol(4, L"\x30ED\x30B0" L"4", 140);
        addCol(5, L"\x30ED\x30B0" L"5", 140);

        // データ挿入
        int row = 0;
        for (auto& itemName : it->second) {
            auto filtered = dataStore.filterByItemName(itemName);

            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT;
            lvi.iItem = row;
            lvi.iSubItem = 0;
            std::wstring wname = Utf8ToWide(itemName);
            lvi.pszText = (LPWSTR)wname.c_str();
            ListView_InsertItem(hLV, &lvi);

            for (int i = 0; i < 5; ++i) {
                std::wstring logText = L"-";
                if (i < (int)filtered.size()) {
                    logText = Utf8ToWide(filtered[i]->shortLog());
                }
                ListView_SetItemText(hLV, row, i + 1, (LPWSTR)logText.c_str());
            }
            row++;
        }
    }

    // ---------- オプションカテゴリ表示 ----------

    void showOptionCategory(const std::string& optCategory, bool addHistory = true) {
        if (!dataLoaded) return;

        if (addHistory) {
            ViewState vs = { currentView, selectedCategory, selectedOptionCategory, selectedItem };
            addToHistory(vs);
        }

        currentView = VIEW_OPTION_CATEGORY;
        selectedOptionCategory = optCategory;
        clearMainArea();

        RECT rc;
        GetClientRect(hMainArea, &rc);
        int areaW = rc.right;
        int y = 10;

        std::wstring title = L"\x30AA\x30D7\x30B7\x30E7\x30F3\x30AB\x30C6\x30B4\x30EA: " + Utf8ToWide(optCategory);
        addLabel(10, y, areaW - 20, 28, title, hFontBold);
        y += 32;

        addLabel(10, y, areaW - 20, 40,
            L"\u25A0 \x30AA\x30D7\x30B7\x30E7\x30F3\x540D\x3092\x30C0\x30D6\x30EB\x30AF\x30EA\x30C3\x30AF\x3067\x8A73\x7D30\x8868\x793A\r\n"
            L"\u25A0 \x76F4\x8FD1\x30C7\x30FC\x30BF\x306E" L"5\x4EF6\x3092\x65B0\x3057\x3044\x3082\x306E\x304B\x3089" L"1-5\x3067\x8868\x793A\x3057\x3066\x3044\x307E\x3059",
            hFontSmall);
        y += 45;

        auto it = findIn(categories.options, optCategory);
        if (it == categories.options.end() || it->second.empty()) {
            addLabel(10, y, areaW - 20, 25,
                L"\x3053\x306E\x30AB\x30C6\x30B4\x30EA\x306B\x306F\x30AA\x30D7\x30B7\x30E7\x30F3\x304C\x767B\x9332\x3055\x308C\x3066\x3044\x307E\x305B\x3093\x3002",
                hFontNormal);
            return;
        }

        HWND hLV = addListView(0, y, areaW, rc.bottom - y, ID_LISTVIEW_MAIN);

        auto addCol = [&](int idx, const wchar_t* text, int width) {
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = LVCFMT_LEFT;
            col.cx = width;
            col.pszText = (LPWSTR)text;
            ListView_InsertColumn(hLV, idx, &col);
        };

        addCol(0, L"\x30AA\x30D7\x30B7\x30E7\x30F3\x540D", 200); // オプション名
        addCol(1, L"\x4FA1\x683C" L"1", 140); // 価格1
        addCol(2, L"\x4FA1\x683C" L"2", 140);
        addCol(3, L"\x4FA1\x683C" L"3", 140);
        addCol(4, L"\x4FA1\x683C" L"4", 140);
        addCol(5, L"\x4FA1\x683C" L"5", 140);

        int row = 0;
        for (auto& optName : it->second) {
            auto filtered = dataStore.filterByOption(optName);

            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT;
            lvi.iItem = row;
            lvi.iSubItem = 0;
            std::wstring wname = Utf8ToWide(optName);
            lvi.pszText = (LPWSTR)wname.c_str();
            ListView_InsertItem(hLV, &lvi);

            for (int i = 0; i < 5; ++i) {
                std::wstring priceText = L"-";
                if (i < (int)filtered.size()) {
                    priceText = Utf8ToWide(filtered[i]->formattedPrice());
                }
                ListView_SetItemText(hLV, row, i + 1, (LPWSTR)priceText.c_str());
            }
            row++;
        }
    }

    // ---------- アイテム詳細表示 ----------

    void showItemDetail(const std::string& itemName, bool addHistory = true) {
        if (addHistory) {
            ViewState vs = { currentView, selectedCategory, selectedOptionCategory, selectedItem };
            addToHistory(vs);
        }

        currentView = VIEW_ITEM_DETAIL;
        selectedItem = itemName;
        currentPage = 0;

        auto filtered = dataStore.filterByItemName(itemName);
        currentData.clear();
        for (auto* p : filtered) currentData.push_back(p);
        totalItems = (int)currentData.size();

        displayItemDetailPage();
    }

    void displayItemDetailPage() {
        clearMainArea();

        RECT rc;
        GetClientRect(hMainArea, &rc);
        int areaW = rc.right;
        int y = 5;

        // 戻るボタン
        addButton(10, y, 80, 26, L"\u2190 \x623B\x308B", ID_BACK_BTN); // ← 戻る
        y += 32;

        // タイトル
        std::wstring title = L"\x8A73\x7D30: " + Utf8ToWide(selectedItem); // 詳細:
        addLabel(10, y, areaW - 20, 28, title, hFontBold);
        y += 32;

        if (currentData.empty()) {
            addLabel(10, y, areaW - 20, 25,
                L"\x3053\x306E\x30A2\x30A4\x30C6\x30E0\x306E\x8A73\x7D30\x30C7\x30FC\x30BF\x306F\x3042\x308A\x307E\x305B\x3093\x3002",
                hFontNormal);
            return;
        }

        int totalPages = (totalItems - 1) / ITEMS_PER_PAGE + 1;
        std::wstring pageInfo = L"\x30DA\x30FC\x30B8 " + std::to_wstring(currentPage + 1)
            + L"/" + std::to_wstring(totalPages)
            + L" (\x5168" + std::to_wstring(totalItems) + L"\x4EF6)";
        // ページ X/Y (全Z件)
        addLabel(10, y, 300, 22, pageInfo, hFontNormal);
        y += 28;

        // ページングボタン
        int bx = 10;
        HWND hFirst = addButton(bx, y, 110, 26, L"\u2190\u2190 1\x30DA\x30FC\x30B8\x76EE", ID_FIRST_PAGE_BTN);
        bx += 115;
        HWND hPrev = addButton(bx, y, 80, 26, L"\u2190 \x524D\x3078", ID_PREV_PAGE_BTN);
        bx += 85;
        HWND hNext = addButton(bx, y, 80, 26, L"\x6B21\x3078 \u2192", ID_NEXT_PAGE_BTN);
        bx += 85;
        HWND hLast = addButton(bx, y, 140, 26, L"\x6700\x7D42\x30DA\x30FC\x30B8 \u2192\u2192", ID_LAST_PAGE_BTN);

        if (currentPage == 0) {
            EnableWindow(hFirst, FALSE);
            EnableWindow(hPrev, FALSE);
        }
        if (currentPage >= totalPages - 1) {
            EnableWindow(hNext, FALSE);
            EnableWindow(hLast, FALSE);
        }
        y += 32;

        // ListView
        HWND hLV = addListView(0, y, areaW, rc.bottom - y, ID_LISTVIEW_MAIN);

        auto addCol = [&](int idx, const wchar_t* text, int width) {
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = LVCFMT_LEFT;
            col.cx = width;
            col.pszText = (LPWSTR)text;
            ListView_InsertColumn(hLV, idx, &col);
        };

        addCol(0, L"\x65E5\x6642", 150);      // 日時
        addCol(1, L"\x500B\x6570", 80);        // 個数
        addCol(2, L"\x4FA1\x683C(\x7A2E\x5225)", 150); // 価格(種別)
        addCol(3, L"\x30AA\x30D7\x30B7\x30E7\x30F3", areaW - 380 - 30); // オプション

        int startIdx = currentPage * ITEMS_PER_PAGE;
        int endIdx = min(startIdx + ITEMS_PER_PAGE, totalItems);
        for (int i = startIdx; i < endIdx; ++i) {
            const TradeRecord* r = currentData[i];
            int row = i - startIdx;

            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT;
            lvi.iItem = row;
            lvi.iSubItem = 0;
            std::wstring wts = Utf8ToWide(r->formattedTimestamp());
            lvi.pszText = (LPWSTR)wts.c_str();
            ListView_InsertItem(hLV, &lvi);

            std::wstring wcount = std::to_wstring(r->item_count);
            ListView_SetItemText(hLV, row, 1, (LPWSTR)wcount.c_str());

            std::wstring wprice = Utf8ToWide(r->formattedPrice());
            ListView_SetItemText(hLV, row, 2, (LPWSTR)wprice.c_str());

            std::wstring wopts = Utf8ToWide(r->optionsString());
            ListView_SetItemText(hLV, row, 3, (LPWSTR)wopts.c_str());
        }
    }

    // ---------- オプション詳細表示 ----------

    void showOptionDetail(const std::string& optionName, bool addHistory = true) {
        if (addHistory) {
            ViewState vs = { currentView, selectedCategory, selectedOptionCategory, selectedItem };
            addToHistory(vs);
        }

        currentView = VIEW_OPTION_DETAIL;
        selectedItem = optionName;
        currentPage = 0;

        auto filtered = dataStore.filterByOption(optionName);
        currentData.clear();
        for (auto* p : filtered) currentData.push_back(p);
        totalItems = (int)currentData.size();

        displayOptionDetailPage();
    }

    void displayOptionDetailPage() {
        clearMainArea();

        RECT rc;
        GetClientRect(hMainArea, &rc);
        int areaW = rc.right;
        int y = 5;

        addButton(10, y, 80, 26, L"\u2190 \x623B\x308B", ID_BACK_BTN);
        y += 32;

        std::wstring title = L"\x8A73\x7D30: " + Utf8ToWide(selectedItem);
        addLabel(10, y, areaW - 20, 28, title, hFontBold);
        y += 32;

        if (currentData.empty()) {
            addLabel(10, y, areaW - 20, 25,
                L"\x3053\x306E\x30AA\x30D7\x30B7\x30E7\x30F3\x306E\x8A73\x7D30\x30C7\x30FC\x30BF\x306F\x3042\x308A\x307E\x305B\x3093\x3002",
                hFontNormal);
            return;
        }

        int totalPages = (totalItems - 1) / ITEMS_PER_PAGE + 1;
        std::wstring pageInfo = L"\x30DA\x30FC\x30B8 " + std::to_wstring(currentPage + 1)
            + L"/" + std::to_wstring(totalPages)
            + L" (\x5168" + std::to_wstring(totalItems) + L"\x4EF6)";
        addLabel(10, y, 300, 22, pageInfo, hFontNormal);
        y += 28;

        int bx = 10;
        HWND hFirst = addButton(bx, y, 110, 26, L"\u2190\u2190 1\x30DA\x30FC\x30B8\x76EE", ID_FIRST_PAGE_BTN);
        bx += 115;
        HWND hPrev = addButton(bx, y, 80, 26, L"\u2190 \x524D\x3078", ID_PREV_PAGE_BTN);
        bx += 85;
        HWND hNext = addButton(bx, y, 80, 26, L"\x6B21\x3078 \u2192", ID_NEXT_PAGE_BTN);
        bx += 85;
        HWND hLast = addButton(bx, y, 140, 26, L"\x6700\x7D42\x30DA\x30FC\x30B8 \u2192\u2192", ID_LAST_PAGE_BTN);

        if (currentPage == 0) {
            EnableWindow(hFirst, FALSE);
            EnableWindow(hPrev, FALSE);
        }
        if (currentPage >= totalPages - 1) {
            EnableWindow(hNext, FALSE);
            EnableWindow(hLast, FALSE);
        }
        y += 32;

        HWND hLV = addListView(0, y, areaW, rc.bottom - y, ID_LISTVIEW_MAIN);

        auto addCol = [&](int idx, const wchar_t* text, int width) {
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = LVCFMT_LEFT;
            col.cx = width;
            col.pszText = (LPWSTR)text;
            ListView_InsertColumn(hLV, idx, &col);
        };

        addCol(0, L"\x65E5\x6642", 150);      // 日時
        addCol(1, L"\x4FA1\x683C(\x7A2E\x5225)", 150); // 価格(種別)
        addCol(2, L"\x30A2\x30A4\x30C6\x30E0\x540D", 200); // アイテム名
        addCol(3, L"\x30AA\x30D7\x30B7\x30E7\x30F3", areaW - 500 - 30); // オプション

        int startIdx = currentPage * ITEMS_PER_PAGE;
        int endIdx = min(startIdx + ITEMS_PER_PAGE, totalItems);
        for (int i = startIdx; i < endIdx; ++i) {
            const TradeRecord* r = currentData[i];
            int row = i - startIdx;

            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT;
            lvi.iItem = row;
            lvi.iSubItem = 0;
            std::wstring wts = Utf8ToWide(r->formattedTimestamp());
            lvi.pszText = (LPWSTR)wts.c_str();
            ListView_InsertItem(hLV, &lvi);

            std::wstring wprice = Utf8ToWide(r->formattedPrice());
            ListView_SetItemText(hLV, row, 1, (LPWSTR)wprice.c_str());

            std::wstring witem = Utf8ToWide(r->item_name);
            ListView_SetItemText(hLV, row, 2, (LPWSTR)witem.c_str());

            std::wstring wopts = Utf8ToWide(r->optionsString());
            ListView_SetItemText(hLV, row, 3, (LPWSTR)wopts.c_str());
        }
    }

    // ---------- ナビゲーション ----------

    void addToHistory(const ViewState& vs) {
        if (navigationHistory.empty() || navigationHistory.back() != vs) {
            navigationHistory.push_back(vs);
            if (navigationHistory.size() > 20)
                navigationHistory.erase(navigationHistory.begin());
        }
    }

    void goBack() {
        if (!navigationHistory.empty()) {
            ViewState prev = navigationHistory.back();
            navigationHistory.pop_back();
            restoreState(prev);
        }
    }

    void restoreState(const ViewState& state) {
        switch (state.type) {
        case VIEW_HOME: showHome(false); break;
        case VIEW_CATEGORY: showCategory(state.category, false); break;
        case VIEW_OPTION_CATEGORY: showOptionCategory(state.optionCategory, false); break;
        case VIEW_ITEM_DETAIL: showItemDetail(state.item, false); break;
        case VIEW_OPTION_DETAIL: showOptionDetail(state.item, false); break;
        default: showHome(false); break;
        }
    }

    void changePage(int newPage) {
        int totalPages = (totalItems > 0) ? (totalItems - 1) / ITEMS_PER_PAGE + 1 : 1;
        if (newPage >= 0 && newPage < totalPages) {
            currentPage = newPage;
            if (currentView == VIEW_ITEM_DETAIL) displayItemDetailPage();
            else if (currentView == VIEW_OPTION_DETAIL) displayOptionDetailPage();
        }
    }

    // ---------- 検索処理 ----------

    void onItemSearchChange() {
        // まず古い検索結果ラベルを消す
        clearSearchResults();

        if (!hItemSearchEdit) return;
        wchar_t buf[256] = {};
        GetWindowTextW(hItemSearchEdit, buf, 255);
        std::string query = WideToUtf8(std::wstring(buf));
        if (query.empty()) return;

        itemSearchResults = dataStore.searchItems(query, 10);
        displaySearchResults(true);
    }

    void onOptionSearchChange() {
        clearSearchResults();

        if (!hOptionSearchEdit) return;
        wchar_t buf[256] = {};
        GetWindowTextW(hOptionSearchEdit, buf, 255);
        std::string query = WideToUtf8(std::wstring(buf));
        if (query.empty()) return;

        optionSearchResults = dataStore.searchOptions(query, 10);
        displaySearchResults(false);
    }

    void clearSearchResults() {
        for (HWND h : searchResultLabels) {
            if (IsWindow(h)) DestroyWindow(h);
        }
        searchResultLabels.clear();
    }

    void displaySearchResults(bool isItemSearch) {
        if (!hSearchContainer) return;

        RECT rc;
        GetClientRect(hSearchContainer, &rc);
        int innerW = rc.right;

        // 検索結果の表示位置（検索コンテナ内部、入力欄の下）
        int baseY = 10 + 25 + 85 + 24 + 30; // = 174
        int leftX = 30;
        int rightX = innerW / 2 + 10;

        auto addResultLabel = [&](int rx, int ry, int rw, int rh, const std::wstring& text, int id) {
            HWND hw = CreateWindowExW(0, L"STATIC", text.c_str(),
                WS_CHILD | WS_VISIBLE | SS_NOTIFY | SS_LEFT,
                rx, ry, rw, rh, hSearchContainer, (HMENU)(INT_PTR)id, hInstance, nullptr);
            SendMessageW(hw, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
            mainAreaControls.push_back(hw);
            searchResultLabels.push_back(hw);
        };

        if (isItemSearch) {
            if (itemSearchResults.empty()) {
                addResultLabel(leftX, baseY, 250, 18,
                    L"\x8A72\x5F53\x306A\x3057", // 該当なし
                    ID_SEARCH_RESULT_BASE);
                return;
            }
            for (int i = 0; i < (int)itemSearchResults.size(); ++i) {
                std::wstring text = L"\u2192 " + Utf8ToWide(itemSearchResults[i]);
                addResultLabel(leftX, baseY + i * 20, 300, 18, text, ID_SEARCH_RESULT_BASE + i);
            }
        } else {
            if (optionSearchResults.empty()) {
                addResultLabel(rightX, baseY, 250, 18,
                    L"\x8A72\x5F53\x306A\x3057",
                    ID_OPT_SEARCH_RESULT_BASE);
                return;
            }
            for (int i = 0; i < (int)optionSearchResults.size(); ++i) {
                std::wstring text = L"\u2192 " + Utf8ToWide(optionSearchResults[i]);
                addResultLabel(rightX, baseY + i * 20, 300, 18, text, ID_OPT_SEARCH_RESULT_BASE + i);
            }
        }
    }

    // ---------- カテゴリ更新 ----------

    void refreshCategories() {
        categories.items.clear();
        categories.options.clear();
        categories.loadFromFile(categoriesPath);

        // サイドバー再構築
        // 全子ウィンドウ破棄して再構築
        HWND child = GetWindow(hSidebar, GW_CHILD);
        while (child) {
            HWND next = GetWindow(child, GW_HWNDNEXT);
            DestroyWindow(child);
            child = next;
        }
        sidebarCategoryButtons.clear();
        sidebarOptionButtons.clear();
        buildSidebar();

        MessageBoxW(hMainWnd, L"\x30AB\x30C6\x30B4\x30EA\x3092\x66F4\x65B0\x3057\x307E\x3057\x305F\x3002", // カテゴリを更新しました。
            L"\x60C5\x5831", MB_OK | MB_ICONINFORMATION); // 情報
    }

    // ---------- カテゴリ編集ダイアログ ----------

    void openCategoryEditor() {
        if (hCategoryEditDlg && IsWindow(hCategoryEditDlg)) {
            SetForegroundWindow(hCategoryEditDlg);
            return;
        }

        // ダイアログウィンドウクラス
        static bool classRegistered = false;
        if (!classRegistered) {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.style = CS_HREDRAW | CS_VREDRAW;
            wc.lpfnWndProc = CategoryEditWndProc;
            wc.hInstance = hInstance;
            wc.hIcon = hAppIcon;
            wc.hIconSm = hAppIcon;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
            wc.lpszClassName = L"PriceViewerCatEditClass";
            RegisterClassExW(&wc);
            classRegistered = true;
        }

        int dlgW = 620;
        int dlgH = 520;
        RECT mainRc;
        GetWindowRect(hMainWnd, &mainRc);
        int x = mainRc.left + 50;
        int y = mainRc.top + 50;

        hCategoryEditDlg = CreateWindowExW(WS_EX_DLGMODALFRAME,
            L"PriceViewerCatEditClass",
            L"\x30AB\x30C6\x30B4\x30EA\x30FC\x8FFD\x52A0\x30C4\x30FC\x30EB", // カテゴリー追加ツール
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            x, y, dlgW, dlgH,
            hMainWnd, nullptr, hInstance, this);

        // アイコン設定
        SendMessageW(hCategoryEditDlg, WM_SETICON, ICON_BIG, (LPARAM)hAppIcon);
        SendMessageW(hCategoryEditDlg, WM_SETICON, ICON_SMALL, (LPARAM)hAppIcon);

        // モーダル風にメインウィンドウを無効化
        EnableWindow(hMainWnd, FALSE);

        // フォアグラウンドに
        SetForegroundWindow(hCategoryEditDlg);
        SetFocus(hCategoryEditDlg);
    }

    void buildCategoryEditorUI(HWND hDlg) {
        int y = 15;
        int lx = 15;
        int w = 570;

        // 1. 編集したい検索種別を選択してください
        HWND h1 = CreateWindowExW(0, L"STATIC",
            L"1. \x7DE8\x96C6\x3057\x305F\x3044\x691C\x7D22\x7A2E\x5225\x3092\x9078\x629E\x3057\x3066\x304F\x3060\x3055\x3044",
            WS_CHILD | WS_VISIBLE, lx, y, w, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(h1, WM_SETFONT, (WPARAM)hFontBold, TRUE);
        y += 28;

        HWND hLblFile = CreateWindowExW(0, L"STATIC",
            L"\x3010\x30C7\x30FC\x30BF\x7A2E\x5225\x9078\x629E\x3011:", // 【データ種別選択】:
            WS_CHILD | WS_VISIBLE, lx, y, 150, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(hLblFile, WM_SETFONT, (WPARAM)hFontNormal, TRUE);

        HWND hRadioItems = CreateWindowExW(0, L"BUTTON",
            L"\x30A2\x30A4\x30C6\x30E0\x30C7\x30FC\x30BF", // アイテムデータ
            WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP,
            170, y, 150, 22, hDlg, (HMENU)(INT_PTR)ID_CE_RADIO_ITEMS, hInstance, nullptr);
        SendMessageW(hRadioItems, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        SendMessageW(hRadioItems, BM_SETCHECK, BST_CHECKED, 0);

        HWND hRadioOpts = CreateWindowExW(0, L"BUTTON",
            L"\x30AA\x30D7\x30B7\x30E7\x30F3\x30C7\x30FC\x30BF", // オプションデータ
            WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
            330, y, 160, 22, hDlg, (HMENU)(INT_PTR)ID_CE_RADIO_OPTIONS, hInstance, nullptr);
        SendMessageW(hRadioOpts, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        y += 35;

        // 2. 既存カテゴリ選択
        HWND h2 = CreateWindowExW(0, L"STATIC",
            L"2. \x65E2\x5B58\x306E\x30AB\x30C6\x30B4\x30EA\x306B\x8FFD\x52A0\x3057\x305F\x3044\x5834\x5408\x306F\x30AB\x30C6\x30B4\x30EA\x3092\x9078\x629E\x3057\x3066\x304F\x3060\x3055\x3044",
            WS_CHILD | WS_VISIBLE, lx, y, w, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(h2, WM_SETFONT, (WPARAM)hFontBold, TRUE);
        y += 28;

        HWND hLblCat = CreateWindowExW(0, L"STATIC",
            L"\x3010\x65E2\x5B58\x30AB\x30C6\x30B4\x30EA\x306E\x9078\x629E\x3011:", // 【既存カテゴリの選択】:
            WS_CHILD | WS_VISIBLE, lx, y, 160, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(hLblCat, WM_SETFONT, (WPARAM)hFontNormal, TRUE);

        HWND hCombo = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,
            180, y, 350, 300, hDlg, (HMENU)(INT_PTR)ID_CE_CATEGORY_COMBO, hInstance, nullptr);
        SendMessageW(hCombo, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        // 新規カテゴリ作成を先頭に
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)L"\x65B0\x898F\x30AB\x30C6\x30B4\x30EA\x4F5C\x6210"); // 新規カテゴリ作成
        // 既存カテゴリを追加
        updateCategoryEditorCombo(hDlg);
        SendMessageW(hCombo, CB_SETCURSEL, 0, 0);
        y += 35;

        // 3. 新規カテゴリ名
        HWND h3 = CreateWindowExW(0, L"STATIC",
            L"3. \x30AB\x30C6\x30B4\x30EA\x540D\x306F\x306A\x3093\x3067\x3082\x826F\x3044\x3067\x3059\x304C\x3001\x30DC\x30BF\x30F3\x306B\x306A\x308B\x306E\x3067\x77ED\x3081\x3092\x63A8\x5968\x3057\x307E\x3059",
            WS_CHILD | WS_VISIBLE, lx, y, w, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(h3, WM_SETFONT, (WPARAM)hFontBold, TRUE);
        y += 28;

        HWND hLblNew = CreateWindowExW(0, L"STATIC",
            L"\x3010\x65B0\x898F\x30AB\x30C6\x30B4\x30EA\x540D\x3092\x5165\x529B\x3011:", // 【新規カテゴリ名を入力】:
            WS_CHILD | WS_VISIBLE, lx, y, 180, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(hLblNew, WM_SETFONT, (WPARAM)hFontNormal, TRUE);

        HWND hNewCatEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            200, y, 330, 24, hDlg, (HMENU)(INT_PTR)ID_CE_NEW_CATEGORY_EDIT, hInstance, nullptr);
        SendMessageW(hNewCatEdit, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        y += 35;

        // 4. アイテム名入力
        HWND h4 = CreateWindowExW(0, L"STATIC",
            L"4. \x540D\x79F0\x306F\x30B2\x30FC\x30E0\x5185\x540D\x79F0\x306E\x307E\x307E\x6B63\x78BA\x3067\x306A\x3044\x3068\x4E00\x81F4\x3057\x307E\x305B\x3093",
            WS_CHILD | WS_VISIBLE, lx, y, w, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(h4, WM_SETFONT, (WPARAM)hFontBold, TRUE);
        y += 28;

        HWND hLblItems = CreateWindowExW(0, L"STATIC",
            L"\x3010\x30A2\x30A4\x30C6\x30E0\x540D/\x30AA\x30D7\x30B7\x30E7\x30F3\x540D\x3092\x5165\x529B\xFF08" L"1\x884C\x306B" L"1\x500B\xFF09\x7A7A\x6B04\x3067\x4FDD\x5B58\x3059\x308B\x3068\x30AB\x30C6\x30B4\x30EA\x3082\x524A\x9664\x3055\x308C\x307E\x3059\x3011:",
            // 【アイテム名/オプション名を入力（1行に1個）空欄で保存するとカテゴリも削除されます】:
            WS_CHILD | WS_VISIBLE, lx, y, w, 22, hDlg, nullptr, hInstance, nullptr);
        SendMessageW(hLblItems, WM_SETFONT, (WPARAM)hFontSmall, TRUE);
        y += 25;

        HWND hText = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL,
            lx, y, w, 150, hDlg, (HMENU)(INT_PTR)ID_CE_ITEM_TEXT, hInstance, nullptr);
        SendMessageW(hText, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
        y += 160;

        // 保存ボタン
        HWND hSave = CreateWindowExW(0, L"BUTTON",
            L"\x30A2\x30A4\x30C6\x30E0\x3092\x8FFD\x52A0\x3057\x3066JSON\x3092\x66F4\x65B0", // アイテムを追加してJSONを更新
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            lx + 100, y, 350, 32, hDlg, (HMENU)(INT_PTR)ID_CE_SAVE_BTN, hInstance, nullptr);
        SendMessageW(hSave, WM_SETFONT, (WPARAM)hFontNormal, TRUE);
    }

    void updateCategoryEditorCombo(HWND hDlg) {
        HWND hCombo = GetDlgItem(hDlg, ID_CE_CATEGORY_COMBO);
        if (!hCombo) return;

        // 先頭の「新規カテゴリ作成」以外を削除
        while (SendMessageW(hCombo, CB_GETCOUNT, 0, 0) > 1)
            SendMessageW(hCombo, CB_DELETESTRING, 1, 0);

        bool isItems = (SendDlgItemMessageW(hDlg, ID_CE_RADIO_ITEMS, BM_GETCHECK, 0, 0) == BST_CHECKED);
        auto& catMap = isItems ? categories.items : categories.options;
        for (auto& [key, val] : catMap) {
            std::wstring wkey = Utf8ToWide(key);
            SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)wkey.c_str());
        }
        SendMessageW(hCombo, CB_SETCURSEL, 0, 0);

        // テキストエリアクリア
        SetDlgItemTextW(hDlg, ID_CE_ITEM_TEXT, L"");
    }

    void onCategoryEditorComboSelect(HWND hDlg) {
        HWND hCombo = GetDlgItem(hDlg, ID_CE_CATEGORY_COMBO);
        int sel = (int)SendMessageW(hCombo, CB_GETCURSEL, 0, 0);
        if (sel <= 0) {
            SetDlgItemTextW(hDlg, ID_CE_ITEM_TEXT, L"");
            return;
        }

        wchar_t catName[256] = {};
        SendMessageW(hCombo, CB_GETLBTEXT, sel, (LPARAM)catName);
        std::string key = WideToUtf8(catName);

        bool isItems = (SendDlgItemMessageW(hDlg, ID_CE_RADIO_ITEMS, BM_GETCHECK, 0, 0) == BST_CHECKED);
        auto& catMap = isItems ? categories.items : categories.options;

        auto it = findIn(catMap, key);
        if (it != catMap.end()) {
            std::wstring text;
            for (size_t i = 0; i < it->second.size(); ++i) {
                if (i > 0) text += L"\r\n";
                text += Utf8ToWide(it->second[i]);
            }
            SetDlgItemTextW(hDlg, ID_CE_ITEM_TEXT, text.c_str());
        } else {
            SetDlgItemTextW(hDlg, ID_CE_ITEM_TEXT, L"");
        }
    }

    void onCategoryEditorSave(HWND hDlg) {
        bool isItems = (SendDlgItemMessageW(hDlg, ID_CE_RADIO_ITEMS, BM_GETCHECK, 0, 0) == BST_CHECKED);

        // カテゴリ名の取得
        wchar_t newCat[256] = {};
        GetDlgItemTextW(hDlg, ID_CE_NEW_CATEGORY_EDIT, newCat, 255);
        std::string newCatName = WideToUtf8(std::wstring(newCat));

        // trim
        while (!newCatName.empty() && (newCatName.front() == ' ' || newCatName.front() == '\t'))
            newCatName.erase(newCatName.begin());
        while (!newCatName.empty() && (newCatName.back() == ' ' || newCatName.back() == '\t'))
            newCatName.pop_back();

        std::string selectedCat;
        HWND hCombo = GetDlgItem(hDlg, ID_CE_CATEGORY_COMBO);
        int sel = (int)SendMessageW(hCombo, CB_GETCURSEL, 0, 0);
        if (sel > 0) {
            wchar_t buf[256] = {};
            SendMessageW(hCombo, CB_GETLBTEXT, sel, (LPARAM)buf);
            selectedCat = WideToUtf8(buf);
        }

        std::string categoryToUse = newCatName.empty() ? selectedCat : newCatName;
        if (categoryToUse.empty()) {
            MessageBoxW(hDlg,
                L"\x30AB\x30C6\x30B4\x30EA\x3092\x9078\x629E\x3059\x308B\x304B\x3001\x65B0\x898F\x30AB\x30C6\x30B4\x30EA\x540D\x3092\x5165\x529B\x3057\x3066\x304F\x3060\x3055\x3044\x3002",
                L"\x8B66\x544A", MB_OK | MB_ICONWARNING);
            return;
        }

        // テキスト取得
        int textLen = GetWindowTextLengthW(GetDlgItem(hDlg, ID_CE_ITEM_TEXT));
        std::wstring wtext;
        if (textLen > 0) {
            wtext.resize(textLen + 1);
            GetDlgItemTextW(hDlg, ID_CE_ITEM_TEXT, &wtext[0], textLen + 1);
            wtext.resize(textLen);
        }
        std::string text = WideToUtf8(wtext);

        // 改行で分割
        std::vector<std::string> items;
        std::istringstream iss(text);
        std::string line;
        while (std::getline(iss, line)) {
            // trim
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
                line.pop_back();
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
                line.erase(line.begin());
            if (!line.empty()) items.push_back(line);
        }

        auto& catMap = isItems ? categories.items : categories.options;
        std::wstring actionMsg;

        if (items.empty() && countIn(catMap, categoryToUse)) {
            eraseFrom(catMap, categoryToUse);
            actionMsg = L"\x30AB\x30C6\x30B4\x30EA\x300C" + Utf8ToWide(categoryToUse) + L"\x300D\x3092\x524A\x9664\x3057\x307E\x3057\x305F\x3002";
        } else {
            setIn(catMap, categoryToUse, items);
            actionMsg = L"\x30AB\x30C6\x30B4\x30EA\x300C" + Utf8ToWide(categoryToUse)
                + L"\x300D\x306B" + std::to_wstring(items.size())
                + L"\x4EF6\x306E\x30A2\x30A4\x30C6\x30E0\x3092\x4FDD\x5B58\x3057\x307E\x3057\x305F\x3002";
        }

        // バックアップ作成
        std::wstring bakPath = categoriesPath + L".bak";
        try { fs::copy_file(categoriesPath, bakPath, fs::copy_options::overwrite_existing); } catch (...) {}

        // 保存
        categories.saveToFile(categoriesPath);

        // コンボ更新
        updateCategoryEditorCombo(hDlg);
        SetDlgItemTextW(hDlg, ID_CE_NEW_CATEGORY_EDIT, L"");
        SetDlgItemTextW(hDlg, ID_CE_ITEM_TEXT, L"");

        std::wstring msg = actionMsg + L"\n" + L"categories.json \x3092\x66F4\x65B0\x3057\x307E\x3057\x305F\x3002";
        MessageBoxW(hDlg, msg.c_str(), L"\x5B8C\x4E86", MB_OK | MB_ICONINFORMATION); // 完了
    }

    void closeCategoryEditor() {
        if (hCategoryEditDlg && IsWindow(hCategoryEditDlg)) {
            EnableWindow(hMainWnd, TRUE);
            DestroyWindow(hCategoryEditDlg);
            hCategoryEditDlg = nullptr;
            SetForegroundWindow(hMainWnd);
        }
    }

    // ---------- 非同期読み込み ----------

    void startAsyncLoading() {
        std::thread([this]() {
            // JSONL統合処理
            PostMessageW(hMainWnd, WM_APP_MERGE_DONE, 0, 0); // ステータス更新を先に送る

            // dataDir存在確認
            if (fs::exists(dataDir)) {
                mergeResult = mergeJsonlFiles(dataDir);
            } else {
                mergeResult.errorMessage = "データディレクトリが見つかりません: " + WideToUtf8(dataDir);
            }

            // カテゴリ読み込み
            categories.loadFromFile(categoriesPath);

            // データ読み込み
            if (fs::exists(mergedJsonlPath)) {
                dataStore.loadMergedJsonl(mergedJsonlPath);
            }

            dataLoaded = true;
            PostMessageW(hMainWnd, WM_APP_DATA_LOADED, 0, 0);
        }).detach();
    }

    void onDataLoaded() {
        // カテゴリボタン更新（サイドバー再構築）
        HWND child = GetWindow(hSidebar, GW_CHILD);
        while (child) {
            HWND next = GetWindow(child, GW_HWNDNEXT);
            DestroyWindow(child);
            child = next;
        }
        sidebarCategoryButtons.clear();
        sidebarOptionButtons.clear();
        buildSidebar();

        // JSONL統合結果メッセージ
        if (mergeResult.success || !mergeResult.errorMessage.empty()) {
            std::wstring msg;
            if (mergeResult.success) {
                msg = mergeResult.formatMessage();
            } else {
                msg = Utf8ToWide(mergeResult.errorMessage);
            }
            MessageBoxW(hMainWnd, msg.c_str(),
                L"\u2705 JSONL\x30D5\x30A1\x30A4\x30EB\x7D71\x5408\x51E6\x7406\x5B8C\x4E86", // ✅ JSONLファイル統合処理完了
                MB_OK | MB_ICONINFORMATION);
        }

        showHome(false);
    }

    // ---------- WndProc ----------

    static LRESULT CALLBACK MainWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        PriceViewerApp* app = nullptr;
        if (msg == WM_CREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            app = reinterpret_cast<PriceViewerApp*>(cs->lpCreateParams);
            SetWindowLongPtrW(hWnd, GWLP_USERDATA, (LONG_PTR)app);
        } else {
            app = reinterpret_cast<PriceViewerApp*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        }
        if (!app) return DefWindowProcW(hWnd, msg, wParam, lParam);

        switch (msg) {
        case WM_CREATE:
            app->hMainWnd = hWnd;   // CreateWindowExW 内で WM_CREATE が発火するため、ここで先に設定
            app->buildLayout();
            app->startAsyncLoading();
            return 0;

        case WM_SIZE: {
            RECT rc;
            GetClientRect(hWnd, &rc);
            if (app->hSidebar)
                MoveWindow(app->hSidebar, 0, 0, SIDEBAR_WIDTH, rc.bottom, TRUE);
            if (app->hMainArea)
                MoveWindow(app->hMainArea, SIDEBAR_WIDTH + 6, 0, rc.right - SIDEBAR_WIDTH - 6, rc.bottom, TRUE);
            return 0;
        }

        case WM_APP_DATA_LOADED:
            app->onDataLoaded();
            return 0;

        case WM_APP_MERGE_DONE:
            app->updateStatusText(L"\x30C7\x30FC\x30BF\x3092\x8AAD\x307F\x8FBC\x307F\x4E2D..."); // データを読み込み中...
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int notifyCode = HIWORD(wParam);

            if (id == ID_HOME_BTN) { app->showHome(); return 0; }
            if (id == ID_ADD_CATEGORY_BTN) { app->openCategoryEditor(); return 0; }
            if (id == ID_REFRESH_BTN) { app->refreshCategories(); return 0; }
            if (id == ID_BACK_BTN) { app->goBack(); return 0; }

            if (id == ID_FIRST_PAGE_BTN) { app->changePage(0); return 0; }
            if (id == ID_PREV_PAGE_BTN) { app->changePage(app->currentPage - 1); return 0; }
            if (id == ID_NEXT_PAGE_BTN) { app->changePage(app->currentPage + 1); return 0; }
            if (id == ID_LAST_PAGE_BTN) {
                int tp = (app->totalItems > 0) ? (app->totalItems - 1) / ITEMS_PER_PAGE : 0;
                app->changePage(tp);
                return 0;
            }

            // 検索テキスト変更
            if (id == ID_ITEM_SEARCH_EDIT && notifyCode == EN_CHANGE) {
                app->onItemSearchChange();
                return 0;
            }
            if (id == ID_OPTION_SEARCH_EDIT && notifyCode == EN_CHANGE) {
                app->onOptionSearchChange();
                return 0;
            }

            // カテゴリボタン
            if (id >= ID_CATEGORY_BTN_BASE && id < ID_CATEGORY_BTN_BASE + 1000) {
                int idx = id - ID_CATEGORY_BTN_BASE;
                int ci = 0;
                for (auto& [key, val] : app->categories.items) {
                    if (ci == idx) {
                        app->showCategory(key);
                        break;
                    }
                    ci++;
                }
                return 0;
            }

            // オプションカテゴリボタン
            if (id >= ID_OPTCAT_BTN_BASE && id < ID_OPTCAT_BTN_BASE + 1000) {
                int idx = id - ID_OPTCAT_BTN_BASE;
                int ci = 0;
                for (auto& [key, val] : app->categories.options) {
                    if (ci == idx) {
                        app->showOptionCategory(key);
                        break;
                    }
                    ci++;
                }
                return 0;
            }

            // 検索結果クリック（STATIC + SS_NOTIFY → STN_CLICKED）
            if (notifyCode == STN_CLICKED || notifyCode == 0) {
                if (id >= ID_SEARCH_RESULT_BASE && id < ID_SEARCH_RESULT_BASE + 100) {
                    int idx = id - ID_SEARCH_RESULT_BASE;
                    if (idx >= 0 && idx < (int)app->itemSearchResults.size()) {
                        app->showItemDetail(app->itemSearchResults[idx]);
                    }
                    return 0;
                }
                if (id >= ID_OPT_SEARCH_RESULT_BASE && id < ID_OPT_SEARCH_RESULT_BASE + 100) {
                    int idx = id - ID_OPT_SEARCH_RESULT_BASE;
                    if (idx >= 0 && idx < (int)app->optionSearchResults.size()) {
                        app->showOptionDetail(app->optionSearchResults[idx]);
                    }
                    return 0;
                }
            }

            return 0;
        }

        case WM_NOTIFY: {
            auto* pnmh = reinterpret_cast<NMHDR*>(lParam);
            if (pnmh->idFrom == ID_LISTVIEW_MAIN && pnmh->code == NM_DBLCLK) {
                auto* pnmia = reinterpret_cast<NMITEMACTIVATE*>(lParam);
                if (pnmia->iItem >= 0 && app->hListView) {
                    wchar_t buf[256] = {};
                    ListView_GetItemText(app->hListView, pnmia->iItem, 0, buf, 255);
                    std::string name = WideToUtf8(buf);
                    if (!name.empty()) {
                        if (app->currentView == VIEW_CATEGORY)
                            app->showItemDetail(name);
                        else if (app->currentView == VIEW_OPTION_CATEGORY)
                            app->showOptionDetail(name);
                    }
                }
            }
            return 0;
        }

        // マウスの戻るボタン（X1ボタン）
        case WM_XBUTTONDOWN: {
            if (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) {
                app->goBack();
                return TRUE;
            }
            return 0;
        }

        // WM_APPCOMMAND: マウスの戻るボタンは子コントロール上でもバブルアップする
        case WM_APPCOMMAND: {
            int cmd = GET_APPCOMMAND_LPARAM(lParam);
            if (cmd == APPCOMMAND_BROWSER_BACKWARD) {
                app->goBack();
                return TRUE;
            }
            break;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            HWND hCtrl = (HWND)lParam;
            int ctrlId = GetDlgCtrlID(hCtrl);
            HWND hParent = GetParent(hCtrl);

            // 検索結果ラベル → モダンブルー + 検索コンテナ背景
            if ((ctrlId >= ID_SEARCH_RESULT_BASE && ctrlId < ID_SEARCH_RESULT_BASE + 100) ||
                (ctrlId >= ID_OPT_SEARCH_RESULT_BASE && ctrlId < ID_OPT_SEARCH_RESULT_BASE + 100)) {
                SetTextColor(hdc, RGB(29, 78, 216)); // #1D4ED8
                SetBkMode(hdc, TRANSPARENT);
                if (hParent == app->hSearchContainer && app->hSearchBgBrush)
                    return (LRESULT)app->hSearchBgBrush;
                return (LRESULT)GetStockObject(NULL_BRUSH);
            }

            // カテゴリ説明 → モダングレー
            if (ctrlId == ID_CATEGORY_DESC) {
                SetTextColor(hdc, RGB(107, 114, 128)); // #6B7280
                SetBkMode(hdc, TRANSPARENT);
                return (LRESULT)GetStockObject(WHITE_BRUSH);
            }

            // 検索コンテナ内ラベル → #F0F2F5背景
            if (hParent == app->hSearchContainer && app->hSearchBgBrush) {
                SetBkMode(hdc, TRANSPARENT);
                return (LRESULT)app->hSearchBgBrush;
            }

            // サイドバー内ラベル → サイドバー背景
            if (hParent == app->hSidebar && app->hSidebarBrush) {
                SetBkMode(hdc, TRANSPARENT);
                return (LRESULT)app->hSidebarBrush;
            }

            // メインエリア内ラベル → 白背景を明示
            if (hParent == app->hMainArea) {
                SetBkMode(hdc, TRANSPARENT);
                return (LRESULT)GetStockObject(WHITE_BRUSH);
            }

            break;
        }

        // ボタン背景色（サイドバーボタンの角アーティファクト解消）
        case WM_CTLCOLORBTN: {
            HWND hBtn = (HWND)lParam;
            HWND hBtnParent = GetParent(hBtn);
            if (hBtnParent == app->hSidebar && app->hSidebarBrush) {
                SetBkMode((HDC)wParam, TRANSPARENT);
                return (LRESULT)app->hSidebarBrush;
            }
            break;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }

    // カテゴリ編集ウィンドウプロシージャ
    static LRESULT CALLBACK CategoryEditWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        PriceViewerApp* app = nullptr;
        if (msg == WM_CREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            app = reinterpret_cast<PriceViewerApp*>(cs->lpCreateParams);
            SetWindowLongPtrW(hWnd, GWLP_USERDATA, (LONG_PTR)app);
        } else {
            app = reinterpret_cast<PriceViewerApp*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        }
        if (!app) return DefWindowProcW(hWnd, msg, wParam, lParam);

        switch (msg) {
        case WM_CREATE:
            app->buildCategoryEditorUI(hWnd);
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int notifyCode = HIWORD(wParam);

            if (id == ID_CE_RADIO_ITEMS || id == ID_CE_RADIO_OPTIONS) {
                app->updateCategoryEditorCombo(hWnd);
                return 0;
            }
            if (id == ID_CE_CATEGORY_COMBO && notifyCode == CBN_SELCHANGE) {
                app->onCategoryEditorComboSelect(hWnd);
                return 0;
            }
            if (id == ID_CE_SAVE_BTN) {
                app->onCategoryEditorSave(hWnd);
                return 0;
            }
            return 0;
        }

        case WM_CLOSE:
            app->closeCategoryEditor();
            return 0;

        case WM_CTLCOLORSTATIC: {
            SetBkMode((HDC)wParam, TRANSPARENT);
            return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
};

// ---------- エントリポイント ----------

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    SetProcessDPIAware();

    PriceViewerApp app;
    if (!app.init(hInstance)) return 1;
    if (!app.createMainWindow()) return 1;

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        // カテゴリ編集ダイアログのメッセージ処理
        if (app.hCategoryEditDlg && IsWindow(app.hCategoryEditDlg)) {
            if (IsDialogMessageW(app.hCategoryEditDlg, &msg))
                continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    app.cleanup();
    return 0;
}
