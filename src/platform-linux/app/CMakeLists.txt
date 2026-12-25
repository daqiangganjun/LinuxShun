file(GLOB headers CONFIGURE_DEPENDS "${app}/*.h" "${app}/platform/*.h")
foreach(header IN LISTS headers)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}")
    file(STRINGS "${header}" registration REGEX "^ +QML_(ELEMENT|NAMED_ELEMENT)")
    if(registration AND NOT header MATCHES "(DialogBar|FolderMenu|Onboarding|QuickLook|PluginUiManager)\\.h")
        list(APPEND types "${header}")
    endif()
endforeach()
set(app_files
    DropPie HealthMonitor BackgroundStatus FilePreview ThumbnailHost ThumbnailProvider VideoView SavedWindowSize
    main App AppPlugins SwitchPlugin AiSettings AppIndex AppClipboardWindow AppLauncherWindow AppHotkeys AppSettingsWindow AppTray
    WindowPlacer Updater SettingsEditorAi Settings Clipboard ClipModel
    Launcher LauncherActions LauncherHints LauncherHome LauncherPanel LauncherPlugins LauncherPreview
    LauncherRows LauncherScope LauncherSearch ResultModel FavoritesSettings UserAppsSettings
    SystemTheme PluginSettings PluginGallery ContentPane Phosphor Backup CliSetup
    ActivityText ArchiveRows AuthorMark BackupFiles ClipBackupFiles ClipImportJob ClipImport CopyQFiles ColorSwatch
    ColorText ContentTable ContextMenuGuard DisplayProfile DisplayRows DragPicture DropPieText Elide
    FolderSizes FrameReveal GleaningScene IconBadge LineHighlighter MarkdownPreview PanelColumns
    PhosphorGlyph PictureEdits PieGeometry PieLabels PluginReadme PointerAfterKeys PointerAim ReadingStyle
    SettingsNavigation SettingsSearch SettingsSync SettingsSyncFiles SiteIconImage StyleHook SvgIcon Switches
    TextCheck TextField TextLineSpacing UpdateDelta UpdateDeltaMake WarmMotto WebFavorites WebSuggester
    platform/FormulaModel platform/OcrPackage platform/OcrFiles platform/OcrTable platform/PageRead
    platform/SiteIcons platform/TrayBadge)
list(TRANSFORM app_files PREPEND "${app}/")
list(TRANSFORM app_files APPEND ".cpp")
set(plugin_files Details ZeroCode AiBridge TranslateText Host Session Catalog Gallery Items Manifest Merge PluginUiSpec ToastPolicy Updates)
list(TRANSFORM plugin_files PREPEND "${src}/plugin/")
list(TRANSFORM plugin_files APPEND ".cpp")
set_source_files_properties(${src}/plugin/Merge.cpp PROPERTIES COMPILE_OPTIONS "-include;QDir")
upstream_block(unconfirmed "${src}/plugin/Install.cpp" "QStringList unconfirmed(" "} // namespace ws::plugin::install")
upstream_block(monoLogo "${app}/platform/MonoLogo.cpp" "namespace ws::monologo {" "HICON icon(")
upstream_block(fileFacts "${app}/FileFacts.cpp" "FileFacts::FileFacts(" "} // namespace ws")
find_package(Qt6 REQUIRED COMPONENTS Widgets DBus)
set(kde "${repo}/build/deps/kde/usr")
set_source_files_properties("${port}/preview/Preview.cpp" PROPERTIES COMPILE_DEFINITIONS "main=linuxPreviewMain")
qt_add_executable(WinShun ${app_files} "${CMAKE_CURRENT_BINARY_DIR}/linux/SettingsEditor.cpp" ${types} ${app}/platform/TextRecognizer.h
    IndexDesktop.cpp PluginKeys.cpp LinuxUpdater.cpp ProfileSafety.cpp BackupIO.cpp IniWrites.cpp LinuxStartup.cpp SessionWatch.cpp Desktop.cpp DesktopTest.cpp
    PiePlatform.cpp ProcessUsage.cpp DiagnosticExport.cpp PreviewPlatform.cpp MediaSound.cpp Backends.cpp SettingsPlatform.cpp Icons.cpp Windows.cpp UnsupportedApp.cpp ClipboardActions.cpp UnavailableActions.cpp)
target_sources(WinShun PRIVATE ${app}/platform/TextRecognizer.cpp)
add_library(linux_actions STATIC PageNetwork.cpp DesktopShell.cpp FileTransfer.cpp CaptureRunner.cpp ${plugin_files} UnsupportedDesktop.cpp UnsupportedPlugins.cpp
    ${src}/plugin/Host.h ${src}/plugin/Runner.h)
add_library(desktop_open STATIC OpenUri.cpp)
target_include_directories(desktop_open PUBLIC . PRIVATE "${kde}/include/glib-2.0" "${kde}/include/gio-unix-2.0" "${kde}/lib/x86_64-linux-gnu/glib-2.0/include")
target_link_libraries(desktop_open PUBLIC Qt6::DBus -l:libgio-2.0.so.0 -l:libglib-2.0.so.0 -l:libgobject-2.0.so.0)
add_library(desktop_links STATIC OpenLinks.cpp)
target_link_libraries(desktop_links PUBLIC desktop_open Qt6::Gui)
add_executable(failure_test FailureTest.cpp)
target_link_libraries(failure_test PRIVATE linux_actions)
add_test(NAME failure_callbacks COMMAND failure_test)
target_link_libraries(WinShun PRIVATE linux_actions plugin_services capture_translation miniz zstd_full Qt6::Widgets Qt6::DBus
    -l:libKF6GlobalAccel.so.6 -l:libKF6StatusNotifierItem.so.6 -l:libLayerShellQtInterface.so.6 -l:libcrypto.so.3)
target_include_directories(linux_actions PRIVATE "${port}/plugins")
qt_add_resources(WinShun switch_words PREFIX /winshun BASE "${core}" FILES "${core}/places.txt")
target_include_directories(WinShun SYSTEM PRIVATE "${kde}/include" "${kde}/include/KF6/KGlobalAccel"
    "${kde}/include/KF6/KStatusNotifierItem" "${kde}/include/x86_64-linux-gnu")
target_link_libraries(linux_actions PUBLIC desktop_links Qt6::DBus Qt6::Widgets -l:libgio-2.0.so.0 -l:libglib-2.0.so.0 -l:libgobject-2.0.so.0)
set_source_files_properties(DesktopShell.cpp FileTransfer.cpp TransferTest.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${kde}/include/glib-2.0;${kde}/include/gio-unix-2.0;${kde}/lib/x86_64-linux-gnu/glib-2.0/include")
add_test(NAME desktop_session COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/live-test.sh" "$<TARGET_FILE:WinShun>" "${port}")
# 这些探针、发布入口与辅助服务仅验证目标文件，不把独立入口并入预览。
add_library(reuse_check OBJECT
    ${app}/MovedPlugins.cpp ${app}/NoProbes.cpp
    ${app}/PluginCommands.cpp ${app}/probes/ArchivePreviewProbe.cpp
    ${app}/probes/PluginUiPreview.cpp ${app}/probes/MenuFirstFrameProbe.cpp)
foreach(target IN ITEMS WinShun reuse_check linux_actions failure_test)
    target_include_directories(${target} PRIVATE . ${repo}/third_party/miniz ${app} ${app}/platform ${src}/mcp ${src}/plugin ${src}/plugin/runner ${src}/capture ${repo}/third_party/zstd)
    target_link_libraries(${target} PRIVATE wscore Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Network Qt6::Svg Qt6::CorePrivate Qt6::GuiPrivate)
endforeach()
file(GLOB qml_files CONFIGURE_DEPENDS "${app}/qml/*.qml")
include(LinuxSources.cmake)
include(Pages.cmake)
target_sources(WinShun PRIVATE SwitchPlaces.cpp)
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
foreach(asset IN LISTS brand)
    get_filename_component(filename "${asset}" NAME)
    set_source_files_properties("${asset}" PROPERTIES QT_RESOURCE_ALIAS "${filename}")
endforeach()
qt_add_resources(WinShun branding PREFIX /branding BASE "${repo}/resources" FILES ${brand})
file(GLOB fonts CONFIGURE_DEPENDS "${repo}/third_party/phosphor/*.ttf")
qt_add_resources(WinShun phosphor PREFIX /fonts BASE "${repo}/third_party/phosphor" FILES ${fonts})
file(GLOB gleaning CONFIGURE_DEPENDS "${repo}/resources/gleaning/*.png" "${repo}/resources/gleaning/*.svg" "${repo}/resources/gleaning/*.ttf")
qt_add_resources(WinShun gleaning PREFIX /qt/qml/WinShun BASE "${repo}/resources" FILES ${gleaning})
set_source_files_properties("${repo}/resources/ocr/package.json" PROPERTIES QT_RESOURCE_ALIAS ocr.json)
qt_add_resources(WinShun ocr PREFIX /components FILES "${repo}/resources/ocr/package.json")
set_target_properties(WinShun PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(ui_font AlibabaPuHuiTi-3-55-Regular.ttf)
configure_file("${repo}/resources/fonts/${ui_font}" "${generated}/share/linuxshun/fonts/${ui_font}" COPYONLY)

add_executable(tst_contextmenuguard ${repo}/tests/tst_contextmenuguard.cpp ${app}/ContextMenuGuard.cpp)
target_include_directories(tst_contextmenuguard PRIVATE ${app})
target_link_libraries(tst_contextmenuguard PRIVATE wscore Qt6::Test Qt6::Quick)
add_test(NAME tst_contextmenuguard COMMAND tst_contextmenuguard)

# 上游的编辑器、安装与导入单元夹有平台入口。共用权限、初始化和名称规则。
upstream_block(editorInit "${app}/SettingsEditor.cpp" "void SettingsEditor::useOcrPackage" "    TaskbarWatch& watch")
upstream_block(doubleKey "${app}/SettingsEditor.cpp" "void SettingsEditor::setDoubleCtrl(bool" "void SettingsEditor::setClipboardDoubleTap(")
upstream_block(processFamily "${app}/platform/ProcessUsage.cpp" "std::vector<const Process*> family(" "namespace {\n\nenum class Owner")
upstream_block(windowMatching "${app}/platform/WindowSearch.cpp" "SearchResults matching(" "bool current(")
upstream_block(clipboardTap "${app}/SettingsEditor.cpp" "void SettingsEditor::setClipboardDoubleTap(" "QString SettingsEditor::tapKeyName(")
upstream_block(tapName "${app}/SettingsEditor.cpp" "QString SettingsEditor::tapKeyName(" "QString SettingsEditor::recordClipboardDoubleTap")
upstream_block(tapActions "${app}/SettingsEditor.cpp" "QVariantList SettingsEditor::doubleTapActions()" "void SettingsEditor::setDoubleCtrlKey")

add_executable(update_test UpdateTest.cpp ${app}/Updater.cpp LinuxUpdater.cpp IniWrites.cpp ${app}/Updater.h ${app}/Settings.cpp SettingsPlatform.cpp)
target_include_directories(update_test PRIVATE . ${app} ${app}/platform ${src}/plugin ${src}/mcp ${src}/capture ${src}/plugin/runner)
target_link_libraries(update_test PRIVATE linux_actions wscore Qt6::Qml Qt6::Quick Qt6::Network Qt6::CorePrivate Qt6::GuiPrivate)
add_test(NAME update_feed COMMAND update_test)
foreach(scale IN ITEMS 1.25 1.5 1.75)
    add_test(NAME desktop_scale_${scale} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/live-test.sh"
        "$<TARGET_FILE:WinShun>" "${port}" "${scale}" scale)
endforeach()

upstream_block(pluginValues "${src}/plugin/Secrets.cpp" "const Setting* declared(" "} // namespace ws::plugin::secrets")
upstream_block(validCredential "${app}/BackupSecrets.cpp" "bool validName(" "// The two keys of a password")
upstream_block(backupSeal "${app}/BackupSecrets.cpp" "QByteArray seal(" "void useRoot(")
target_sources(WinShun PRIVATE Credentials.h Credentials.cpp)
set_source_files_properties("${app}/VideoView.cpp" MediaSound.cpp PROPERTIES INCLUDE_DIRECTORIES
    "${kde}/include/x86_64-linux-gnu/qt6;${kde}/include/x86_64-linux-gnu/qt6/QtMultimedia")
target_link_libraries(WinShun PRIVATE -l:libQt6Multimedia.so.6)
qt_add_resources(WinShun copy_sound PREFIX /sounds BASE "${repo}/resources/sounds" FILES "${repo}/resources/sounds/copy.wav")

upstream_block(sealTest "${repo}/tests/tst_backup.cpp" "    void sealsThePasswords()" "    void keepsThemInTheCredentialManager()")
add_executable(data_test DataTest.cpp ProfileSafety.cpp BackupIO.cpp Credentials.h Credentials.cpp IniWrites.cpp ${app}/Settings.cpp
    ${app}/SettingsSyncFiles.cpp ${app}/BackupFiles.cpp)
target_include_directories(data_test PRIVATE . ${app} ${app}/platform ${src}/plugin ${src}/mcp ${src}/capture ${src}/plugin/runner ${repo}/third_party/miniz)
target_include_directories(data_test SYSTEM PRIVATE "${kde}/include" "${kde}/include/x86_64-linux-gnu")
target_link_libraries(data_test PRIVATE linux_actions plugin_services wscore Qt6::Test Qt6::Qml Qt6::Quick Qt6::Network Qt6::CorePrivate Qt6::GuiPrivate
    -l:libcrypto.so.3 miniz)
add_test(NAME desktop_data COMMAND data_test)
add_executable(secrets_test SecretsTest.cpp Credentials.h Credentials.cpp ProfileSafety.cpp IniWrites.cpp ${app}/Settings.cpp ${port}/data-plugins/SyncWallet.cpp)
target_include_directories(secrets_test PRIVATE . ${app} ${app}/platform ${src}/plugin ${src}/mcp ${src}/capture ${src}/plugin/runner)
target_include_directories(secrets_test SYSTEM PRIVATE "${kde}/include" "${kde}/include/x86_64-linux-gnu")
target_link_libraries(secrets_test PRIVATE linux_actions plugin_services sync_engine wscore Qt6::Test Qt6::Qml Qt6::Quick Qt6::Network Qt6::CorePrivate Qt6::GuiPrivate -l:libcrypto.so.3)
add_test(NAME desktop_secrets COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/secrets-test.sh" "$<TARGET_FILE:secrets_test>")
set_tests_properties(desktop_secrets PROPERTIES TIMEOUT 30)
add_executable(open_test OpenTest.cpp)
target_link_libraries(open_test PRIVATE desktop_links Qt6::Test)
add_test(NAME desktop_open COMMAND open_test)
set_tests_properties(desktop_open PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent")
add_executable(transfer_test TransferTest.cpp FileTransfer.cpp)
target_link_libraries(transfer_test PRIVATE wscore Qt6::Test -l:libgio-2.0.so.0 -l:libglib-2.0.so.0 -l:libgobject-2.0.so.0)
add_test(NAME file_transfer COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/transfer-test.sh" "$<TARGET_FILE:transfer_test>")
set_tests_properties(file_transfer PROPERTIES TIMEOUT 30)
set_tests_properties(desktop_data update_feed PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_test(NAME desktop_software COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/live-test.sh"
    "$<TARGET_FILE:WinShun>" "${port}" 1 software)
include(Input.cmake)
foreach(scenario IN ITEMS tools host2 preview2 pages review instant indexing quota mixed latency conflict service crash config release fallback)
    add_test(NAME desktop_${scenario} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/live-test.sh"
        "$<TARGET_FILE:WinShun>" "${port}" 1 ${scenario})
endforeach()

upstream_block(validPluginKeys "${app}/platform/PluginHotkeys.cpp" "bool PluginHotkeys::valid(" "QJsonObject PluginHotkeys::replace(")
set(bundle "share/linuxshun/plugins/winshun.capture")
file(READ "${src}/capture-plugin/package/plugin.json" metadata)
string(JSON metadata SET "${metadata}" runtime program "\"WinShunCapture\"")
string(JSON metadata SET "${metadata}" runtime args "[\"--plugin\"]")
string(JSON metadata SET "${metadata}" permissions "[\"ui\",\"clipboard:write\",\"notifications\",\"winshun:open\"]")
string(JSON metadata SET "${metadata}" commands 0 description zh "\"截图、录屏、演示、长截图、拼图、贴图、识别屏幕文字、表格、翻译与截图设置\"")
string(JSON metadata SET "${metadata}" commands 0 description en "\"Capture, record, present, scroll, combine, pin, read text and tables, translate and configure screenshots\"")
string(JSON metadata SET "${metadata}" name zh "\"截图与贴图\"")
string(JSON metadata SET "${metadata}" name en "\"Capture and pin\"")
string(JSON metadata SET "${metadata}" description zh "\"截图、录屏、演示、标注、长截图、拼图、贴图、识字与翻译\"")
string(JSON metadata SET "${metadata}" description en "\"Capture, record, present, scroll, annotate, combine, pin, read and translate\"")
file(CONFIGURE OUTPUT "${generated}/${bundle}/plugin.json" CONTENT "${metadata}" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}/capture-plugin/package/plugin.json")
install(FILES "${generated}/${bundle}/plugin.json" DESTINATION "${bundle}")
add_dependencies(WinShun WinShunCapture WinShunExtract)
include(clipboard/Clipboard.cmake)
include(clipboard/Tests.cmake)
add_test(NAME desktop_focus COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/live-test.sh" "$<TARGET_FILE:WinShun>" "${port}" 1 focus)
set_tests_properties(desktop_focus PROPERTIES TIMEOUT 30)
add_custom_target(focus_stress COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/live-test.sh"
    "$<TARGET_FILE:WinShun>" "${port}" 1 stress DEPENDS WinShun USES_TERMINAL)
set_source_files_properties(DesktopTest.cpp PROPERTIES COMPILE_OPTIONS "-O1")
set_tests_properties(desktop_tools PROPERTIES TIMEOUT 30)
set_tests_properties(desktop_preview2 desktop_host2 desktop_pages PROPERTIES TIMEOUT 30)
add_test(NAME installed_commands COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/installed-test.sh" "${generated}" "${port}" installed-commands)
set_tests_properties(installed_commands PROPERTIES TIMEOUT 30)
add_executable(tst_markdownpreview ${repo}/tests/tst_markdownpreview.cpp ${app}/MarkdownPreview.cpp)
target_include_directories(tst_markdownpreview PRIVATE ${app})
target_link_libraries(tst_markdownpreview PRIVATE wscore Qt6::Gui Qt6::Test)
add_test(NAME tst_markdownpreview COMMAND tst_markdownpreview)
foreach(part base desktop switches storage media network secrets capture translate errors paste visual reader cloud)
    add_test(NAME host_${part} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/installed-test.sh"
        "${generated}" "${port}" installed-pack-${part})
    set_tests_properties(host_${part} PROPERTIES TIMEOUT 30)
endforeach()
