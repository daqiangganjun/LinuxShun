#!/usr/bin/env bash
# 缺少的打包工具只下载、解包到本树，保留系统 dpkg 数据库用于计算运行依赖。
set -euo pipefail
tools=$root/build/deps/packaging
if ! command -v lintian >/dev/null || ! command -v dpkg-shlibdeps >/dev/null || ! command -v objdump >/dev/null; then
    mkdir -p "$tools/debs" "$tools/tools"
    (
        cd "$tools/debs"
        flock 9
        if [[ ! -f "$tools/.ready" ]]; then
            apt-get -s --no-install-recommends install lintian dpkg-dev binutils |
                awk '/^Inst / {print $2}' > "$tools/packages.txt"
            xargs -r -n 24 -P 2 apt-get download < "$tools/packages.txt"
            for package in *.deb; do dpkg-deb -x "$package" "$tools/tools"; done
            touch "$tools/.ready"
        fi
    ) 9>"$tools/lock"
    base=$tools/tools/usr
    # lintian 清除子进程的 LD_LIBRARY_PATH，binutils 仍需用同批解包的库。
    mkdir -p "$tools/commands"
    for program in ar nm readelf objdump strings strip; do
        cat > "$tools/commands/$program" <<'WRAPPER'
#!/bin/sh
local_usr=$(cd "$(dirname "$0")/../tools/usr" && pwd -P)
export LD_LIBRARY_PATH=$local_usr/lib/x86_64-linux-gnu
exec "$local_usr/bin/${0##*/}" "$@"
WRAPPER
        chmod +x "$tools/commands/$program"
    done
    export PATH=$tools/commands:$base/bin:$PATH
    export PERL5LIB=$base/share/perl5:$tools/tools$(perl -MConfig -e 'print $Config{vendorarch}')
    export LD_LIBRARY_PATH=$base/lib/x86_64-linux-gnu
fi
