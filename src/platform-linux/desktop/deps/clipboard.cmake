desktop_capability(clipboard ClipboardControl "${desktop}/common/DataControl.cpp" "${desktop}/common/DataControl.h"
    "${desktop}/common/FocusTransfer.cpp")
set(wayland "${repo}/build/deps/kde/usr")
set(sources)
foreach(protocol
        "xdg-shell ${wayland}/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml"
        "ext-data ${wayland}/share/wayland-protocols/staging/ext-data-control/ext-data-control-v1.xml"
        "wlr-data ${repo}/build/deps/tools/usr/share/qt6/wayland/protocols/wlr-data-control/wlr-data-control-unstable-v1.xml")
    separate_arguments(protocol)
    list(GET protocol 0 name)
    list(GET protocol 1 xml)
    add_custom_command(OUTPUT ${name}.h ${name}.c
        COMMAND "${wayland}/bin/wayland-scanner" client-header "${xml}" ${name}.h
        COMMAND "${wayland}/bin/wayland-scanner" private-code "${xml}" ${name}.c DEPENDS "${xml}" VERBATIM)
    list(APPEND sources "${CMAKE_CURRENT_BINARY_DIR}/${name}.h" "${CMAKE_CURRENT_BINARY_DIR}/${name}.c")
endforeach()
target_sources(desktop_clipboard PRIVATE ${sources})
target_include_directories(desktop_clipboard PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(desktop_clipboard SYSTEM PUBLIC "${wayland}/include")
target_link_libraries(desktop_clipboard PUBLIC -l:libwayland-client.so.0)
desktop_contract(clipboard contract_clipboard.cpp)
