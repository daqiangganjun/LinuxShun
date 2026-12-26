include(clipboard/CaptureRules.cmake)
client_protocol(linuxshun inhibit "${kde}/share/wayland-protocols/unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml")
add_library(remote_input STATIC "${port}/RemoteInput.cpp" "${port}/RemoteInput.h")
target_include_directories(remote_input SYSTEM PRIVATE "${repo}/build/deps/tools/usr/include" "${kde}/include/libei-1.0" "${kde}/include")
target_link_libraries(remote_input PUBLIC Qt6::DBus Qt6::Core PRIVATE desktop_session desktop_dep_input)
client_protocol(linuxshun ext-data "${kde}/share/wayland-protocols/staging/ext-data-control/ext-data-control-v1.xml")
client_protocol(linuxshun wlr-data "${repo}/build/deps/tools/usr/share/qt6/wayland/protocols/wlr-data-control/wlr-data-control-unstable-v1.xml")
target_include_directories(linuxshun SYSTEM PRIVATE "${kde}/include/KWayland" "${kde}/include/libei-1.0")
target_sources(linuxshun PRIVATE clipboard/ClipboardWatcher.cpp clipboard/HeldKeys.cpp
    ${app}/ClipImage.cpp ${app}/ClipFiles.cpp ${app}/ClipThumbnailProvider.cpp ${app}/platform/ComWorker.cpp)
# 只从静态归档取 RTF 解析和文本写入，避免把独立提取进程的 PDFium 引入主程序。
target_link_libraries(linuxshun PRIVATE desktop_dep_windows remote_input wscapture "$<TARGET_FILE:wsextract>")
target_sources(linux_actions PRIVATE clipboard/DragOut.cpp)
target_sources(linuxshun PRIVATE clipboard/Paster.cpp clipboard/WinV.cpp clipboard/Restore.cpp)

add_executable(LinuxShunClipboard clipboard/Owner.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/ext-data.c" "${CMAKE_CURRENT_BINARY_DIR}/ext-data.h"
    "${CMAKE_CURRENT_BINARY_DIR}/wlr-data.c" "${CMAKE_CURRENT_BINARY_DIR}/wlr-data.h")
target_include_directories(LinuxShunClipboard PRIVATE "${kde}/include")
target_link_libraries(LinuxShunClipboard PRIVATE Qt6::Core -l:libwayland-client.so.0)
set_target_properties(LinuxShunClipboard PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
install(TARGETS LinuxShunClipboard RUNTIME DESTINATION bin)
target_sources(linuxshun PRIVATE clipboard/Holding.cpp clipboard/Exports.cpp)
add_dependencies(linuxshun LinuxShunClipboard)
install(PROGRAMS clipboard/before-uninstall.sh DESTINATION bin RENAME linuxshun-before-uninstall)
