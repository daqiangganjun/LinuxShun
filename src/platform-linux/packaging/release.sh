#!/usr/bin/env bash
# 发布、验签、密钥保管和隔离验证见同目录 README.Debian。
# 生成本地发布目录。正式签名步骤可在完全离线的设备上执行。
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$here/../../.." && pwd -P)
export TMPDIR="$root/build/pkg/tmp"
mkdir -p "$TMPDIR"
exec 9>"$root/build/pkg/release.lock"
flock 9
die() { echo "$*" >&2; exit 1; }
sign() {
    local dir=$1 key=$2 file
    cd "$dir"
    [[ $(wc -l <SHA256SUMS) == 1 ]] || die "Expected one checksum"
    file=$(cut -c67- SHA256SUMS)
    [[ $file =~ ^linuxshun_[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+_amd64\.deb$ ]] || die "Invalid package name"
    sha256sum --strict --check SHA256SUMS
    dpkg-deb --fsys-tarfile "$file" | tar -xOf - ./usr/share/linuxshun/release.pem >release.pem
    openssl pkeyutl -sign -inkey "$key" -rawin -in SHA256SUMS -out SHA256SUMS.sig.part
    openssl pkeyutl -verify -pubin -inkey release.pem -rawin -in SHA256SUMS -sigfile SHA256SUMS.sig.part
    mv -T SHA256SUMS.sig.part SHA256SUMS.sig
    echo "Verified local release: $dir"
}

unset LINUXSHUN_TEST_SIGN LINUXSHUN_PUBLIC_KEY
dest=$root/dist
case ${1:-} in
    --prepare)
        [[ $# == 2 ]] || die "Usage: release.sh --prepare PUBLIC.pem"
        export LINUXSHUN_PUBLIC_KEY=$(realpath -e "$2")
        [[ -f $LINUXSHUN_PUBLIC_KEY ]] || die "Missing public key"
        ;;
    --sign)
        [[ $# == 2 ]] || die "Usage: release.sh --sign PRIVATE.pem"
        sign "$dest" "$(realpath -e "$2")"
        exit
        ;;
    --test-sign)
        export LINUXSHUN_TEST_SIGN=1
        dest=$dest/test-signed
        dir=$(mktemp -d "$TMPDIR/signing.XXXXXXXX")
        trap 'rm -f -- "$dir/private.pem" "$dir/public.pem"; rmdir "$dir"' EXIT
        openssl genpkey -algorithm ED25519 -out "$dir/private.pem"
        openssl pkey -in "$dir/private.pem" -pubout -out "$dir/public.pem"
        cp "$dir/public.pem" "$root/build/pkg/test-public.pem"
        export LINUXSHUN_PUBLIC_KEY=$root/build/pkg/test-public.pem
        ;;
    --unsigned) ;;
    *) die "Usage: release.sh --prepare PUBLIC.pem | --sign PRIVATE.pem | --test-sign | --unsigned" ;;
esac
LINUXSHUN_RELEASE_LOCKED=1 bash "$here/build-deb.sh"
version=$(awk '$1=="VERSION" {print $2; exit}' "$root/CMakeLists.txt").${LINUXSHUN_REVISION:-2}
file=linuxshun_${version}_amd64.deb
cd "$dest"
sha256sum "$file" > SHA256SUMS
cat > RELEASE.md <<NOTES
# LinuxShun v$version

[WinShun](https://github.com/LingCore/WinShun) 的非官方 Linux 移植，基于上游 ${version%.*}。

- 系统：Ubuntu / Kubuntu 26.04，amd64。首选 KDE Plasma 6.6 Wayland，GNOME 50 为基础支持。
- 安装：\`sudo apt install ./$file\`
- 核对：\`sha256sum -c SHA256SUMS\`。程序内更新会自动核对发布签名。
- 功能状态和已知问题见[复刻进度](https://github.com/daqiangganjun/LinuxShun/blob/linux-native/复刻进度.md)。
NOTES
case $1 in
    --test-sign)
        echo '仅供测试，临时私钥已安排销毁，不可对外发布。' >> RELEASE.md
        sign "$dest" "$dir/private.pem"
        ;;
    --unsigned) echo '未配置发布公钥，此包只支持手动更新。' >> RELEASE.md ;;
esac
echo "Local artifacts: $dest"
