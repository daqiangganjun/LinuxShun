# 窗口阴影（decor/KWinShadows.cpp），别的合成器上自然没有。
add_library(desktop_dep_decor INTERFACE)
target_link_libraries(desktop_dep_decor INTERFACE -l:libKF6WindowSystem.so.6)
