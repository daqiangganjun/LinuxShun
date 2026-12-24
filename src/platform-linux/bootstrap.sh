#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/env.sh"
mkdir -p "$deps/debs"
cd "$deps/debs"
# 种子只读，保留独立副本，后续解包不会写入来源工作区。
seed=${WINSHUN_TOOLS:-$root/../../build/deps/tools}
for runtime in libqt6core6t64 libqt6gui6 libqt6quick6 libqt6qml6 libqt6svg6; do
    version=$(dpkg-query -W -f='${Version}' "$runtime")
    if [[ $version != 6.10.2[-+]* ]]; then
        echo "Expected Qt 6.10.2, found $runtime $version" >&2
        exit 1
    fi
done
if [[ ! -x $prefix/bin/$CXX && -x $seed/usr/bin/$CXX ]]; then
    cp -a --reflink=auto "$seed/." "$deps/tools/"
fi
packages=(qmake6 qmake6-bin libqt6qmlcompiler6 qt6-base-private-dev qt6-declarative-dev qt6-declarative-private-dev qt6-svg-dev
    qt6-tools-dev qt6-declarative-dev-tools qt6-base-dev-tools qt6-l10n-tools libxkbcommon-dev)
if [[ ! -x $prefix/bin/$CXX ]]; then
    packages+=(g++-15-x86-64-linux-gnu gcc-15-x86-64-linux-gnu cpp-15-x86-64-linux-gnu
        libstdc++-15-dev libgcc-15-dev binutils binutils-x86-64-linux-gnu libbinutils libsframe3
        libctf0 libctf-nobfd0 cmake cmake-data libjsoncpp26 librhash1 ninja-build qt6-base-dev
        libgl-dev libglx-dev libopengl-dev)
fi
missing=()
for pkg in "${packages[@]}"; do
    compgen -G "${pkg}_*.deb" >/dev/null || missing+=("$pkg")
done
if ((${#missing[@]})); then
    apt-get download "${missing[@]}"
fi
for pkg in "${packages[@]}"; do
    archives=("${pkg}_"*.deb)
    if ((${#archives[@]} != 1)); then
        echo "Expected a single archive for $pkg in $PWD" >&2
        exit 1
    fi
    deb=${archives[0]}
    if [[ $pkg == qt6-* || $pkg == qmake6* || $pkg == libqt6* ]]; then
        if [[ $(dpkg-deb -f "$deb" Version) != 6.10.2[-+]* ]]; then
            echo "Qt version mismatch in $deb" >&2
            exit 1
        fi
    fi
    if [[ ! -f $deps/.$deb.extracted || $deb -nt $deps/.$deb.extracted ]]; then
        dpkg-deb -x "$deb" "$deps/tools"
        touch "$deps/.$deb.extracted"
    fi
done
# 开发包的相对符号链接需在同一前缀找到系统的运行库。
for file in /usr/lib/$arch/{libQt6*.so.6*,libGL*.so.[0-9]*,libOpenGL.so.*,libxkbcommon.so.*}; do
    dest=$prefix/lib/$arch/${file##*/}
    [[ ! -e $file || -e $dest || -L $dest ]] || ln -s "$file" "$dest"
done
"$CXX" --version
cmake --version
ninja --version
"$prefix/lib/qt6/libexec/moc" -v
