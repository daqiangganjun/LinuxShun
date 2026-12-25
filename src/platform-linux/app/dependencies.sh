#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
export TMPDIR="$root/build/native-port/tmp"
mkdir -p "$root/build/deps/kde-debs" "$TMPDIR"
cd "$root/build/deps/kde-debs"
specs=(libsystemd-dev=259.9-0ubuntu0.1 libudev-dev=259.9-0ubuntu0.1 qt6-image-formats-plugin-pdf=6.10.2+dfsg-1 libqt6pdfquick6=6.10.2+dfsg-1 qml6-module-qtquick-pdf=6.10.2+dfsg-1 libarchive-dev=3.8.5-1ubuntu2.4 qt6-multimedia-dev=6.10.2-2 libei-dev=1.5.0-3 libeis-dev=1.5.0-3 kwayland-dev=4:6.6.4-0ubuntu1
    wayland-protocols=1.47-1 libwayland-dev=1.24.0-2 libwayland-bin=1.24.0-2 plasma-wayland-protocols=1.20.0-2
    libkf6globalaccel-dev=6.24.0-0ubuntu1 libkf6statusnotifieritem-dev=6.24.0-0ubuntu1
    liblayershellqtinterface-dev=6.6.4-0ubuntu1 libkf6windowsystem-dev=6.24.0-0ubuntu1
    libgio-2.0-dev=2.88.0-1ubuntu0.1 libssl-dev=3.5.5-1ubuntu3.8)
missing=()
for spec in "${specs[@]}"; do
    disk=${spec/:/%3a}
    [[ -s ${disk/=/_}_amd64.deb || -s ${spec/=/_}_all.deb ]] || missing+=("$spec")
done
if ((${#missing[@]})); then apt-get download "${missing[@]}"; fi
for spec in "${specs[@]}"; do
    arch=amd64
    [[ $spec != *wayland-protocols=* ]] || arch=all
    disk=${spec/:/%3a}
    file=${disk/=/_}_$arch.deb
    [[ ! -L $file && $(dpkg-deb -W --showformat='${Package}=${Version}:${Architecture}' "$file") == "$spec:$arch" ]]
    if [[ ! -f ../kde/.$file || $file -nt ../kde/.$file ]]; then
        dpkg-deb -x "$file" ../kde
        touch "../kde/.$file"
    fi
done
