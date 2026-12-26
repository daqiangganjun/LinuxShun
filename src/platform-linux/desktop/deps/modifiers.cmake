desktop_capability(modifiers ModifierKeys "${desktop}/kde/KeyState.cpp" "${desktop}/kde/KeyState.h")
# 使用方按 "app/keystate.h" 引用协议头，全工程只生成这一份。
set(xml "${repo}/build/deps/kde/usr/share/plasma-wayland-protocols/keystate.xml")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/app")
add_custom_command(OUTPUT app/keystate.h app/keystate.c
    COMMAND "${repo}/build/deps/kde/usr/bin/wayland-scanner" client-header "${xml}" app/keystate.h
    COMMAND "${repo}/build/deps/kde/usr/bin/wayland-scanner" private-code "${xml}" app/keystate.c DEPENDS "${xml}" VERBATIM)
target_sources(desktop_modifiers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app/keystate.h" "${CMAKE_CURRENT_BINARY_DIR}/app/keystate.c")
target_include_directories(desktop_modifiers PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(desktop_modifiers SYSTEM PUBLIC "${repo}/build/deps/kde/usr/include")
target_link_libraries(desktop_modifiers PRIVATE -l:libwayland-client.so.0)
desktop_contract(modifiers contract_modifiers.cpp)
desktop_contract_bare(modifiers)
desktop_contract_input(modifiers)
