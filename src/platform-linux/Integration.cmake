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
set_property(TARGET capture_ui PROPERTY SOURCES "${files}")
target_link_libraries(nested_input PRIVATE wscapture)
target_sources(capture_ui PRIVATE "${port}/capture/WaylandOverlay.h" "${generated}/WaylandOverlay.cpp")

foreach(lang IN ITEMS en ru)
    set(ts "${src}/capture-plugin/i18n/capture_${lang}.ts")
    set(qm "${generated}/capture_${lang}.qm")
    add_custom_command(OUTPUT "${qm}" COMMAND "${repo}/build/deps/tools/usr/lib/qt6/bin/lrelease"
        "${ts}" -qm "${qm}" DEPENDS "${ts}" VERBATIM)
    list(APPEND capture_translations "${qm}")
endforeach()
qt_add_resources(WinShunCapture translations PREFIX /i18n BASE "${generated}" FILES ${capture_translations})
set_target_properties(WinShunExtract PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/linuxshun")
install(TARGETS WinShun WinShunExtract RUNTIME DESTINATION bin)
set(pdfium "${repo}/build/deps/pdfium-8086")
install(FILES "${pdfium}/lib/libpdfium.so" DESTINATION lib/linuxshun)
install(FILES "${repo}/resources/logo.svg" DESTINATION share/icons/hicolor/scalable/apps RENAME org.linuxshun.WinShun.svg)
install(CODE "
    set(executable \"\${CMAKE_INSTALL_PREFIX}/bin/WinShun\")
    configure_file(\"${port}/org.linuxshun.WinShun.desktop.in\"
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/share/applications/org.linuxshun.WinShun.desktop\" @ONLY)")
install(FILES ${capture_translations} ${generated}/app/linux/winshun_en.qm ${generated}/app/linux/winshun_ru.qm DESTINATION share/linuxshun/i18n)
set(notices share/licenses/linuxshun)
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

add_test(NAME installed_session COMMAND bash "${port}/app/installed-test.sh" "${generated}" "${port}")
set_tests_properties(installed_session PROPERTIES TIMEOUT 70)
