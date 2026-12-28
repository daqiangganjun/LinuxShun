# 沿用截图层的单屏和指针后备逻辑，先向 KWin 查询活动输出。
set(overlay "${port}/capture/WaylandOverlay.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${overlay}")
file(READ "${overlay}" body)
set(anchor "        waitingPointer = true;")
string(REPLACE "${anchor}" [=[        const auto call = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/KWin"_s, u"org.kde.KWin"_s, u"activeOutputName"_s);
        const auto reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 80);
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
            const auto name = reply.arguments().first().toString();
            for (const auto& output : outputs)
                if (!name.isEmpty() && output.name == name) return output.pixels;
        }
        waitingPointer = true;]=] patched "${body}")
if(body STREQUAL patched)
    message(FATAL_ERROR "Review active output selection in ${overlay}")
endif()
file(CONFIGURE OUTPUT "${generated}/WaylandOverlay.cpp" CONTENT "${patched}" @ONLY)
get_target_property(files capture_ui SOURCES)
list(FILTER files EXCLUDE REGEX "(^|/)WaylandOverlay[.]cpp$")
# 截图进程重新走原有 register_hotkeys 应答，更新设置中的冲突提示。
set(client "${src}/capture-plugin/CaptureApp.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${client}")
file(READ "${client}" body)
port_patch([=[    else if (method == u"appearance")
        applyAppearance(params);]=] [=[    else if (method == u"hotkeysInvalidated" && m_hostHotkeys)
        applyHotkeys();
    else if (method == u"appearance")
        applyAppearance(params);]=])
port_patch([=[        if (action != u"hang" && action != u"pin"]=] [=[        if (action == u"ocr") {
            capture::dispatch(this, [file] { return readPicture(file); }, [this, id](const QImage& image) {
                if (image.isNull()) return m_protocol.respondError(id, -32602, u"Cannot read picture"_s);
                ocrPressed(image, 1.0, {});
                m_protocol.respond(id, QJsonObject{});
            });
            return;
        }
        if (action != u"hang" && action != u"pin"]=])
port_patch([=[#else
    const auto output = capture::nearest(capture::currentOutputs(), where.center());
    if (QScreen* screen = output.screen) {]=]
    [=[#else
    if (where.isEmpty() && window == m_ocrWindow) {
        placeFileOcr(window);
        return;
    }
    const auto output = capture::nearest(capture::currentOutputs(), where.center());
    if (QScreen* screen = output.screen) {]=])
port_patch("        m_capture->prewarm(3s);" "        m_capture->prewarm(standalone ? 3s : 250ms);")
file(CONFIGURE OUTPUT "${generated}/CaptureApp.cpp" CONTENT "#include \"Jobs.h\"\n${body}" @ONLY)
list(FILTER files EXCLUDE REGEX "(^|/)CaptureApp[.]cpp$")
list(APPEND files "${generated}/CaptureApp.cpp" "${src}/capture-plugin/CaptureApp.h")
set_property(TARGET capture_ui PROPERTY SOURCES "${files}")
target_link_libraries(nested_input PRIVATE wscapture)
target_sources(capture_ui PRIVATE "${port}/capture/WaylandOverlay.h" "${generated}/WaylandOverlay.cpp")

include(capture/Messages.cmake)
foreach(lang IN ITEMS en ru)
    set(upstream "${src}/capture-plugin/i18n/capture_${lang}.ts")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${upstream}")
    file(READ "${upstream}" body)
    string(REPLACE "</TS>" "<context><name>QObject</name>\n${capture_messages_${lang}}</context>\n</TS>" body "${body}")
    set(ts "${generated}/capture_${lang}.ts")
    file(CONFIGURE OUTPUT "${ts}" CONTENT "${body}" @ONLY)
    set(qm "${generated}/capture_${lang}.qm")
    add_custom_command(OUTPUT "${qm}" COMMAND "${repo}/build/deps/tools/usr/lib/qt6/bin/lrelease"
        "${ts}" -qm "${qm}" DEPENDS "${ts}" VERBATIM)
    list(APPEND capture_translations "${qm}")
endforeach()
qt_add_resources(LinuxShunCapture translations PREFIX /i18n BASE "${generated}" FILES ${capture_translations})
set_target_properties(LinuxShunExtract PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/linuxshun")
set(executable "${generated}/bin/linuxshun")
configure_file("${port}/org.linuxshun.LinuxShun.desktop.in" "${generated}/share/applications/org.linuxshun.LinuxShun.desktop" @ONLY)
install(TARGETS linuxshun LinuxShunExtract RUNTIME DESTINATION bin)
set(pdfium "${repo}/build/deps/pdfium-8086")
install(FILES "${pdfium}/lib/libpdfium.so" DESTINATION lib/linuxshun)
foreach(size IN LISTS BRAND_SIZES)
    install(FILES "${BRAND_DIR}/icons/${size}.png" DESTINATION share/icons/hicolor/${size}x${size}/apps RENAME org.linuxshun.LinuxShun.png)
endforeach()
# KDE 的深色图标主题先找自己的目录，再回到 hicolor。它的 apps/48 管 48 到 256 像素。
foreach(slot IN ITEMS 16:16 22:22 32:32 48:256)
    string(REPLACE ":" ";" slot "${slot}")
    list(GET slot 0 folder)
    list(GET slot 1 size)
    install(FILES "${BRAND_DIR}/icons-dark/${size}.png" DESTINATION share/icons/breeze-dark/apps/${folder} RENAME org.linuxshun.LinuxShun.png)
endforeach()
install(CODE "
    set(executable \"\${CMAKE_INSTALL_PREFIX}/bin/linuxshun\")
    configure_file(\"${port}/org.linuxshun.LinuxShun.desktop.in\"
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/share/applications/org.linuxshun.LinuxShun.desktop\" @ONLY)")
install(FILES ${capture_translations} ${generated}/app/linux/linuxshun_en.qm ${generated}/app/linux/linuxshun_ru.qm DESTINATION share/linuxshun/i18n)
set(notices share/licenses/linuxshun)
set(executable "${generated}/bin/linuxshun")
configure_file("${port}/org.linuxshun.Screenshot.desktop.in" "${generated}/share/applications/org.linuxshun.Screenshot.desktop" @ONLY)
install(CODE "
    set(dir \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/share/applications\")
    set(auth \"\${dir}/org.linuxshun.capture.desktop\")
    file(READ \"\${auth}\" entry)
    if(NOT entry MATCHES \"LinuxShunCapture.*--capture\")
        message(FATAL_ERROR \"Review the bundled capture desktop entry\")
    endif()
    file(APPEND \"\${auth}\" \"NoDisplay=true\\n\")
    set(executable \"\${CMAKE_INSTALL_PREFIX}/bin/linuxshun\")
    configure_file(\"${port}/org.linuxshun.Screenshot.desktop.in\" \"\${dir}/org.linuxshun.Screenshot.desktop\" @ONLY)
    set(search \"\$ENV{XDG_DATA_DIRS}\")
    if(NOT search)
        set(search \"/usr/local/share:/usr/share\")
    endif()
    string(REPLACE \":\" \";\" dirs \"\${search}\")
    if(NOT \"\${CMAKE_INSTALL_PREFIX}/share\" IN_LIST dirs AND NOT \"\${CMAKE_INSTALL_PREFIX}/share\" STREQUAL \"\$ENV{XDG_DATA_HOME}\")
        message(STATUS \"KWin needs \${CMAKE_INSTALL_PREFIX}/share on the session XDG_DATA_DIRS search path before login.\")
    endif()")
install(FILES "${repo}/LICENSE" DESTINATION ${notices})
install(FILES "${pdfium}/LICENSE" DESTINATION ${notices}/pdfium)
install(DIRECTORY "${pdfium}/licenses" DESTINATION ${notices}/pdfium)
install(FILES "${repo}/resources/fonts/LICENSE.txt" DESTINATION ${notices}/fonts)
foreach(lib IN ITEMS zstd miniz phosphor opencc zxing-cpp)
    install(FILES "${repo}/third_party/${lib}/LICENSE" DESTINATION ${notices}/${lib})
endforeach()
# 上游随机用例可在批量写入中间压缩，先满足 FileIndex::compact 对名称表的前置条件。
set(index_case "${generated}/core/tst_core_index.cpp")
file(READ "${index_case}" fixture)
set(call "                    index->compact(pick(2) == 0);")
string(REPLACE "${call}" "                    index->setInterning(false);\n${call}" adapted "${fixture}")
if(fixture STREQUAL adapted)
    message(FATAL_ERROR "Review everyLiveEntryReachable compact precondition")
endif()
file(CONFIGURE OUTPUT "${index_case}" CONTENT "${adapted}" @ONLY)

install(CODE "
    file(GLOB bins \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/linuxshun*\" \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/LinuxShun*\" \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/lib/linuxshun/*.so*\")
    foreach(bin IN LISTS bins)
        execute_process(COMMAND grep -aFq -- \"${repo}/\" \"\${bin}\" RESULT_VARIABLE found)
        if(NOT found EQUAL 1)
            message(FATAL_ERROR \"Check installed binary for source paths: \${bin}\")
        endif()
    endforeach()")
add_test(NAME installed_session COMMAND bash "${port}/app/installed-test.sh" "${generated}" "${port}")
set_tests_properties(installed_session PROPERTIES TIMEOUT 70)
foreach(part clip readers scroll)
    add_test(NAME installed_${part} COMMAND bash "${port}/app/installed-test.sh" "${generated}" "${port}" installed-${part})
    set_tests_properties(installed_${part} PROPERTIES TIMEOUT 30)
endforeach()
set_tests_properties(installed_clip PROPERTIES RESOURCE_LOCK input_latency)
