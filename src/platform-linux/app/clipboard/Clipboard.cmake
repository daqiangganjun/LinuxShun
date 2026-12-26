include(clipboard/CaptureRules.cmake)
client_protocol(linuxshun inhibit "${kde}/share/wayland-protocols/unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml")
# 上游和各插件沿用的目标名，实现在 desktop_input。
add_library(remote_input INTERFACE)
target_link_libraries(remote_input INTERFACE desktop_input Qt6::DBus Qt6::Core)
target_include_directories(linuxshun SYSTEM PRIVATE "${kde}/include/KWayland" "${kde}/include/libei-1.0")
target_sources(linuxshun PRIVATE clipboard/ClipboardWatcher.cpp clipboard/HeldKeys.cpp
    ${app}/ClipImage.cpp ${app}/ClipFiles.cpp ${app}/ClipThumbnailProvider.cpp ${app}/platform/ComWorker.cpp)
# 只从静态归档取 RTF 解析和文本写入，避免把独立提取进程的 PDFium 引入主程序。
target_link_libraries(linuxshun PRIVATE desktop_dep_windows remote_input wscapture "$<TARGET_FILE:wsextract>")
target_sources(linux_actions PRIVATE clipboard/DragOut.cpp)
target_sources(linuxshun PRIVATE clipboard/Paster.cpp clipboard/WinV.cpp clipboard/Restore.cpp)

add_executable(LinuxShunClipboard clipboard/Owner.cpp)
target_link_libraries(LinuxShunClipboard PRIVATE Qt6::Core desktop_clipboard)
set_target_properties(LinuxShunClipboard PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
install(TARGETS LinuxShunClipboard RUNTIME DESTINATION bin)
target_sources(linuxshun PRIVATE clipboard/Holding.cpp clipboard/Exports.cpp)
add_dependencies(linuxshun LinuxShunClipboard)
install(PROGRAMS clipboard/before-uninstall.sh DESTINATION bin RENAME linuxshun-before-uninstall)
