set(share "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/share")
set(executable "${CMAKE_INSTALL_PREFIX}/bin/linuxshun")
function(menu command text english mime field)
    set(action "linuxshun-${command}")
    set(limit "")
    if(field STREQUAL "%f")
        set(limit "X-KDE-MaxNumberOfUrls=1\n")
    endif()
    file(WRITE "${share}/kio/servicemenus/${action}.desktop" "[Desktop Entry]
Type=Service
MimeType=${mime};
Actions=${action};
X-KDE-Protocols=file
X-KDE-Priority=TopLevel
${limit}
[Desktop Action ${action}]
Name=${text}
Name[en]=${english}
Icon=org.linuxshun.LinuxShun
Exec=\"${executable}\" --${command} ${field}
")
    file(CHMOD "${share}/kio/servicemenus/${action}.desktop" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endfunction()
menu(search-in "用 LinuxShun 搜索此处" "Search here with LinuxShun" inode/directory %f)
menu(pin "贴到屏幕（LinuxShun）" "Pin to screen (LinuxShun)" image/* %F)
menu(hang "挂到晾衣绳（LinuxShun）" "Hang on the clothesline (LinuxShun)" image/* %F)
menu(read-text "识别文字（LinuxShun）" "Read text (LinuxShun)" image/* %f)
menu(show-preview "预览（LinuxShun）" "Preview (LinuxShun)" application/octet-stream %f)
file(WRITE "${share}/applications/org.linuxshun.URL.desktop" "[Desktop Entry]
Type=Application
Name=LinuxShun URL Handler
Name[zh_CN]=LinuxShun 链接
NoDisplay=true
Exec=\"${executable}\" %u
Icon=org.linuxshun.LinuxShun
X-KDE-Wayland-Interfaces=org_kde_plasma_window_management
X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2
MimeType=x-scheme-handler/linuxshun;
")
if(CMAKE_INSTALL_PREFIX STREQUAL "/usr")
    set(start "/usr/bin/linuxshun --background")
else()
    # 本地前缀由 XDG 解析；重定位时只需更新 desktop 的 Exec。
    file(WRITE "${share}/applications/org.linuxshun.Background.desktop" "[Desktop Entry]
Type=Application
Name=LinuxShun Background
X-KDE-Wayland-Interfaces=org_kde_plasma_window_management
X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2
NoDisplay=true
Exec=\"${executable}\" --background
Icon=org.linuxshun.LinuxShun
")
    set(start "/usr/bin/gtk-launch org.linuxshun.Background")
endif()
file(WRITE "${share}/dbus-1/services/org.linuxshun.Search.service" "[D-BUS Service]
Name=org.linuxshun.Search
Exec=${start}
")
