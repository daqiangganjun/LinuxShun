desktop_capability(windows WindowList)
# 原有的直接调用还在用的库。接到接口上之后从这里删。
add_library(desktop_dep_windows INTERFACE)
target_link_libraries(desktop_dep_windows INTERFACE -l:libKWaylandClient.so.6)
