desktop_capability(overlays Overlays "${desktop}/common/LayerOverlays.cpp" "${desktop}/common/XdgOverlays.cpp"
    "${desktop}/common/FocusHandoff.cpp" "${desktop}/common/FocusHandoff.h"
    "${desktop}/common/LayerDrag.cpp" "${desktop}/common/LayerDrag.h")
find_package(Qt6 REQUIRED COMPONENTS Quick)
set(wayland "${repo}/build/deps/kde/usr")
set(xml "${wayland}/share/wayland-protocols/unstable/relative-pointer/relative-pointer-unstable-v1.xml")
add_custom_command(OUTPUT relative-pointer.h relative-pointer.c
    COMMAND "${wayland}/bin/wayland-scanner" client-header "${xml}" relative-pointer.h
    COMMAND "${wayland}/bin/wayland-scanner" private-code "${xml}" relative-pointer.c DEPENDS "${xml}" VERBATIM)
target_sources(desktop_overlays PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/relative-pointer.h" "${CMAKE_CURRENT_BINARY_DIR}/relative-pointer.c")
target_include_directories(desktop_overlays PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(desktop_overlays SYSTEM PRIVATE "${wayland}/include" "${wayland}/include/x86_64-linux-gnu")
# 使用者沿用 desktop_dep_overlays 这个名字。
add_library(desktop_dep_overlays INTERFACE)
target_link_libraries(desktop_dep_overlays INTERFACE desktop_overlays)
target_link_libraries(desktop_overlays PUBLIC Qt6::Quick PRIVATE Qt6::GuiPrivate
    -l:libLayerShellQtInterface.so.6 -l:libwayland-client.so.0)
desktop_contract(overlays contract_overlays.cpp)
