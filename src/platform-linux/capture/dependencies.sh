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
for pair in libavcodec-dev:libavcodec62 libavformat-dev:libavformat62 libavutil-dev:libavutil60 \
        libswscale-dev:libswscale9 libswresample-dev:libswresample6 libpipewire-0.3-dev:libpipewire-0.3-0t64 \
        libspa-0.2-dev:libspa-0.2-modules libsqlite3-dev:libsqlite3-0 libgif-dev:libgif7; do
    extract "${pair%:*}" "$(dpkg-query -W -f='${Version}' "${pair#*:}")"
done
extract wayland-protocols 1.47-1 all
extract plasma-wayland-protocols 1.20.0-2 all

# 编译只需官方发行标签的六个头文件，校验值与 Linux x64 发布包一致。
mkdir -p ort/include
cd ort/include
base=https://raw.githubusercontent.com/microsoft/onnxruntime/v1.30.0/include/onnxruntime/core/session
while read -r digest name; do
    if [[ -f $name ]] && echo "$digest  $name" | sha256sum --check --status; then continue; fi
    curl -fsSL --retry 2 --connect-timeout 12 "$base/$name" -o "$name.part"
    echo "$digest  $name.part" | sha256sum --check
    mv -T "$name.part" "$name"
done <<'HEADERS'
e035e30c27e74c8c00e0f483e576e12b4067d17f12e9237fd6eff8b346c9b381  onnxruntime_c_api.h
a738d39d35473e6986f7f4e444c49e5c17add5cc4e62a7f20c1200d7688a7db0  onnxruntime_cxx_api.h
05f5c93a6b10f9e364b694749ff708c3e2a4dd3300af2a7ce20e57fc7b14cda4  onnxruntime_cxx_inline.h
e6c986c9e98583f8113b2c6bc3864814883b806d501cf24da4d239c45753e235  onnxruntime_ep_c_api.h
5ce3b054e798eced8d14f5b86e98692fd33470463f96194ce0700a2d53dd8721  onnxruntime_error_code.h
88b242845d25981633a0bbd1c148e273cf8bfb016ea3f57c4af41a06530f72b0  onnxruntime_float16.h
HEADERS
