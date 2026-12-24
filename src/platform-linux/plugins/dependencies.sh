#!/usr/bin/env bash
set -euo pipefail
mkdir -p "$1"
cd "$1"
export TMPDIR=$PWD
for pair in libarchive-dev:libarchive13t64 libsqlite3-dev:libsqlite3-0; do
    name=${pair%:*}
    version=$(dpkg-query -W -f='${Version}' "${pair#*:}")
    deb=${name}_${version}_amd64.deb
    if [[ ! -f "$deb.ready" ]]; then
        [[ -s "$deb" ]] || apt-get download "$name=$version"
        [[ ! -L "$deb" && $(dpkg-deb -W --showformat='${Package}=${Version}:${Architecture}' "$deb") == "$name=$version:amd64" ]]
        dpkg-deb -x "$deb" .
        touch "$deb.ready"
    fi
done
