// PriceViewer - データモデル・JSONLパーサー・JSONL統合エンジン
#pragma once
#ifndef PRICE_DATA_H
#define PRICE_DATA_H

#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <functional>
#include "json.hpp"

namespace fs = std::filesystem;
using njson = nlohmann::json;

// ---------- データ構造体 ----------

struct TradeRecord {
    std::string timestamp;   // ISO8601 "2025-11-24T22:56:02.315220"
    std::string item_name;
    int item_count = 1;
    std::vector<std::string> options;
    double price = 0.0;
    std::string currency;

    // オプションをカンマ区切り文字列で返す
    std::string optionsString() const {
        std::string s;
        for (size_t i = 0; i < options.size(); ++i) {
            if (i > 0) s += ", ";
            s += options[i];
        }
        return s;
    }

    // タイムスタンプを "YYYY/MM/DD HH:MM" 形式で返す
    std::string formattedTimestamp() const {
        // "2025-11-24T22:56:02.315220" -> "2025/11/24 22:56"
        if (timestamp.size() < 16) return timestamp;
        std::string r = timestamp.substr(0, 10);
        std::replace(r.begin(), r.end(), '-', '/');
        r += ' ';
        r += timestamp.substr(11, 5);
        return r;
    }

    // 価格のフォーマット "1,234,567 ゴールド"
    std::string formattedPrice() const {
        // カンマ区切り
        long long p = static_cast<long long>(price);
        std::string ps = std::to_string(p);
        std::string result;
        int count = 0;
        for (int i = (int)ps.size() - 1; i >= 0; --i) {
            if (count > 0 && count % 3 == 0) result = ',' + result;
            result = ps[i] + result;
            ++count;
        }
        return result + " " + currency;
    }

    // 個数/価格の短縮形（カテゴリ一覧用）
    std::string shortLog() const {
        std::string cs = std::to_string(item_count) + "\xE5\x80\x8B"; // "個" UTF-8
        return cs + " / " + formattedPrice();
    }
};

// ---------- カテゴリデータ ----------

// 挿入順保持マップ (JSONのキー順序を保つ)
using OrderedMap = std::vector<std::pair<std::string, std::vector<std::string>>>;

// OrderedMap ヘルパー関数
static inline auto findIn(OrderedMap& m, const std::string& key) {
    return std::find_if(m.begin(), m.end(), [&](const auto& p){ return p.first == key; });
}
static inline auto findIn(const OrderedMap& m, const std::string& key) {
    return std::find_if(m.begin(), m.end(), [&](const auto& p){ return p.first == key; });
}
static inline bool countIn(const OrderedMap& m, const std::string& key) {
    return findIn(m, key) != m.end();
}
static inline void eraseFrom(OrderedMap& m, const std::string& key) {
    auto it = findIn(m, key);
    if (it != m.end()) m.erase(it);
}
static inline void setIn(OrderedMap& m, const std::string& key, std::vector<std::string> vals) {
    auto it = findIn(m, key);
    if (it != m.end()) { it->second = std::move(vals); }
    else { m.emplace_back(key, std::move(vals)); }
}

struct Categories {
    OrderedMap items;
    OrderedMap options;

    bool loadFromFile(const std::wstring& path) {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) return false;
        try {
            // ordered_json で挿入順を保持してパース
            nlohmann::ordered_json j = nlohmann::ordered_json::parse(ifs);
            if (j.contains("items") && j["items"].is_object()) {
                for (auto& [key, val] : j["items"].items()) {
                    std::vector<std::string> v;
                    for (auto& item : val) v.push_back(item.get<std::string>());
                    items.emplace_back(key, std::move(v));
                }
            }
            if (j.contains("options") && j["options"].is_object()) {
                for (auto& [key, val] : j["options"].items()) {
                    std::vector<std::string> v;
                    for (auto& item : val) v.push_back(item.get<std::string>());
                    options.emplace_back(key, std::move(v));
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    bool saveToFile(const std::wstring& path) const {
        // nlohmann::ordered_json で挿入順を保持して出力
        nlohmann::ordered_json j;
        nlohmann::ordered_json jItems = nlohmann::ordered_json::object();
        for (auto& [key, vals] : items) {
            nlohmann::ordered_json arr = nlohmann::ordered_json::array();
            for (auto& v : vals) arr.push_back(v);
            jItems[key] = arr;
        }
        nlohmann::ordered_json jOpts = nlohmann::ordered_json::object();
        for (auto& [key, vals] : options) {
            nlohmann::ordered_json arr = nlohmann::ordered_json::array();
            for (auto& v : vals) arr.push_back(v);
            jOpts[key] = arr;
        }
        j["items"] = jItems;
        j["options"] = jOpts;

        std::ofstream ofs(path, std::ios::binary);
        if (!ofs.is_open()) return false;
        std::string s = j.dump(4, ' ', false, nlohmann::ordered_json::error_handler_t::replace);
        ofs.write(s.c_str(), s.size());
        return true;
    }
};

// ---------- データストア ----------

class PriceDataStore {
public:
    std::vector<TradeRecord> records;

    void clear() { records.clear(); }

    bool loadMergedJsonl(const std::wstring& path) {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) return false;
        std::string line;
        while (std::getline(ifs, line)) {
            if (line.empty()) continue;
            // 末尾の改行/CRを除去
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                line.pop_back();
            if (line.empty()) continue;
            try {
                njson j = njson::parse(line);
                TradeRecord r;
                r.timestamp = j.value("timestamp", "");
                r.item_name = j.value("item_name", "");
                r.item_count = j.value("item_count", 1);
                if (j.contains("options") && j["options"].is_array()) {
                    for (auto& opt : j["options"])
                        r.options.push_back(opt.get<std::string>());
                }
                r.price = j.value("price", 0.0);
                r.currency = j.value("currency", "");
                records.push_back(std::move(r));
            } catch (...) {
                // パース失敗行はスキップ
            }
        }
        // タイムスタンプ降順ソート
        std::sort(records.begin(), records.end(), [](const TradeRecord& a, const TradeRecord& b) {
            return a.timestamp > b.timestamp;
        });
        return true;
    }

    size_t totalRecords() const { return records.size(); }

    size_t uniqueItemCount() const {
        std::set<std::string> s;
        for (auto& r : records) s.insert(r.item_name);
        return s.size();
    }

    // アイテム名でフィルタ（タイムスタンプ降順）
    std::vector<const TradeRecord*> filterByItemName(const std::string& name) const {
        std::vector<const TradeRecord*> result;
        for (auto& r : records) {
            if (r.item_name == name) result.push_back(&r);
        }
        return result;
    }

    // オプション名でフィルタ（タイムスタンプ降順）
    std::vector<const TradeRecord*> filterByOption(const std::string& optName) const {
        std::vector<const TradeRecord*> result;
        for (auto& r : records) {
            for (auto& opt : r.options) {
                if (opt == optName) {
                    result.push_back(&r);
                    break;
                }
            }
        }
        return result;
    }

    // 全アイテム名リスト（ユニーク）
    std::vector<std::string> allItemNames() const {
        std::set<std::string> s;
        for (auto& r : records) s.insert(r.item_name);
        return std::vector<std::string>(s.begin(), s.end());
    }

    // 全オプション名リスト（ユニーク）
    std::vector<std::string> allOptionNames() const {
        std::set<std::string> s;
        for (auto& r : records) {
            for (auto& opt : r.options) s.insert(opt);
        }
        return std::vector<std::string>(s.begin(), s.end());
    }

    // アイテム名検索（完全一致→前方一致→部分一致、最大maxResults件）
    std::vector<std::string> searchItems(const std::string& query, int maxResults = 10) const {
        auto all = allItemNames();
        std::vector<std::string> exact, prefix, partial;
        for (auto& name : all) {
            if (name == query) exact.push_back(name);
            else if (name.size() >= query.size() && name.substr(0, query.size()) == query) prefix.push_back(name);
            else if (name.find(query) != std::string::npos) partial.push_back(name);
        }
        std::sort(exact.begin(), exact.end());
        std::sort(prefix.begin(), prefix.end());
        std::sort(partial.begin(), partial.end());
        std::vector<std::string> result;
        for (auto& v : {exact, prefix, partial}) {
            for (auto& s : v) {
                if ((int)result.size() >= maxResults) break;
                result.push_back(s);
            }
            if ((int)result.size() >= maxResults) break;
        }
        return result;
    }

    // オプション名検索（完全一致→前方一致→部分一致、最大maxResults件）
    std::vector<std::string> searchOptions(const std::string& query, int maxResults = 10) const {
        auto all = allOptionNames();
        std::vector<std::string> exact, prefix, partial;
        for (auto& name : all) {
            if (name == query) exact.push_back(name);
            else if (name.size() >= query.size() && name.substr(0, query.size()) == query) prefix.push_back(name);
            else if (name.find(query) != std::string::npos) partial.push_back(name);
        }
        std::sort(exact.begin(), exact.end());
        std::sort(prefix.begin(), prefix.end());
        std::sort(partial.begin(), partial.end());
        std::vector<std::string> result;
        for (auto& v : {exact, prefix, partial}) {
            for (auto& s : v) {
                if ((int)result.size() >= maxResults) break;
                result.push_back(s);
            }
            if ((int)result.size() >= maxResults) break;
        }
        return result;
    }
};

// ---------- JSONL統合エンジン ----------

struct MergeResult {
    int totalDataCount = 0;
    int savedCount = 0;
    int excludedCount = 0;
    int overwrittenCount = 0;
    std::string outputFilename;
    std::string errorMessage;
    bool success = false;

    std::wstring formatMessage() const {
        // UTF-8 -> wstring 変換ヘルパー
        auto toWstr = [](const std::string& s) -> std::wstring {
            if (s.empty()) return L"";
            int sz = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
            std::wstring ws(sz, 0);
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &ws[0], sz);
            return ws;
        };
        std::wstring msg;
        msg += L"--- \u2728 \u51E6\u7406\u7D50\u679C\u306E\u30B5\u30DE\u30EA\u30FC \u2728 ---\n"; // ✨ 処理結果のサマリー ✨
        msg += L"\U0001F4C4 \u7DCF\u30C7\u30FC\u30BF\u6570 (\u8AAD\u307F\u8FBC\u307F\u4EF6\u6570): " + std::to_wstring(totalDataCount) + L" \u4EF6\n";
        msg += L"\U0001F6AB \u9664\u5916\u3057\u305F\u6570: " + std::to_wstring(excludedCount) + L" \u4EF6 (\u53E4\u3044\u30C7\u30FC\u30BF)\n";
        msg += L"\U0001F4BE \u7D71\u5408\u30D5\u30A1\u30A4\u30EB\u306B\u4FDD\u5B58\u3057\u305F\u6570: " + std::to_wstring(savedCount) + L" \u4EF6 (\u6700\u65B0\u30C7\u30FC\u30BF)\n";
        msg += L"\U0001F4A1 \u53E4\u3044\u30C7\u30FC\u30BF\u3092\u65B0\u3057\u3044\u30C7\u30FC\u30BF\u3067\u4E0A\u66F8\u304D\u3057\u305F\u56DE\u6570: " + std::to_wstring(overwrittenCount) + L" \u56DE\n";
        msg += L"\u51FA\u529B\u30D5\u30A1\u30A4\u30EB: " + toWstr(outputFilename) + L"\n";
        msg += L"---------------------------------";
        return msg;
    }
};

inline MergeResult mergeJsonlFiles(const std::wstring& targetDirectory, const std::string& outputFilename = "merged_output.jsonl") {
    MergeResult result;
    result.outputFilename = outputFilename;

    // UTF-8変換
    auto toUtf8 = [](const std::wstring& ws) -> std::string {
        if (ws.empty()) return "";
        int sz = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
        std::string s(sz, 0);
        WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), &s[0], sz, nullptr, nullptr);
        return s;
    };

    // .jsonlファイル列挙
    std::vector<fs::path> jsonlFiles;
    try {
        for (auto& entry : fs::directory_iterator(targetDirectory)) {
            if (entry.is_regular_file() && entry.path().extension() == L".jsonl") {
                jsonlFiles.push_back(entry.path());
            }
        }
    } catch (...) {
        result.errorMessage = "ディレクトリの読み取りに失敗しました。";
        return result;
    }

    if (jsonlFiles.empty()) {
        result.errorMessage = "処理対象のJSONLファイルが見つかりませんでした。";
        return result;
    }

    fs::path outputPath = fs::path(targetDirectory) / outputFilename;
    fs::path outputAbs = fs::absolute(outputPath);

    // 最新データマップ (key=タイムスタンプ除外JSON, value=行文字列)
    std::map<std::string, std::string> latestDataMap;

    for (auto& filePath : jsonlFiles) {
        std::ifstream ifs(filePath, std::ios::binary);
        if (!ifs.is_open()) continue;
        std::string line;
        while (std::getline(ifs, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                line.pop_back();
            if (line.empty()) continue;

            result.totalDataCount++;
            try {
                njson j = njson::parse(line);
                std::string currentTs = j.value("timestamp", "");

                // タイムスタンプ除外キー生成
                njson checkKey = j;
                checkKey.erase("timestamp");
                std::string keyStr = checkKey.dump(-1, ' ', false, njson::error_handler_t::replace);

                auto it = latestDataMap.find(keyStr);
                if (it == latestDataMap.end()) {
                    latestDataMap[keyStr] = line;
                } else {
                    njson existingJ = njson::parse(it->second);
                    std::string existingTs = existingJ.value("timestamp", "");
                    if (currentTs > existingTs) {
                        it->second = line;
                        result.overwrittenCount++;
                    }
                }
            } catch (...) {
                // パース失敗行はスキップ
            }
        }
    }

    // 一時ファイルに書き出し
    fs::path tempPath = fs::path(targetDirectory) / (outputFilename + ".tmp");
    try {
        {
            std::ofstream ofs(tempPath, std::ios::binary);
            if (!ofs.is_open()) {
                result.errorMessage = "一時ファイルの作成に失敗しました。";
                return result;
            }
            for (auto& [key, line] : latestDataMap) {
                ofs << line << '\n';
            }
        }
        // リネーム
        fs::rename(tempPath, outputAbs);

        // 元ファイル削除（出力ファイル以外）
        for (auto& filePath : jsonlFiles) {
            if (fs::absolute(filePath) != outputAbs) {
                try { fs::remove(filePath); } catch (...) {}
            }
        }

        result.savedCount = (int)latestDataMap.size();
        result.excludedCount = result.totalDataCount - result.savedCount;
        result.success = true;
    } catch (const std::exception& e) {
        result.errorMessage = std::string("統合ファイルの作成中にエラーが発生しました: ") + e.what();
        try { fs::remove(tempPath); } catch (...) {}
    }
    return result;
}

#endif // PRICE_DATA_H
