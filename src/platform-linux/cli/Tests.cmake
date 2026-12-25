set(tests "${renamed}/tests")
function(access_unit name)
    set(source "${tests}/tst_${name}.cpp")
    if(name STREQUAL "mcp")
        # 此套件的目录夹具按 Windows 分隔符拼接，Qt 字符串换为本地路径。
        cli_read("${source}")
        string(REPLACE [=[\\]=] "/" body "${body}")
        set(source "${CMAKE_CURRENT_BINARY_DIR}/tst_mcp.cpp")
        file(CONFIGURE OUTPUT "${source}" CONTENT "${body}" @ONLY)
    endif()
    add_executable(tst_${name} "${source}" ${ARGN})
    target_link_libraries(tst_${name} PRIVATE Qt6::Test wscore)
    add_dependencies(official_plugins2 tst_${name})
    set(work "${repo}/build/c-${name}")
    file(MAKE_DIRECTORY "${work}/run" "${work}/tmp" "${work}/home")
    file(CHMOD "${work}/run" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    add_test(NAME tst_${name} COMMAND tst_${name})
    set_tests_properties(tst_${name} PROPERTIES LABELS access TIMEOUT 30 WORKING_DIRECTORY "${work}" ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;HOME=${work}/home;XDG_RUNTIME_DIR=${work}/run;XDG_CONFIG_HOME=${work}/home/config;XDG_DATA_HOME=${work}/home/data;XDG_CACHE_HOME=${work}/home/cache;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent;DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent;TMPDIR=${work}/tmp")
endfunction()
add_executable(access_fake_ws "${tests}/fake_ws.cpp")
target_link_libraries(access_fake_ws PRIVATE Qt6::Core)
access_unit(commandline ${app}/McpClients.cpp ${app}/CommandLine.cpp)
target_include_directories(tst_commandline PRIVATE ${app} ${app}/platform)
target_link_libraries(tst_commandline PRIVATE Qt6::Gui)
target_compile_definitions(tst_commandline PRIVATE WINSHUN_FAKE_WS="$<TARGET_FILE:access_fake_ws>")
add_dependencies(tst_commandline ws LinuxShunMcp access_fake_ws)
set_target_properties(tst_commandline PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
access_unit(mcp)
target_link_libraries(tst_mcp PRIVATE wsmcp)
target_compile_definitions(tst_mcp PRIVATE WINSHUN_MCP_RELAY="$<TARGET_FILE:LinuxShunMcp>")
add_dependencies(tst_mcp LinuxShunMcp)
access_unit(cli)
target_link_libraries(tst_cli PRIVATE wsmcp ws_commands)
target_compile_definitions(tst_cli PRIVATE WINSHUN_CLI="$<TARGET_FILE:ws>" WINSHUN_CLI_SKILL="${generated}/brand/skill/SKILL.md")
add_dependencies(tst_cli ws)
access_unit(aisettings ${port}/app/SettingsPlatform.cpp ${app}/AiSettings.cpp ${app}/Settings.cpp ${port}/app/IniWrites.cpp)
target_include_directories(tst_aisettings PRIVATE ${port}/app ${port}/core ${app} ${app}/platform ${src}/plugin ${mcp} ${repo}/third_party/miniz)
target_link_libraries(tst_aisettings PRIVATE linux_actions Qt6::Quick Qt6::Network Qt6::CorePrivate Qt6::GuiPrivate miniz)
get_test_property(tst_aisettings ENVIRONMENT ai_env)
set_tests_properties(tst_aisettings PROPERTIES ENVIRONMENT "${ai_env};WS_SETTING_VARIANT=0")
add_test(NAME tst_aisettings_write COMMAND tst_aisettings writableRoundTrip)
set_tests_properties(tst_aisettings_write PROPERTIES ENVIRONMENT "${ai_env};WS_SETTING_VARIANT=1" TIMEOUT 30 LABELS access)
target_compile_definitions(tst_aisettings PRIVATE WINSHUN_QML_DIR="${app}/qml")
access_unit(windowfind)
target_include_directories(tst_windowfind PRIVATE ${src}/plugin)
target_link_libraries(tst_windowfind PRIVATE window_access linux_actions)
target_compile_definitions(tst_windowfind PRIVATE WINSHUN_WINDOWFIND_MANIFEST="${generated}/share/linuxshun/plugins/linuxshun.window-find/plugin.json")
access_unit(explorertabs)
target_link_libraries(tst_explorertabs PRIVATE tab_rules)
add_dependencies(official_plugins2 LinuxShunWindowFind LinuxShunExplorerTabs nested_input)
set_target_properties(tst_cli PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
add_executable(access_security "${fixtures}/Access.cpp" ${app}/McpClients.cpp)
target_include_directories(access_security PRIVATE ${app} ${app}/platform)
target_link_libraries(access_security PRIVATE wsmcp Qt6::Test Qt6::Gui)
target_link_options(access_security PRIVATE -Wl,--wrap=getsockopt)
set_target_properties(access_security PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
add_dependencies(access_security LinuxShunMcp)
add_dependencies(official_plugins2 access_security failure_test)
add_test(NAME access_security COMMAND access_security)
get_test_property(tst_cli ENVIRONMENT isolation)
set_tests_properties(access_security PROPERTIES TIMEOUT 30 ENVIRONMENT "${isolation}" LABELS access)
# 嵌套输入复用原探针的会话、UID 与合成器检查，只给这份测试程序加点击。
cli_read("${port}/app/NestedInput.cpp")
string(REPLACE "#include \"../integration/tests/Input.inc\"" "" body "${body}")
string(PREPEND body "#include \"${port}/plugins/Desktop.h\"\n#include <QThreadPool>\n#include <QTimer>\n")
string(REPLACE [=[    if (QByteArrayView(argv[1]) == "page") {]=] [=[
    if (QByteArrayView(argv[1]).startsWith("close,")) {
        wl_display_disconnect(display);
        QGuiApplication app(argc,argv);
        auto& desktop=ws::plugins::desktop();
        const auto pid=QByteArray(argv[1]).mid(6).toUInt();
        for (int n=0;n<100;++n) {
            app.processEvents();
            for (auto* win:desktop.windows()) {
                if (win->pid()!=pid || !win->title().startsWith(u"AI ")) continue;
                QObject::connect(win,&KWayland::Client::PlasmaWindow::unmapped,&app,&QCoreApplication::quit);
                QTimer::singleShot(1500,&app,[]{QCoreApplication::exit(9);});
                win->requestClose();
                // KWayland 在工作线程上解码窗口图标，须在 QGuiApplication 之前收尾。
                const int result=app.exec();
                QThreadPool::globalInstance()->waitForDone();
                return result;
            }
            QThread::msleep(10);
        }
        qWarning("No matching confirmation for PID %u (%lld windows)",pid,(long long)desktop.windows().size());
        return 8;
    }
    if (QByteArrayView(argv[1]) == "page") {]=] body "${body}")
string(REPLACE "    } else if (mode == \"focus\") {" [=[
    } else if (mode.startsWith("click,")) {
        const auto xy = QByteArray(argv[1]).split(',');
        if (xy.size()!=3) return 2;
        org_kde_kwin_fake_input_pointer_motion_absolute(device,wl_fixed_from_int(xy[1].toInt()),wl_fixed_from_int(xy[2].toInt()));
        pause(55);
        org_kde_kwin_fake_input_button(device,BTN_LEFT,1);
        pause(35);
        org_kde_kwin_fake_input_button(device,BTN_LEFT,0);
    } else if (mode == "focus") {
]=] body "${body}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/AccessInput.cpp" CONTENT "${body}" @ONLY)
add_executable(access_input "${CMAKE_CURRENT_BINARY_DIR}/AccessInput.cpp")
set(kde "${repo}/build/deps/kde/usr")
client_protocol(access_input fake-input "${kde}/share/plasma-wayland-protocols/fake-input.xml")
target_include_directories(access_input PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${port}/app" "${kde}/include")
target_link_libraries(access_input PRIVATE Qt6::Core -l:libwayland-client.so.0 wscapture plugin_desktop)
add_dependencies(official_plugins2 access_input)
add_library(access_clock SHARED "${fixtures}/BootClock.cpp")
add_dependencies(official_plugins2 access_clock)
foreach(mode window dolphin host lifecycle kate firefox chromium bridge shortcuts)
    if(mode STREQUAL firefox AND NOT EXISTS "${repo}/build/deps/access/browsers/usr/lib/firefox-esr/firefox-esr")
        continue()
    endif()
    if(mode STREQUAL chromium AND NOT EXISTS "${repo}/build/deps/access/browsers/usr/lib/chromium/chromium")
        continue()
    endif()
    add_test(NAME access_${mode} COMMAND bash "${fixtures}/desktop.sh" "${generated}" ${mode})
    set_tests_properties(access_${mode} PROPERTIES TIMEOUT 30 LABELS access)
endforeach()

add_executable(access_repairs "${fixtures}/Repairs.cpp" ${app}/McpClients.cpp)
target_include_directories(access_repairs PRIVATE ${app} ${app}/platform)
target_link_libraries(access_repairs PRIVATE wsmcp Qt6::Test Qt6::Gui)
target_link_options(access_repairs PRIVATE -Wl,--wrap=fsync -Wl,--wrap=clock_gettime -Wl,--wrap=_ZNK9QFileInfo17canonicalFilePathEv
    -Wl,--wrap=_ZN2ws5posix8openPathERK10QByteArrayij)
set_target_properties(access_repairs PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
add_dependencies(access_repairs LinuxShunMcp)
add_dependencies(official_plugins2 access_repairs)
add_test(NAME access_repairs COMMAND access_repairs)
add_test(NAME access_backpressure COMMAND python3 "${fixtures}/backpressure.py" "$<TARGET_FILE:ws>")
set_tests_properties(access_repairs access_backpressure PROPERTIES ENVIRONMENT "${isolation}" TIMEOUT 20 LABELS access)
