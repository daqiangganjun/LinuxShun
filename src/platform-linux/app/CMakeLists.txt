file(GLOB headers CONFIGURE_DEPENDS "${app}/*.h" "${app}/platform/*.h")
foreach(header IN LISTS headers)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}")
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
upstream_block(unconfirmed "${src}/plugin/Install.cpp" "QStringList unconfirmed(" "} // namespace ws::plugin::install")
upstream_block(copyqTabs "${app}/CopyQFiles.cpp" "struct TabFile {" "// How many items")
upstream_block(copyqFile "${app}/CopyQFiles.cpp" "bool isCopyQ(" "Open tabs(")
upstream_block(fileFacts "${app}/FileFacts.cpp" "FileFacts::FileFacts(" "} // namespace ws")
upstream_block(pixelHash "${app}/ClipImage.cpp" "QByteArray imagePixelHash(" "bool dibRowsReady(")
upstream_block(importSource "${app}/ClipImport.cpp" "Source sourceOf(" "QString decodeText(")
qt_add_executable(WinShun ${app_files} ${types} ${app}/platform/TextRecognizer.h
    Backends.cpp SettingsPlatform.cpp Icons.cpp Windows.cpp UnsupportedApp.cpp ClipboardActions.cpp UnavailableActions.cpp)
if(TARGET linux_ocr)
    target_link_libraries(WinShun PRIVATE linux_ocr)
else()
    target_sources(WinShun PRIVATE OcrFallback.cpp)
endif()
add_library(linux_actions STATIC ${plugin_files} UnsupportedDesktop.cpp UnsupportedPlugins.cpp
    ${src}/plugin/Host.h ${src}/plugin/Runner.h)
add_executable(failure_test FailureTest.cpp)
target_link_libraries(failure_test PRIVATE linux_actions)
add_test(NAME failure_callbacks COMMAND failure_test)
target_link_libraries(WinShun PRIVATE linux_actions miniz zstd_full)
# 这些探针、发布入口与辅助服务仅验证目标文件，不把独立入口并入预览。
add_library(reuse_check OBJECT
    ${app}/AiSettings.cpp ${app}/BackgroundStatus.cpp ${app}/MovedPlugins.cpp ${app}/NoProbes.cpp
    ${app}/PluginCommands.cpp ${app}/SwitchPlugin.cpp ${app}/probes/ArchivePreviewProbe.cpp
    ${app}/probes/PluginUiPreview.cpp ${app}/probes/MenuFirstFrameProbe.cpp)
foreach(target IN ITEMS WinShun reuse_check linux_actions failure_test)
    target_include_directories(${target} PRIVATE . ${repo}/third_party/miniz ${app} ${app}/platform ${src}/mcp ${src}/plugin ${src}/plugin/runner ${src}/capture ${repo}/third_party/zstd)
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
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(STRINGS "${file}" singleton REGEX "^pragma Singleton")
    if(singleton)
        set_source_files_properties("${file}" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
    endif()
endforeach()
qt_add_qml_module(WinShun URI WinShun VERSION 1.0 NO_IMPORT_SCAN NO_CACHEGEN NO_GENERATE_EXTRA_QMLDIRS
    QML_FILES ${qml_files})
file(GLOB_RECURSE themes CONFIGURE_DEPENDS "${app}/qml/themes/*.qml" "${app}/qml/themes/*.png")
qt_add_resources(WinShun themes PREFIX /qt/qml/WinShun BASE "${app}/qml" FILES ${themes})
file(GLOB brand CONFIGURE_DEPENDS "${repo}/resources/*.svg" "${repo}/resources/seasonal/*.png")
qt_add_resources(WinShun branding PREFIX /branding BASE "${repo}/resources" FILES ${brand})
file(GLOB fonts CONFIGURE_DEPENDS "${repo}/third_party/phosphor/*.ttf")
qt_add_resources(WinShun phosphor PREFIX /fonts BASE "${repo}/third_party/phosphor" FILES ${fonts})
file(GLOB gleaning CONFIGURE_DEPENDS "${repo}/resources/gleaning/*.png" "${repo}/resources/gleaning/*.svg" "${repo}/resources/gleaning/*.ttf")
qt_add_resources(WinShun gleaning PREFIX /qt/qml/WinShun BASE "${repo}/resources" FILES ${gleaning})
set_source_files_properties("${repo}/resources/ocr/package.json" PROPERTIES QT_RESOURCE_ALIAS ocr.json)
qt_add_resources(WinShun ocr PREFIX /components FILES "${repo}/resources/ocr/package.json")
set_target_properties(WinShun PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(ui_font AlibabaPuHuiTi-3-55-Regular.ttf)
configure_file("${repo}/resources/fonts/${ui_font}" "${generated}/bin/fonts/${ui_font}" COPYONLY)

add_executable(tst_contextmenuguard ${repo}/tests/tst_contextmenuguard.cpp ${app}/ContextMenuGuard.cpp)
target_include_directories(tst_contextmenuguard PRIVATE ${app})
target_link_libraries(tst_contextmenuguard PRIVATE wscore Qt6::Test Qt6::Quick)
add_test(NAME tst_contextmenuguard COMMAND tst_contextmenuguard)

# 上游的编辑器、安装与导入单元夹有平台入口。共用权限、初始化和名称规则。
upstream_block(editorInit "${app}/SettingsEditor.cpp" "void SettingsEditor::useOcrPackage" "    TaskbarWatch& watch")
upstream_block(tapName "${app}/SettingsEditor.cpp" "QString SettingsEditor::tapKeyName(" "QString SettingsEditor::recordClipboardDoubleTap")
upstream_block(tapActions "${app}/SettingsEditor.cpp" "QVariantList SettingsEditor::doubleTapActions()" "void SettingsEditor::setDoubleCtrlKey")
