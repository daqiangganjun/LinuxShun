desktop_capability(cast ScreenCast)
add_library(desktop_dep_cast INTERFACE)
target_link_libraries(desktop_dep_cast INTERFACE -l:libpipewire-0.3.so.0)
