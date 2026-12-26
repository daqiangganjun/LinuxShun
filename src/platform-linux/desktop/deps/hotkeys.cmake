desktop_capability(hotkeys Hotkeys "${desktop}/kde/KGlobalAccelBus.cpp" "${desktop}/kde/KGlobalAccelBus.h"
    "${desktop}/portal/Hotkeys.cpp")
target_link_libraries(desktop_hotkeys PRIVATE desktop_portal)
# 只给测试程序用：它们以“别的程序”的身份经 KDE 的库操作快捷键。发行的程序不引用其中的符号。
add_library(desktop_dep_hotkeys INTERFACE)
target_link_libraries(desktop_dep_hotkeys INTERFACE -l:libKF6GlobalAccel.so.6)
desktop_contract(hotkeys contract_hotkeys.cpp)
