#!/usr/bin/env bash
# 可选的隔离会话夹具。Ubuntu 的浏览器过渡包会启动 Snap，因此只解包已校验的 Debian 二进制。
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/../.."
mkdir -p build/deps/access/browsers
cd build/deps/access
export TMPDIR=$PWD
while read -r hash path; do
    file=${path##*/}
    case "$file" in
        chromium_*) file=chromium.deb ;;
        chromium-common_*) file=chromium-common.deb ;;
        firefox-esr_*) file=firefox-esr.deb ;;
    esac
    if [[ ! -s $file ]]; then
        curl -fsSL --retry 2 --output "$file.part" "https://deb.debian.org/debian/pool/main/$path"
        mv "$file.part" "$file"
    fi
    printf '%s  %s\n' "$hash" "$file" | sha256sum -c -
    dpkg-deb -x "$file" browsers
done <<'PACKAGES'
9325777fb842eafa3f992209ee6f1b69bad76c3311a88efd4d7772cec22e3795 c/chromium/chromium_156.0.8078.79-1~deb13u1_amd64.deb
29d9a33123bcc5aba47746eb89a72d973bf7a737e3820425c7496904f7235fbd c/chromium/chromium-common_156.0.8078.79-1~deb13u1_amd64.deb
bb5e541b496e62533742322d3de176d4c0e10aa81032057e437fa61eff827206 f/firefox-esr/firefox-esr_153.5.1esr-1~deb13u1_amd64.deb
5504299ad0e3c0a9ca9f962a68a650a040db52f9f416a109e74df48d55601d3f libj/libjpeg-turbo/libjpeg62-turbo_2.1.5-4_amd64.deb
5c2baac5c97a1fe01c4f0a2216743b901dc72437351e7451725a394c08037bcc libv/libvpx/libvpx9_1.15.0-2.1+deb13u1_amd64.deb
d1ced361cc6053f8b1eaf1cb3095085a1645491819131919d900ad1e1922643b o/openh264/libopenh264-8_2.6.0+dfsg-2_amd64.deb
PACKAGES
