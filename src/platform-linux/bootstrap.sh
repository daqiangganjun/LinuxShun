#!/usr/bin/env bash
set -euo pipefail
export PATH=/usr/bin:/bin
unset LD_LIBRARY_PATH LD_PRELOAD
root=$(cd "$(dirname "$0")/../.." && pwd -P)
if [[ -n ${LINUXSHUN_TOOLS:-} ]]; then LINUXSHUN_TOOLS=$(realpath -e "$LINUXSHUN_TOOLS"); fi
deps=$root/build/deps
export TMPDIR=$root/build/native-port/tmp
mkdir -p "$TMPDIR" "$deps/debs"
cd "$deps/debs"
arch=x86_64-linux-gnu
fail() { echo "$*" >&2; exit 1; }
[[ $(dpkg --print-architecture) == amd64 ]] || fail "Expected Ubuntu amd64"
base=6.10.2+dfsg-7
qml=6.10.2+dfsg-3
check_runtime() {
    local version=$1 pkg
    shift
    for pkg in "$@"; do
        [[ $(dpkg-query -W -f='${db:Status-Status} ${Architecture} ${Version}' "$pkg") == "installed amd64 $version" ]] ||
            fail "Required runtime: $pkg:amd64=$version"
    done
}
check_runtime "$base" libqt6{core6t64,gui6,sql6,sql6-sqlite,test6,opengl6,network6,waylandclient6} qt6-qpa-plugins
check_runtime "$qml" libqt6{quick6,qml6,qmlmodels6,qmlworkerscript6,quickcontrols2-6,quicktemplates2-6} \
    qml6-module-{qtquick,qtquick-controls,qtquick-layouts,qtquick-templates,qtquick-window,qtqml-workerscript}
check_runtime 6.10.2-2 libqt6svg6
check_runtime 6.10.2-4 qt6-wayland

# 只发布完整前缀。中断留下的 staging 和旧版解包标记均不参与判断。
ready() {
    local p=$1/usr item
    for item in bin/{$arch-g++-15,$arch-gcc-15,cmake,ninja,ar,ranlib} lib/qt6/libexec/{moc,rcc,qmltyperegistrar}; do
        [[ -x $p/$item ]] || return 1
    done
    for item in include/$arch/qt6/{QtCore/qglobal.h,QtCore/6.10.2/QtCore/private/qglobal_p.h,QtQml/6.10.2/QtQml/private/qqmlengine_p.h,QtSvg/QSvgRenderer} \
        lib/$arch/cmake/{Qt6,Qt6CorePrivate,Qt6GuiPrivate,Qt6Quick,Qt6LinguistTools} lib/$arch/libQt6Core.so; do
        [[ -e $p/$item ]] || return 1
    done
    LD_LIBRARY_PATH="$p/lib/$arch" "$p/bin/$arch-g++-15" -dumpfullversion | grep -qx '15.2.0' &&
        LD_LIBRARY_PATH="$p/lib/$arch" "$p/bin/cmake" --version | grep -q '^cmake version 4.2.3$' &&
        LD_LIBRARY_PATH="$p/lib/$arch" "$p/bin/ninja" --version | grep -qx '1.13.2' &&
        LD_LIBRARY_PATH="$p/lib/$arch" "$p/lib/qt6/libexec/moc" -v 2>&1 | grep -qx 'moc 6.10.2'
}
exec 9>"$deps/bootstrap.lock"
flock 9
stamp=ubuntu-amd64-qt6102-v1
if [[ -f $deps/tools/.$stamp ]] && ready "$deps/tools"; then
    echo "Local toolchain ready"
    exit 0
fi
stage=$(mktemp -d "$deps/stage.XXXXXXXX")
packages=(qmake6=$base qmake6-bin=$base qt6-base-dev=$base qt6-base-private-dev=$base qt6-base-dev-tools=$base
    libqt6qmlcompiler6=$qml qt6-declarative-dev=$qml qt6-declarative-private-dev=$qml qt6-declarative-dev-tools=$qml
    qt6-svg-dev=6.10.2-2 qt6-tools-dev=6.10.2-1 qt6-l10n-tools=6.10.2-1 libxkbcommon-dev=1.13.1-1
    libgl-dev=1.7.0-3 libglx-dev=1.7.0-3 libopengl-dev=1.7.0-3)
if [[ -n ${LINUXSHUN_TOOLS:-} ]]; then
    seed=$(realpath -e "$LINUXSHUN_TOOLS")
    [[ -x $seed/usr/bin/$arch-g++-15 && -x $seed/usr/bin/cmake && -x $seed/usr/bin/ninja ]] || fail "Invalid LINUXSHUN_TOOLS"
    [[ $stage != "$seed/"* ]] || fail "Nested toolchain paths"
    while IFS= read -r -d '' link; do
        dest=$(realpath -m "$link")
        [[ $dest == "$seed/"* || ( $dest == /usr/lib/$arch/lib*.so.* && -f $dest ) ]] ||
            fail "External seed link: $link"
    done < <(find "$seed" -type l -print0)
    cp -a --reflink=auto "$seed/." "$stage/"
else
    packages+=({g++-15-x86-64-linux-gnu,gcc-15-x86-64-linux-gnu,cpp-15-x86-64-linux-gnu,libstdc++-15-dev,libgcc-15-dev}=15.2.0-16ubuntu1
        {binutils,binutils-x86-64-linux-gnu,libbinutils,libsframe3,libctf0,libctf-nobfd0}=2.46-3ubuntu2.2
        cmake=4.2.3-2ubuntu2 cmake-data=4.2.3-2ubuntu2 libjsoncpp26=1.9.6-5 librhash1=1.4.6-1.1 ninja-build=1.13.2-1)
fi
missing=()
archives=()
for spec in "${packages[@]}"; do
    pkg=${spec%=*}
    target=amd64
    [[ $pkg != cmake-data ]] || target=all
    deb=${pkg}_${spec#*=}_${target}.deb
    archives+=("$deb")
    [[ -s $deb ]] || missing+=("$spec")
done
if ((${#missing[@]})); then
    apt-get download "${missing[@]}"
fi
for deb in "${archives[@]}"; do
    [[ -f $deb && ! -L $deb ]] || fail "Invalid archive: $deb"
    metadata=$(dpkg-deb -W --showformat='${Package}_${Version}_${Architecture}.deb' "$deb")
    [[ $metadata == "$deb" ]] || fail "Unexpected package metadata: $deb"
    dpkg-deb -x "$deb" "$stage"
done
for file in /usr/lib/$arch/{libQt6*.so.6*,libGL*.so.[0-9]*,libOpenGL.so.*,libxkbcommon.so.*}; do
    dest=$stage/usr/lib/$arch/${file##*/}
    [[ ! -e $file || -e $dest || -L $dest ]] || ln -s "$file" "$dest"
done
ready "$stage" || fail "Incomplete toolchain: $stage"
touch "$stage/.$stamp"
[[ ! -L $deps/tools ]] || fail "Refusing a linked tools prefix"
if [[ -e $deps/tools ]]; then
    mv -T "$deps/tools" "$stage.previous"
fi
mv -T "$stage" "$deps/tools"
echo "Local toolchain prepared"
