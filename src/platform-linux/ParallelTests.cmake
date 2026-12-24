# QtTest 启动时逐个列出实际槽，自动覆盖以后增加的测试。
function(split_qt_test target label count)
    set_property(TARGET ${target} PROPERTY TEST_LAUNCHER "bash;${port}/split-qt-test.sh;0;${count}")
    math(EXPR last "${count}-1")
    foreach(i RANGE 1 ${last})
        add_test(NAME "${label}_part${i}" COMMAND bash "${port}/split-qt-test.sh" "${i}" "${count}" "$<TARGET_FILE:${target}>")
    endforeach()
endfunction()
target_sources(tst_index_details PRIVATE "${port}/app/ReportClock.cpp")
target_link_options(tst_index_details PRIVATE -Wl,--wrap=time)
set_tests_properties(desktop_instant desktop_indexing desktop_latency DIRECTORY "${port}/app"
    PROPERTIES RESOURCE_LOCK input_latency)
# 并发入库时同一轮的其他文件可能晚于首个命中发布。仍在原 waitFor 的 10 秒内检查整轮。
set(path "${generated}/core/tst_core_content.cpp")
file(READ "${path}" body)
port_patch([=[return matchesOf(*content, u"纪要"_s) == std::vector<EntryId> {note};]=]
           [=[return matchesOf(*content, u"纪要"_s) == std::vector<EntryId> {note} && !indexer.reading();]=])
file(CONFIGURE OUTPUT "${path}" CONTENT "${body}" @ONLY)
split_qt_test(tst_core_content tst_core_content 4)
split_qt_test(tst_core_index tst_core_index 2)
split_qt_test(tst_index_service tst_index_service 3)
split_qt_test(index_test native_index 3)
# 每组使用独立虚拟输出和总线，原来的 flow 仍单独跑完整交互。
set(path "${port}/capture/CaptureFlow.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
file(READ "${path}" body)
port_patch([=[    return QTest::qExec(&flow, 1, argv);]=] [=[    const auto selection=qgetenv("LINUXSHUN_CAPTURE_TESTS");
    if (selection.isEmpty()) return QTest::qExec(&flow,1,argv);
    QStringList tests {app.applicationFilePath()};
    const auto* meta = flow.metaObject();
    for (int i=meta->methodOffset(); i<meta->methodCount(); ++i) {
        const auto method=meta->method(i);
        const auto name=method.name();
        if (method.methodType()!=QMetaMethod::Slot || method.access()!=QMetaMethod::Private
            || method.parameterCount() || name.endsWith("_data") || name=="initTestCase" || name=="cleanupTestCase"
            || name=="init" || name=="cleanup") continue;
        const bool interactive = name=="flow" || name=="layout" || name=="topology";
        if ((selection=="interactive") == interactive) tests << QString::fromUtf8(name);
    }
    return tests.size()>1 ? QTest::qExec(&flow,tests) : 1;]=])
file(CONFIGURE OUTPUT "${generated}/CaptureFlow.cpp" CONTENT "${body}" @ONLY)
get_target_property(files capture_flow SOURCES)
list(FILTER files EXCLUDE REGEX "(^|/)CaptureFlow[.]cpp$")
list(APPEND files "${generated}/CaptureFlow.cpp")
set_property(TARGET capture_flow PROPERTY SOURCES "${files}")
set_tests_properties(capture_wayland DIRECTORY "${port}/capture" PROPERTIES ENVIRONMENT "LINUXSHUN_CAPTURE_TESTS=interactive")
add_test(NAME capture_services COMMAND bash "${port}/capture/test.sh" "${generated}")
set_tests_properties(capture_services PROPERTIES ENVIRONMENT "LINUXSHUN_CAPTURE_TESTS=services" COST 43 TIMEOUT 60)
set_tests_properties(capture_wayland DIRECTORY "${port}/capture" PROPERTIES COST 65)
set_tests_properties(desktop_session DIRECTORY "${port}/app" PROPERTIES COST 50)
set_tests_properties(installed_session PROPERTIES COST 55)
add_test(NAME linux_glyphs COMMAND python3 "${port}/app/check-glyphs.py")
foreach(scenario IN ITEMS session restart)
    add_test(NAME linux_${scenario} COMMAND bash "${port}/app/session-review.sh" "$<TARGET_FILE:WinShun>" "${port}" ${scenario})
endforeach()
