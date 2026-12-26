desktop_capability(cast ScreenCast "${desktop}/kde/KdeCast.cpp" "${desktop}/kde/KdeCast.h" "${desktop}/portal/ScreenCast.cpp")
target_link_libraries(desktop_cast PRIVATE desktop_portal)
set(xml "${repo}/build/deps/kde/usr/share/plasma-wayland-protocols/zkde-screencast-unstable-v1.xml")
add_custom_command(OUTPUT cast.h cast.c
    COMMAND "${repo}/build/deps/kde/usr/bin/wayland-scanner" client-header "${xml}" cast.h
    COMMAND "${repo}/build/deps/kde/usr/bin/wayland-scanner" private-code "${xml}" cast.c DEPENDS "${xml}" VERBATIM)
target_sources(desktop_cast PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/cast.h" "${CMAKE_CURRENT_BINARY_DIR}/cast.c")
target_include_directories(desktop_cast PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(desktop_cast SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include")
target_link_libraries(desktop_cast PRIVATE -l:libwayland-client.so.0)
# 取流方（capture/PipeStream.cpp）链接。
add_library(desktop_dep_cast INTERFACE)
target_link_libraries(desktop_dep_cast INTERFACE -l:libpipewire-0.3.so.0)
desktop_contract(cast contract_cast.cpp)
desktop_contract_bare(cast)
# 取流方在 capture 里，一并核对它对描述符和裁剪的处理。
target_link_libraries(contract_cast PRIVATE wscapture)
set_property(TEST contract_cast APPEND PROPERTY ENVIRONMENT CONTRACT_MEDIA=1)
