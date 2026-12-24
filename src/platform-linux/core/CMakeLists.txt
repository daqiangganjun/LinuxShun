set(core_files PasteFile Download FileIndex LinkPage WebSuggest Unc WebDav ClipStore ContentDetails ContentPattern ContentReport DiagnosticLog Favorites
    FuzzyMatch HiddenFolders History KeyChord NameSearch PathText Pinyin PinyinTable ProxyAddress
    Query QueryHistory Release RunLine SeasonalTheme SecretText SettingsMatch ShareWidth SwitchCommand
    SyntaxSpans TextUtil WebShortcut WinShunUri WorkerPool Wtf8)
list(TRANSFORM core_files PREPEND "${core}/")
list(TRANSFORM core_files APPEND ".cpp")
upstream_block(cleanName "${core}/AppCatalog.cpp" "QString cleanAppName(QStringView" "bool portableHelper(")
upstream_block(contentSizes "${core}/ContentIndex.cpp" "// ---- ContentSizeLimits " "// ---- OtherTextTypes ")
add_library(wscore STATIC ${core_files} Core.cpp Services.cpp DiskProbe.cpp UnsupportedCore.cpp WebCodec.cpp IndexStorage.cpp
    ${core}/IndexService.h ${core}/SearchEngine.h ${core}/AppCatalog.h ${core}/SystemCatalog.h)
target_include_directories(wscore PUBLIC ${core} ${src}/extract PRIVATE . ${repo}/third_party/miniz)
target_link_libraries(wscore PUBLIC Qt6::Core Qt6::Sql linux_compat PRIVATE miniz)
set_target_properties(wscore PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${generated}")

add_executable(core_test CoreTest.cpp)
# 强制检查整个归档，避免链接器回收未引用分节而掩盖未解析引用。
target_link_options(core_test PRIVATE -Wl,--no-gc-sections)
target_link_libraries(core_test PRIVATE -Wl,--whole-archive wscore -Wl,--no-whole-archive)
add_test(NAME core_only COMMAND core_test)
foreach(test IN ITEMS tst_winshunuri tst_seasonaltheme)
    add_executable(${test} "${repo}/tests/${test}.cpp")
    target_link_libraries(${test} PRIVATE wscore Qt6::Test)
    add_test(NAME ${test} COMMAND ${test})
endforeach()
