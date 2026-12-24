cmake_minimum_required(VERSION 3.21)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../CMakeLists.txt" version_line REGEX "^ +VERSION [0-9]+\\.[0-9]+\\.[0-9]+" LIMIT_COUNT 1)
string(STRIP "${version_line}" version_line)
string(REPLACE "VERSION " "" upstream_version "${version_line}")
project(WinShun VERSION ${upstream_version} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(QT_SKIP_AUTO_PLUGIN_INCLUSION ON)
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.10.2 EXACT REQUIRED COMPONENTS Test Core CorePrivate Gui GuiPrivate Qml Quick Sql Svg Network)
qt_standard_project_setup(REQUIRES 6.8)

get_filename_component(repo "../.." ABSOLUTE)
set(src ${repo}/src)
set(core ${src}/core)
set(app ${src}/app)
configure_file(${repo}/cmake/Version.h.in Version.h @ONLY)
add_compile_options(-ffunction-sections -fdata-sections)
add_link_options(-Wl,--gc-sections -Wl,-z,defs)
add_compile_definitions(QT_NO_CAST_FROM_ASCII QT_NO_URL_CAST_FROM_STRING)
include_directories(. compat ${core} ${src}/extract ${repo}/third_party/miniz ${CMAKE_CURRENT_BINARY_DIR})

set(core_files PasteFile Download FileIndex LinkPage WebSuggest Unc WebDav ClipStore ContentDetails ContentPattern ContentReport DiagnosticLog Favorites
    FuzzyMatch HiddenFolders History KeyChord NameSearch PathText Pinyin PinyinTable ProxyAddress
    Query QueryHistory Release RunLine SeasonalTheme SecretText SettingsMatch ShareWidth SwitchCommand
    SyntaxSpans TextUtil WebShortcut WinShunUri WorkerPool Wtf8)
list(TRANSFORM core_files PREPEND "${core}/")
list(TRANSFORM core_files APPEND ".cpp")
add_library(wscore STATIC ${core_files} Core.cpp UnsupportedCore.cpp)
target_link_libraries(wscore PUBLIC Qt6::Core Qt6::Sql)

include(${repo}/cmake/Download.cmake)
winshun_configure_mirrors("${CMAKE_CURRENT_BINARY_DIR}/GitHubMirrors.h")
file(GLOB headers CONFIGURE_DEPENDS "${app}/*.h" "${app}/platform/*.h")
foreach(header IN LISTS headers)
    file(STRINGS "${header}" registration REGEX "^ +QML_(ELEMENT|NAMED_ELEMENT)")
    if(registration AND NOT header MATCHES "(DialogBar|DropPie|FolderMenu|Onboarding|QuickLook|PluginUiManager)\\.h")
        list(APPEND types "${header}")
    endif()
endforeach()
set(app_files
    WindowPlacer SettingsEditor SettingsEditorAi Settings Clipboard ClipModel
    Launcher LauncherActions LauncherHints LauncherHome LauncherPanel LauncherPlugins LauncherPreview
    LauncherRows LauncherScope LauncherSearch ResultModel FavoritesSettings UserAppsSettings
    SystemTheme PluginSettings PluginGallery ContentPane Phosphor Backup CliSetup
    ActivityText ArchiveRows AuthorMark BackupFiles ClipBackupFiles ClipImportJob ColorSwatch
    ColorText ContentTable ContextMenuGuard DisplayProfile DisplayRows DragPicture DropPieText Elide
    FolderSizes FrameReveal GleaningScene IconBadge LineHighlighter MarkdownPreview PanelColumns
    PhosphorGlyph PictureEdits PieGeometry PieLabels PluginReadme PointerAfterKeys PointerAim ReadingStyle
    SettingsNavigation SettingsSearch SettingsSync SettingsSyncFiles SiteIconImage StyleHook SvgIcon Switches
    TextCheck TextField TextLineSpacing UpdateDelta UpdateDeltaMake WarmMotto WebFavorites WebSuggester
    platform/FormulaModel platform/OcrPackage platform/OcrFiles platform/OcrTable platform/PageRead
    platform/SiteIcons platform/TrayBadge)
list(TRANSFORM app_files PREPEND "${app}/")
list(TRANSFORM app_files APPEND ".cpp")
set(plugin_files AiBridge Catalog Gallery Items Manifest Merge PluginUiSpec ToastPolicy Updates)
list(TRANSFORM plugin_files PREPEND "${src}/plugin/")
list(TRANSFORM plugin_files APPEND ".cpp")
set_source_files_properties(${src}/plugin/Merge.cpp PROPERTIES COMPILE_OPTIONS "-include;QDir")
qt_add_executable(WinShun ${app_files} ${plugin_files} ${types} ${app}/platform/TextRecognizer.h)
# 这些探针、发布入口与辅助服务仅验证目标文件，不把独立入口并入预览。
add_library(reuse_check OBJECT
    ${app}/AiSettings.cpp ${app}/BackgroundStatus.cpp ${app}/MovedPlugins.cpp ${app}/NoProbes.cpp
    ${app}/PluginCommands.cpp ${app}/SwitchPlugin.cpp ${app}/probes/ArchivePreviewProbe.cpp
    ${app}/probes/PluginUiPreview.cpp ${app}/probes/MenuFirstFrameProbe.cpp)
foreach(target IN ITEMS WinShun reuse_check)
    target_include_directories(${target} PRIVATE ${app} ${app}/platform ${src}/mcp ${src}/plugin ${src}/plugin/runner ${src}/capture ${repo}/third_party/zstd)
    target_link_libraries(${target} PRIVATE wscore Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Network Qt6::Svg Qt6::CorePrivate Qt6::GuiPrivate)
endforeach()
file(GLOB qml_files CONFIGURE_DEPENDS "${app}/qml/*.qml")
# Qt 6.10 尚未提供 Accessible.expanded，只在构建副本中移除这一处绑定。
set(share_controls "${app}/qml/ShareScanControls.qml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${share_controls}")
file(READ "${share_controls}" share_qml)
string(REPLACE "Accessible.expanded: controls.expanded" "" compatible_qml "${share_qml}")
if(compatible_qml STREQUAL share_qml)
    message(FATAL_ERROR "Review Qt 6.10 accessibility compatibility")
endif()
list(REMOVE_ITEM qml_files "${share_controls}")
set(share_copy "${CMAKE_CURRENT_BINARY_DIR}/qt610/ShareScanControls.qml")
file(CONFIGURE OUTPUT "${share_copy}" CONTENT "${compatible_qml}" @ONLY)
list(APPEND qml_files "${share_copy}")
foreach(file IN LISTS qml_files)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
    file(STRINGS "${file}" singleton REGEX "^pragma Singleton")
    if(singleton)
        set_source_files_properties("${file}" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
    endif()
endforeach()
qt_add_qml_module(WinShun URI WinShun VERSION 1.0 NO_IMPORT_SCAN NO_CACHEGEN NO_GENERATE_EXTRA_QMLDIRS
    QML_FILES ${qml_files})
file(GLOB_RECURSE themes "${app}/qml/themes/*.qml" "${app}/qml/themes/*.png")
qt_add_resources(WinShun themes PREFIX /qt/qml/WinShun BASE "${app}/qml" FILES ${themes})
file(GLOB brand "${repo}/resources/*.svg" "${repo}/resources/seasonal/*.png")
qt_add_resources(WinShun branding PREFIX /branding BASE "${repo}/resources" FILES ${brand})
file(GLOB fonts "${repo}/third_party/phosphor/*.ttf")
qt_add_resources(WinShun phosphor PREFIX /fonts BASE "${repo}/third_party/phosphor" FILES ${fonts})
file(GLOB gleaning "${repo}/resources/gleaning/*.png" "${repo}/resources/gleaning/*.svg" "${repo}/resources/gleaning/*.ttf")
qt_add_resources(WinShun gleaning PREFIX /qt/qml/WinShun BASE "${repo}/resources" FILES ${gleaning})
set_source_files_properties("${repo}/resources/ocr/package.json" PROPERTIES QT_RESOURCE_ALIAS ocr.json)
qt_add_resources(WinShun ocr PREFIX /components FILES "${repo}/resources/ocr/package.json")
add_library(miniz STATIC ${repo}/third_party/miniz/miniz.c)
file(GLOB zstd "${repo}/third_party/zstd/common/*.c" "${repo}/third_party/zstd/decompress/*.c" "${repo}/third_party/zstd/compress/*.c")
add_library(zstd_full STATIC ${zstd})
target_compile_definitions(zstd_full PRIVATE ZSTD_DISABLE_ASM)
target_include_directories(zstd_full PRIVATE ${repo}/third_party/zstd)
target_link_libraries(WinShun PRIVATE miniz zstd_full)
target_sources(WinShun PRIVATE ${core}/IndexService.h ${core}/SearchEngine.h ${core}/SystemCatalog.h ${core}/AppCatalog.h)
target_sources(WinShun PRIVATE Backends.cpp Icons.cpp Preview.cpp Windows.cpp
    UnsupportedApp.cpp UnsupportedDesktop.cpp UnsupportedPlugins.cpp)
set_target_properties(WinShun PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(ui_font AlibabaPuHuiTi-3-55-Regular.ttf)
configure_file("${repo}/resources/fonts/${ui_font}" "bin/fonts/${ui_font}" COPYONLY)

enable_testing()
foreach(test IN ITEMS tst_winshunuri tst_seasonaltheme tst_contextmenuguard)
    add_executable(${test} "${repo}/tests/${test}.cpp")
    target_link_libraries(${test} PRIVATE wscore Qt6::Test)
    add_test(NAME ${test} COMMAND ${test})
endforeach()
target_sources(tst_contextmenuguard PRIVATE ${app}/ContextMenuGuard.cpp)
target_include_directories(tst_contextmenuguard PRIVATE ${app})
target_link_libraries(tst_contextmenuguard PRIVATE Qt6::Quick)
foreach(view IN ITEMS settings clipboard search)
    add_test(NAME preview_${view} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/run-preview.sh"
        --build-dir "${CMAKE_CURRENT_BINARY_DIR}" ${view})
endforeach()
