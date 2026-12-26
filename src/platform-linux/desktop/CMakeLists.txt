# 桌面后端。每项能力一个静态库 desktop_<能力名>，构建片段在 deps/，使用者链接自己用到的那几个。
find_package(Qt6 REQUIRED COMPONENTS DBus Gui)
set(desktop "${CMAKE_CURRENT_SOURCE_DIR}")
add_library(desktop_base STATIC Backend.h Select.h Select.cpp)
target_include_directories(desktop_base PUBLIC "${port}")
target_link_libraries(desktop_base PUBLIC Qt6::Core Qt6::Gui Qt6::DBus)

# desktop_capability(<能力名> <接口头文件名> [后端源文件...])
function(desktop_capability id interface)
    add_library(desktop_${id} STATIC "${desktop}/${interface}.h" "${desktop}/candidates/${interface}.cpp" ${ARGN})
    target_link_libraries(desktop_${id} PUBLIC desktop_base)
endfunction()

# desktop_contract(<能力名> <测试源文件名>)：tests/desktop/ 下的契约测试，在嵌套合成器里跑。
function(desktop_contract id source)
    set(tests "${renamed}/tests/desktop")
    add_executable(contract_${id} "${tests}/${source}" "${tests}/Contract.h" "${tests}/Fakes.h")
    target_link_libraries(contract_${id} PRIVATE desktop_${id} Qt6::Test)
    add_test(NAME contract_${id} COMMAND bash "${tests}/contract-test.sh" "$<TARGET_FILE:contract_${id}>" "${port}")
    set_tests_properties(contract_${id} PROPERTIES TIMEOUT 30)
endfunction()

set(capabilities hotkeys modifiers windows pointer overlays grab cast clipboard input session secrets shell files)
foreach(capability IN LISTS capabilities)
    include(deps/${capability}.cmake)
endforeach()
include(deps/tray.cmake)
include(deps/decor.cmake)

add_library(desktop_report STATIC Report.h Report.cpp)
list(TRANSFORM capabilities PREPEND desktop_ OUTPUT_VARIABLE libraries)
target_link_libraries(desktop_report PUBLIC ${libraries})

set(tests "${renamed}/tests/desktop")
# 替身和选择机制编一遍全部接口。
add_executable(contract_select "${tests}/contract_select.cpp" "${tests}/Contract.h" "${tests}/Fakes.h")
target_link_libraries(contract_select PRIVATE desktop_report Qt6::Test)
add_test(NAME contract_select COMMAND contract_select)
set_tests_properties(contract_select PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WAYLAND_DISPLAY=linuxshun-none;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent;DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent")
