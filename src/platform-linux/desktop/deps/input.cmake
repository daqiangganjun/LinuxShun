desktop_capability(input InputInjector)
add_library(desktop_dep_input INTERFACE)
target_link_libraries(desktop_dep_input INTERFACE -l:libei.so.1 -l:libxkbcommon.so.0)
