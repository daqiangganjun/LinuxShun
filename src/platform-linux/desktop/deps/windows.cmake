desktop_capability(windows WindowList "${desktop}/kde/PlasmaWindows.cpp" "${desktop}/kde/PlasmaWindows.h")
set(protocols "${repo}/build/deps/kde/usr/share/plasma-wayland-protocols")
foreach(pair IN ITEMS "plasma-window:plasma-window-management" "plasma-desktop:org-kde-plasma-virtual-desktop")
    string(REPLACE ":" ";" pair "${pair}")
    list(GET pair 0 name)
    list(GET pair 1 xml)
    add_custom_command(OUTPUT ${name}.h ${name}.c
        COMMAND "${repo}/build/deps/kde/usr/bin/wayland-scanner" client-header "${protocols}/${xml}.xml" ${name}.h
        COMMAND "${repo}/build/deps/kde/usr/bin/wayland-scanner" private-code "${protocols}/${xml}.xml" ${name}.c
        DEPENDS "${protocols}/${xml}.xml" VERBATIM)
    target_sources(desktop_windows PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${name}.h" "${CMAKE_CURRENT_BINARY_DIR}/${name}.c")
endforeach()
target_include_directories(desktop_windows PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(desktop_windows SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include")
target_link_libraries(desktop_windows PRIVATE -l:libwayland-client.so.0)
# 只给测试用（独立的观察端），产品代码不链接。
add_library(desktop_dep_windows INTERFACE)
target_link_libraries(desktop_dep_windows INTERFACE -l:libKWaylandClient.so.6)
desktop_contract(windows contract_windows.cpp)
desktop_contract_bare(windows)
target_include_directories(contract_windows SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include" "${repo}/build/deps/kde/usr/include/KWayland")
target_link_libraries(contract_windows PRIVATE desktop_dep_windows -l:libwayland-client.so.0)
