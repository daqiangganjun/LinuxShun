# 托盘没有接口，仍用 KStatusNotifierItem：QSystemTrayIcon 的项目 Id 固定为应用名，
# 多个配置实例分不开，Plasma 里记住的显示设置也会丢。
add_library(desktop_dep_tray INTERFACE)
target_link_libraries(desktop_dep_tray INTERFACE -l:libKF6StatusNotifierItem.so.6)
add_library(desktop_notify STATIC "${desktop}/common/Notify.cpp" "${desktop}/common/Notify.h")
target_link_libraries(desktop_notify PUBLIC desktop_base)
