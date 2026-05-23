cmake_minimum_required(VERSION 3.15)
project(PriceViewer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 静的リンク（MSVC ランタイム埋め込み）
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ソースファイル
set(SOURCES
    src/main.cpp
)

# リソースファイル
set(RESOURCES
    res/app.rc
)

# 実行ファイル（WIN32 = コンソール非表示）
add_executable(${PROJECT_NAME} WIN32 ${SOURCES} ${RESOURCES})

# インクルードパス
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/res
)

# リンクライブラリ
target_link_libraries(${PROJECT_NAME} PRIVATE
    comctl32
    shlwapi
)

# UTF-8 ソースファイル対応
target_compile_options(${PROJECT_NAME} PRIVATE /utf-8)

# 出力名
set_target_properties(${PROJECT_NAME} PROPERTIES
    OUTPUT_NAME "露店価格Viewer"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
