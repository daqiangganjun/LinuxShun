#!/usr/bin/env bash
# 解包 libsmbclient 头文件（编译用）。加 server 时再解包 smbd，只供测试，不进安装包。
# Usage: dependencies.sh PREFIX [server]
set -euo pipefail
mkdir -p "$1"
cd "$1"
export TMPDIR=$PWD
packages=(libsmbclient-dev)
[[ ${2:-} != server ]] || packages+=(samba)
version=$(dpkg-query -W -f='${Version}' libsmbclient0)
for name in "${packages[@]}"; do
    deb=${name}_${version/:/%3a}_amd64.deb
    if [[ ! -f $deb.ready ]]; then
        [[ -s $deb ]] || apt-get download "$name=$version"
        [[ ! -L $deb && $(dpkg-deb -W --showformat='${Package}=${Version}:${Architecture}' "$deb") == "$name=$version:amd64" ]]
        mkdir -p "$name"
        dpkg-deb -x "$deb" "$name"
        touch "$deb.ready"
    fi
done
