# 只处理 AI 页所需的构建副本，避免与并行移植中的宿主源码交叉写入。
set(hostdir "${generated}/app/linux")
function(cli_replace_source target original replacement)
    get_target_property(all "${target}" SOURCES)
    get_filename_component(name "${original}" NAME)
    list(FILTER all EXCLUDE REGEX "(^|/)${name}$")
    list(APPEND all "${replacement}")
    set_property(TARGET "${target}" PROPERTY SOURCES "${all}")
endfunction()
function(cli_omit before after)
    string(FIND "${body}" "${before}" start)
    string(FIND "${body}" "${after}" end)
    if(start LESS 0 OR end LESS_EQUAL start)
        message(FATAL_ERROR "Review AI host integration: ${before}")
    endif()
    string(SUBSTRING "${body}" 0 ${start} head)
    string(SUBSTRING "${body}" ${end} -1 tail)
    set(body "${head}${tail}" PARENT_SCOPE)
endfunction()
function(cli_read path)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" text)
    set(body "${text}" PARENT_SCOPE)
endfunction()
function(cli_save target name)
    set(copy "${CMAKE_CURRENT_BINARY_DIR}/host/${name}.cpp")
    file(CONFIGURE OUTPUT "${copy}" CONTENT "${body}" @ONLY)
    cli_replace_source(${target} "${name}.cpp" "${copy}")
endfunction()

cli_read("${port}/app/UnsupportedApp.cpp")
cli_omit("auto cli::binFolder()" "void FilePreview::setDark(")
cli_omit("auto mcpclients::relayPath()" "void PluginUpdates::setList(")
cli_save(WinShun UnsupportedApp)
cli_read("${port}/app/UnavailableActions.cpp")
cli_omit("void SettingsEditor::copyMcpSnippet(" "} // namespace ws")
cli_save(WinShun UnavailableActions)
cli_read("${port}/app/UnsupportedDesktop.cpp")
cli_omit("void mcpclients::connect(" "auto taskbar::isWindows11()")
cli_save(linux_actions UnsupportedDesktop)
target_sources(linux_actions PRIVATE "${app}/McpClients.cpp")
target_sources(WinShun PRIVATE "${app}/CommandLine.cpp" "${app}/AppAi.cpp" "${app}/PluginCommands.cpp" AiScreen.cpp)
target_link_libraries(WinShun PRIVATE wsmcp)
target_include_directories(WinShun PRIVATE "${port}/core")
target_compile_options(WinShun PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-include;${linuxcli}/AiForward.h>")

upstream_block(aiMethods "${app}/App.h" "    void applyMcp();" "    void applyAiBridge();")
upstream_block(aiCatalog "${app}/App.h" "    aisettings::State aiState()" "    mcp::ToolResult openAiSettings(")
upstream_block(aiBatch "${app}/App.h" "    struct AiFailure {" "    // The drop pie's copies")
upstream_block(aiMembers "${app}/App.h" "    struct ScreenshotAsk {" "    QString m_winVState;")
upstream_block(aiServices "${app}/App.h" "    std::unique_ptr<SearchEngine> m_mcpEngine;" "    std::unique_ptr<plugin::AiBridge> m_aiBridge;")
upstream_block(aiPluginSwitch "${app}/AppPlugins.cpp" "void App::setPluginSwitch(" "#endif\nvoid App::applyPlugins()")
cli_read("${port}/app/LinuxApp.inc")
string(REPLACE "    void showSettingsFor(const QString&);" "public:\n    Q_INVOKABLE void showSettingsFor(const QString&);\n    Q_INVOKABLE QVariantMap undoSettingsBatch(quint64);\nprivate:" body "${body}")
file(READ "${generated}/aiMembers.inc" fields)
string(REPLACE "HMONITOR monitor" "QPointer<QScreen> monitor" fields "${fields}")
string(APPEND body "
#include \"aiMethods.inc\"
#include \"aiCatalog.inc\"
#include \"aiBatch.inc\"
    void applyAiBridge();
    mcp::Services toolServices() const;
    void confirmScreenshot(const mcp::ScreenshotRequest&,std::function<void(mcp::ScreenshotTaken)>);
    Q_INVOKABLE void screenshotAnswered(int);
    void setPluginSwitch(const QString&,bool);
    PluginSettings* pluginPage(const QString&);
    QString m_mcpPipe;
    QTimer m_cliTallyTimer;
${fields}
#include \"aiServices.inc\"
    std::unique_ptr<plugin::AiBridge> m_aiBridge;
    std::unique_ptr<PluginCommands> m_pluginCommands;
")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/host/LinuxApp.inc" CONTENT "${body}" @ONLY)
target_include_directories(WinShun BEFORE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/host")
cli_read("${app}/App.cpp")
string(PREPEND body "#include \"McpServer.h\"\n#include \"McpTools.h\"\n#include \"PluginCommands.h\"\n#include \"AiBridge.h\"\n")
string(REPLACE "    m_appliedSettings = m_settings;" "    applyMcp();\n    m_appliedSettings = m_settings;" body "${body}")
string(REPLACE "App::~App()\n{" "App::~App()\n{\n    m_settings.mcp = false;\n    applyMcp();" body "${body}")
cli_save(WinShun App)
file(READ "${hostdir}/SettingsWindow.qml" body)
foreach(section AiAccessSection AiCommandLineSection AiClientsSection AiPrivacySection)
    string(REPLACE "${section} {\n                linuxUnavailable: true\n                enabled: false\n" "${section} {\n" body "${body}")
endforeach()
string(REPLACE "import WinShun\n" "import WinShun\nimport \"linuxai\" as LinuxAi\n" body "${body}")
foreach(section AiAccessSection AiCommandLineSection AiClientsSection)
    # 保留源字符串和翻译上下文，显示已翻译的文字时才去除平台后缀。
    set(original "${app}/qml/${section}.qml")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" qml)
    string(REGEX REPLACE [=[(qsTr\("[^"]*\.exe[^"]*"\))]=] [=[\1.replace(".exe", "")]=] qml "${qml}")
    set(copy "${CMAKE_CURRENT_BINARY_DIR}/linuxai/${section}.qml")
    file(CONFIGURE OUTPUT "${copy}" CONTENT "${qml}" @ONLY)
    list(APPEND ai_views "${copy}")
    string(REPLACE "${section} {" "LinuxAi.${section} {" body "${body}")
endforeach()
qt_add_resources(WinShun ai_pages PREFIX /qt/qml/WinShun BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${ai_views})
file(CONFIGURE OUTPUT "${hostdir}/SettingsWindow.qml" CONTENT "${body}" @ONLY)
upstream_block(mcpTransfer "${port}/capture/Desktop.cpp" "namespace {\nstruct Transfer {" "QImage Output::allocateRaw")
upstream_block(mcpReadFrame "${port}/capture/Desktop.cpp" "static bool transferFrames(" "bool freeze(")

# 保持上游翻译文件原样，只给 Linux 构建补充连接提示。
set(client_ts "${hostdir}/winshun_en.ts")
file(READ "${client_ts}" body)
set(client_strings [=[
<context>
    <name>McpClients</name>
    <message><source>配置刚刚发生变化，请重试。已保留其他程序的修改。</source><translation>The configuration changed. Other changes were kept. Please retry.</translation></message>
    <message><source>配置正在修改，请稍后重试</source><translation>The configuration is busy. Please retry shortly.</translation></message>
    <message><source>现有 winshun 项不是对象，已保留原配置。</source><translation>The winshun entry is not an object. The configuration was kept.</translation></message>
    <message><source>检测到自定义启动参数，已保留原配置。请手动核对 winshun 的 command 和 args。</source><translation>Custom launch arguments were found. The configuration was kept. Review command and args for winshun.</translation></message>
    <message><source>现有连接不是 stdio 类型，已保留原配置。</source><translation>The existing connection uses another transport. Its configuration was kept.</translation></message>
    <message><source>Claude Code 的命令会重建此项，无法保留自定义字段。请手动更新 command，原配置未改动。</source><translation>Claude Code would replace custom fields. Update command manually. The configuration was kept.</translation></message>
    <message><source>claude mcp remove 没有成功（退出码 %1）。请检查 Claude Code 后重试。</source><translation>claude mcp remove failed (exit code %1). Check Claude Code and retry.</translation></message>
    <message><source>已配置，无需修改</source><translation>Already configured.</translation></message>
    <message><source>无法备份配置，未修改原文件</source><translation>Could not back up the configuration. The original file was kept.</translation></message>
    <message><source>无法仅修改本项，已保留原配置</source><translation>Could not update this entry safely. The configuration was kept.</translation></message>
</context>
]=])
string(REPLACE "</TS>" "${client_strings}</TS>" body "${body}")
file(CONFIGURE OUTPUT "${client_ts}" CONTENT "${body}" @ONLY)
