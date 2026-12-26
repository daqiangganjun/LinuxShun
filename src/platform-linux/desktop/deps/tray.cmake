# 托盘没有单独的接口（换成 QSystemTrayIcon 时删掉）。
add_library(desktop_dep_tray INTERFACE)
target_link_libraries(desktop_dep_tray INTERFACE -l:libKF6StatusNotifierItem.so.6)
