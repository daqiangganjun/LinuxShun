desktop_capability(session Session "${desktop}/common/Session.cpp" "${desktop}/common/Session.h")
set(wayland "${repo}/build/deps/kde/usr")
set(xml "${wayland}/share/wayland-protocols/staging/ext-idle-notify/ext-idle-notify-v1.xml")
add_custom_command(OUTPUT ext-idle.h ext-idle.c
    COMMAND "${wayland}/bin/wayland-scanner" client-header "${xml}" ext-idle.h
    COMMAND "${wayland}/bin/wayland-scanner" private-code "${xml}" ext-idle.c DEPENDS "${xml}" VERBATIM)
target_sources(desktop_session PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ext-idle.h" "${CMAKE_CURRENT_BINARY_DIR}/ext-idle.c")
target_include_directories(desktop_session PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(desktop_session SYSTEM PRIVATE "${wayland}/include")
target_link_libraries(desktop_session PRIVATE -l:libwayland-client.so.0)
desktop_contract(session contract_session.cpp)
