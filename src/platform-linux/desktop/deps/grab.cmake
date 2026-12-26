desktop_capability(grab ScreenGrab "${desktop}/kde/ScreenShot2.cpp" "${desktop}/kde/ScreenShot2.h"
    "${desktop}/portal/ScreenGrab.cpp")
# 多屏切分要各屏的真实倍率。
target_sources(desktop_grab PRIVATE "${port}/decor/ScreenScale.cpp")
target_include_directories(desktop_grab SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include")
target_link_libraries(desktop_grab PRIVATE desktop_portal -l:libwayland-client.so.0)
find_package(Qt6 REQUIRED COMPONENTS Widgets)
target_link_libraries(desktop_grab PRIVATE Qt6::Widgets)
desktop_contract(grab contract_grab.cpp)
desktop_contract_bare(grab)
