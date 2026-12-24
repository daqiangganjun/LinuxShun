#!/usr/bin/env bash
# 仅在本树解开开发包，运行库使用发行版的版本。
set -euo pipefail
mkdir -p "$1"
cd "$1"
exec 9>.lock
flock 9
extract() {
    local package=$1 version=$2 arch=${3:-amd64}
    local archive=${package}_${version/:/%3a}_${arch}.deb
    [[ ! -f "$archive.ready" ]] || return 0
    [[ -f "$archive" ]] || apt-get download "$package=$version"
    [[ ! -L "$archive" && $(dpkg-deb -W --showformat='${Package}=${Version}:${Architecture}' "$archive") == "$package=$version:$arch" ]]
    dpkg-deb -x "$archive" .
    touch "$archive.ready"
}
for pair in liblayershellqtinterface-dev:liblayershellqtinterface6 kwayland-dev:libkwaylandclient6 \
            libwayland-bin:libwayland-client0 libwayland-dev:libwayland-client0; do
    extract "${pair%:*}" "$(dpkg-query -W -f='${Version}' "${pair#*:}")"
done
extract wayland-protocols 1.47-1 all
extract plasma-wayland-protocols 1.20.0-2 all
