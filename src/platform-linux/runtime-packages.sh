#!/usr/bin/env bash
# 在目标 Ubuntu 上核对已安装运行库、Qt 动态模块与桌面服务。
set -euo pipefail
export LC_ALL=C PATH=/usr/bin:/bin
unset LD_LIBRARY_PATH LD_PRELOAD
prefix=$(realpath "${1:?Usage: runtime-packages.sh PREFIX}")
qt=/usr/lib/x86_64-linux-gnu/qt6/plugins
binaries=("$prefix"/bin/WinShun{,Capture,Extract})
plugins=("$qt"/{platforms/libqwayland,sqldrivers/libqsqlite,imageformats/libqsvg,tls/libqopensslbackend}.so
    "$qt"/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so "$qt"/platformthemes/KDEPlasmaPlatformTheme6.so
    "$qt"/../qml/QtQuick/{Controls/Basic,Layouts,Effects,Templates,Window}/*.so)
libraries=$(ldd -r "${binaries[@]}" "${plugins[@]}")
if grep -E 'not found|undefined symbol' <<<"$libraries" >&2; then exit 1; fi
{
    awk '$2=="=>" && $3 ~ /^\// && $1 != "libpdfium.so" {print $3}' <<<"$libraries" |
        xargs -r realpath | sort -u | xargs -r dpkg-query -S | cut -d: -f1
    realpath "${plugins[@]}" | xargs dpkg-query -S | cut -d: -f1
    printf '%s\n' qml6-module-{qtqml,qtqml-models,qtqml-workerscript,qtquick,qtquick-controls,qtquick-effects,qtquick-layouts,qtquick-templates,qtquick-window} \
        kwin-wayland kwin-common plasma-workspace kglobalacceld systemsettings kwallet6 xdg-desktop-portal-kde dbus-user-session \
        shared-mime-info kf6-breeze-icon-theme ca-certificates xdg-utils qt6-wayland
} | sort -u | xargs dpkg-query -W -f='${Package}\t${Version}\n' | awk -F '\t' '
    !$2 { print "Package not installed: " $1 > "/dev/stderr"; missing=1; next }
    { print }
    END { exit missing }
'
