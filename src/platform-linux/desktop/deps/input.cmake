desktop_capability(input InputInjector "${port}/RemoteInput.cpp" "${port}/RemoteInput.h")
add_library(desktop_dep_input INTERFACE)
target_link_libraries(desktop_dep_input INTERFACE -l:libei.so.1 -l:libxkbcommon.so.0)
target_link_libraries(desktop_input PRIVATE desktop_session desktop_dep_input desktop_portal)
target_include_directories(desktop_input SYSTEM PRIVATE "${repo}/build/deps/tools/usr/include" "${repo}/build/deps/kde/usr/include"
    "${repo}/build/deps/kde/usr/include/libei-1.0")
desktop_contract(input contract_input.cpp)
