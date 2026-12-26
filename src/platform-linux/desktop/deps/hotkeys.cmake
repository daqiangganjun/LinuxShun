desktop_capability(hotkeys Hotkeys)
# 原有的直接调用还在用的库。接到接口上之后从这里删。
add_library(desktop_dep_hotkeys INTERFACE)
target_link_libraries(desktop_dep_hotkeys INTERFACE -l:libKF6GlobalAccel.so.6)
