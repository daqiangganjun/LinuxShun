set(integration "${port}/integration")
set(adapted "${generated}/integration")
set_source_files_properties("${integration}/Integration.cpp" "${adapted}/Desktop.cpp" "${adapted}/Paster.cpp" TARGET_DIRECTORY WinShun PROPERTIES INCLUDE_DIRECTORIES "${integration};${adapted};${port}/app/clipboard")
target_sources(WinShun PRIVATE "${integration}/Integration.cpp" "${integration}/Accessibility.cpp"
    "${integration}/Accessibility.h" "${integration}/Probe.cpp")
function(integration_copy file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(READ "${file}" text)
    set(body "${text}" PARENT_SCOPE)
    set(path "${file}" PARENT_SCOPE)
endfunction()

get_target_property(files WinShun SOURCES)
list(FILTER files EXCLUDE REGEX "(^|/)(Desktop|clipboard/Paster)[.]cpp$")
set_property(TARGET WinShun PROPERTY SOURCES "${files}")
integration_copy("${port}/app/Desktop.cpp")
port_patch("    package::listen(this," [=[    integration::attach(this, &m_settingsReload, m_desktop.get(), &m_settings, m_apps.get(), m_history.get(), m_favorites.get(),
        [this]() -> QQmlEngine* { if (!m_qml && !createWindow()) return nullptr; return m_qml.get(); },
        [this](const QString& command) { handleCommand(command); });
    package::listen(this,]=])
file(CONFIGURE OUTPUT "${adapted}/Desktop.cpp" CONTENT "#include \"Bridge.h\"\n${body}" @ONLY)
integration_copy("${port}/app/clipboard/Paster.cpp")
port_patch("bool send(bool insert, bool terminal)" "bool send(bool insert, bool terminal, unsigned nav=0)")
port_patch("if (!insert) key(KEY_LEFTCTRL," "if (!insert && nav!=KEY_ENTER) key(KEY_LEFTCTRL,")
port_patch("key(insert ? KEY_INSERT : KEY_V," "key(nav ? nav : insert ? KEY_INSERT : KEY_V,")
port_patch("locked = on;" "locked = on; emit changed();")
file(CONFIGURE OUTPUT "${adapted}/Paster.cpp" CONTENT "#include \"Accessibility.h\"\n#include \"Bridge.h\"\n${body}\n#include \"Focus.inc\"\n" @ONLY)

target_sources(WinShun PRIVATE "${adapted}/Paster.cpp" "${adapted}/Desktop.cpp")

integration_copy("${app}/DialogBarSuggestions.h")
port_patch("inline QString suggestionPath(QString path)\n{" "inline QString suggestionPath(QString path)\n{\n    if (path.startsWith(u'/')) return QDir::cleanPath(path);")
file(CONFIGURE OUTPUT "${adapted}/Suggestions.h" CONTENT "${body}" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${integration}/settings.py")
execute_process(COMMAND python3 "${integration}/settings.py" "${generated}/app/linux/SettingsWindow.qml" COMMAND_ERROR_IS_FATAL ANY)
add_executable(access_worker "${integration}/AccessWorker.cpp")
target_link_libraries(access_worker PRIVATE Qt6::Core Qt6::DBus)
set_target_properties(access_worker PROPERTIES OUTPUT_NAME access-worker RUNTIME_OUTPUT_DIRECTORY "${generated}/lib/linuxshun")
add_dependencies(WinShun access_worker)
install(TARGETS access_worker RUNTIME DESTINATION lib/linuxshun)
install(DIRECTORY "${integration}/plasma/" DESTINATION share/plasma/plasmoids/org.linuxshun.search)
install(SCRIPT "${integration}/Install.cmake")

# 仅测试进程把模拟门户收到的键报告给隔离合成器的输入夹具。
integration_copy("${port}/app/clipboard/Fixture.cpp")
port_patch("    Peer peer;" [=[    if (argc==2 && QByteArrayView(argv[1]).startsWith("chooser-"))
        return chooser(QByteArrayView(argv[1])=="chooser-save");
    Peer peer;]=])
port_patch("    Portal portal;" "    Portal portal;\n    WindowChecks windows{this};")
port_patch("        auto* cb = qApp->clipboard();" [=[        if (op==u"switch" || op==u"measure") {
            windows.start(op);
            return u"ok"_s;
        }
        auto* cb = qApp->clipboard();]=])
port_patch("portal.key=[this](int code,bool down) {" [=[portal.key=[this](int code,bool down) {
            if (qEnvironmentVariableIsSet("LINUXSHUN_ROUTE_TEST") && down)
                windows.key(code,mods.testFlag(Qt::ControlModifier));]=])
port_patch("        if (op == u\"read\")" [=[        if (op == u"owns-clipboard") return cb->ownsClipboard() ? u"yes"_s : u"no"_s;
        if (op == u"read")]=])
file(CONFIGURE OUTPUT "${adapted}/Fixture.cpp" CONTENT "#include \"WindowChecks.h\"\n${body}" @ONLY)
set_property(TARGET clipboard_fixture PROPERTY SOURCES "${adapted}/Fixture.cpp")
target_include_directories(clipboard_fixture PRIVATE "${port}/app/clipboard" "${integration}/tests"
    "${repo}/build/deps/kde/usr/include/KWayland")
target_link_libraries(clipboard_fixture PRIVATE -l:libKWaylandClient.so.6)
foreach(test IN ITEMS settings consent restart reader ordinary cold guard dolphin images plasma kde save gtk gtks gtk4 gtk4s portal portals)
    add_test(NAME integration_${test} COMMAND bash "${integration}/tests/live.sh" "${generated}" "${test}")
    set_tests_properties(integration_${test} PROPERTIES TIMEOUT 30)
endforeach()
integration_copy("${app}/qml/FolderMenuWindow.qml")
port_patch("required property FolderMenu folderMenu" "required property var folderMenu")
file(CONFIGURE OUTPUT "${adapted}/LinuxFolderMenu.qml" CONTENT "${body}" @ONLY)
qt_add_resources(WinShun linux_folder PREFIX /qt/qml/WinShun BASE "${adapted}" FILES "${adapted}/LinuxFolderMenu.qml")
integration_copy("${port}/app/NestedInput.cpp")
port_patch([=[    if (mode == "focus") {]=] [=[#include "Input.inc"
    if (mode == "focus") {]=])
file(CONFIGURE OUTPUT "${adapted}/NestedInput.cpp" CONTENT "${body}" @ONLY)
get_target_property(sources nested_input SOURCES)
list(FILTER sources EXCLUDE REGEX "(^|/)NestedInput[.]cpp$")
set_property(TARGET nested_input PROPERTY SOURCES "${sources}")
target_sources(nested_input PRIVATE "${adapted}/NestedInput.cpp")
target_include_directories(nested_input PRIVATE "${port}/app" "${integration}/tests")

include("${integration}/WindowFind.cmake")
add_test(NAME integration_window_find COMMAND bash "${integration}/tests/live.sh" "${generated}" window_find)
set_tests_properties(integration_window_find PROPERTIES TIMEOUT 30)
