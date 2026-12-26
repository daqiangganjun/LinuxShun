desktop_capability(shell ShellControls "${desktop}/kde/PlasmaShell.cpp" "${desktop}/gnome/GnomeShell.cpp" "${desktop}/gnome/GSettings.h")
set(kde "${repo}/build/deps/kde/usr")
set(xml "${kde}/share/plasma-wayland-protocols/dpms.xml")
add_custom_command(OUTPUT kde-dpms.h kde-dpms.c
    COMMAND "${kde}/bin/wayland-scanner" client-header "${xml}" kde-dpms.h
    COMMAND "${kde}/bin/wayland-scanner" private-code "${xml}" kde-dpms.c DEPENDS "${xml}" VERBATIM)
target_sources(desktop_shell PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/kde-dpms.h" "${CMAKE_CURRENT_BINARY_DIR}/kde-dpms.c")
# PlaceInfo 只用到结构体本身，头文件目录照搬 wscore。
set(core_includes "$<TARGET_PROPERTY:wscore,INTERFACE_INCLUDE_DIRECTORIES>")
target_include_directories(desktop_shell PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${src}" "${core_includes}")
target_include_directories(desktop_shell SYSTEM PRIVATE "${kde}/include" "${kde}/include/glib-2.0"
    "${kde}/lib/x86_64-linux-gnu/glib-2.0/include")
target_link_libraries(desktop_shell PRIVATE -l:libgio-2.0.so.0 -l:libgobject-2.0.so.0 -l:libglib-2.0.so.0 -l:libwayland-client.so.0)
desktop_contract(shell contract_shell.cpp)
target_include_directories(contract_shell PRIVATE "${src}" "${core_includes}")
