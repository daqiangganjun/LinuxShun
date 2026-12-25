set(integration "${port}/integration")
set(adapted "${generated}/integration")
set_source_files_properties("${integration}/Integration.cpp" TARGET_DIRECTORY WinShun PROPERTIES INCLUDE_DIRECTORIES "${adapted}")
target_sources(WinShun PRIVATE "${integration}/Integration.cpp" "${integration}/Accessibility.cpp"
    "${integration}/Accessibility.h" "${integration}/Probe.cpp" "${integration}/ServiceMenus.cpp"
    "${integration}/FocusShortcut.h" "${integration}/FocusShortcut.cpp"
    "${integration}/DialogHost.cpp" "${integration}/Dialogs.cpp" "${integration}/DialogBarVisibility.cpp"
    "${app}/DialogBar.cpp" "${app}/DialogBar.h" "${app}/DialogBarVisibility.h" "${app}/platform/ComWorker.cpp")
target_include_directories(WinShun PRIVATE "${port}" "${port}/core")
function(integration_copy file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(READ "${file}" text)
    set(body "${text}" PARENT_SCOPE)
    set(path "${file}" PARENT_SCOPE)
endfunction()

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
set_property(TARGET clipboard_fixture PROPERTY SOURCES "${adapted}/Fixture.cpp" "${port}/RemoteInputFixture.h")
target_include_directories(clipboard_fixture PRIVATE "${port}/app/clipboard" "${integration}/tests"
    "${repo}/build/deps/kde/usr/include/KWayland")
target_link_libraries(clipboard_fixture PRIVATE -l:libKWaylandClient.so.6)
foreach(test IN ITEMS geometry_direct geometry_state geometry_full geometry_mixed geometry_small geometry_reserved geometry_resize search_menu plugin_menus md5_menu sha1_menu send_menu json_menu archive_menu model_menu ocr_menu images_pin images_hang images_ocr images_preview settings consent restart reader ordinary cold guard release dolphin images plasma kde save gtk gtks gtk4 gtk4s portal portals
        bar_folder bar_open bar_save bar_gtkfolder bar_gtk4folder bar_off bar_mixed bar_auto)
    add_test(NAME integration_${test} COMMAND bash "${integration}/tests/live.sh" "${generated}" "${test}")
    set_tests_properties(integration_${test} PROPERTIES TIMEOUT 30)
endforeach()
integration_copy("${app}/qml/FolderMenuWindow.qml")
port_patch("required property FolderMenu folderMenu" "required property var folderMenu")
file(CONFIGURE OUTPUT "${adapted}/LinuxFolderMenu.qml" CONTENT "${body}" @ONLY)
qt_add_resources(WinShun linux_folder PREFIX /qt/qml/WinShun BASE "${adapted}" FILES "${adapted}/LinuxFolderMenu.qml")
include("${integration}/WindowFind.cmake")
add_test(NAME integration_window_find COMMAND bash "${integration}/tests/live.sh" "${generated}" window_find)
set_tests_properties(integration_window_find PROPERTIES TIMEOUT 30)
