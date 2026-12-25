set(hostdir "${generated}/app/linux")
function(cli_read path)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" text)
    set(body "${text}" PARENT_SCOPE)
endfunction()
target_sources(linux_actions PRIVATE "${app}/McpClients.cpp")
target_link_libraries(linux_actions PUBLIC wsmcp_proto)
target_sources(linuxshun PRIVATE "${src}/plugin/Tools.cpp")
target_sources(linuxshun PRIVATE "${app}/CommandLine.cpp" "${app}/AppAi.cpp" "${app}/PluginCommands.cpp" AiScreen.cpp)
target_link_libraries(linuxshun PRIVATE wsmcp)
target_include_directories(linuxshun PRIVATE "${port}/core")
target_compile_options(linuxshun PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-include;${linuxcli}/AiForward.h>")

upstream_block(aiMethods "${app}/App.h" "    void applyMcp();" "    void applyAiBridge();")
upstream_block(aiCatalog "${app}/App.h" "    aisettings::State aiState()" "    mcp::ToolResult openAiSettings(")
upstream_block(aiBatch "${app}/App.h" "    struct AiFailure {" "    // The drop pie's copies")
upstream_block(aiMembers "${app}/App.h" "    struct ScreenshotAsk {" "    QString m_winVState;")
upstream_block(aiServices "${app}/App.h" "    std::unique_ptr<SearchEngine> m_mcpEngine;" "    std::unique_ptr<plugin::AiBridge> m_aiBridge;")
file(READ "${generated}/aiMembers.inc" fields)
string(REPLACE "HMONITOR monitor" "QPointer<QScreen> monitor" fields "${fields}")
file(CONFIGURE OUTPUT "${generated}/aiLinuxMembers.inc" CONTENT "${fields}" @ONLY)
upstream_block(mcpTransfer "${port}/capture/Desktop.cpp" "namespace {\nstruct Transfer {" "QImage Output::allocateRaw")
upstream_block(mcpReadFrame "${port}/capture/Desktop.cpp" "static bool transferFrames(" "bool freeze(")

# 保持上游翻译文件原样，只给 Linux 构建补充连接提示。
set(client_ts "${hostdir}/linuxshun_en.ts")
file(READ "${client_ts}" body)
set(client_strings [=[
<context>
    <name>McpClients</name>
    <message><source>配置刚刚发生变化，请重试。已保留其他程序的修改。</source><translation>The configuration changed. Other changes were kept. Please retry.</translation></message>
    <message><source>配置正在修改，请稍后重试</source><translation>The configuration is busy. Please retry shortly.</translation></message>
    <message><source>现有 linuxshun 项不是对象，已保留原配置。</source><translation>The linuxshun entry is not an object. The configuration was kept.</translation></message>
    <message><source>检测到自定义启动参数，已保留原配置。请手动核对 linuxshun 的 command 和 args。</source><translation>Custom launch arguments were found. The configuration was kept. Review command and args for linuxshun.</translation></message>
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
