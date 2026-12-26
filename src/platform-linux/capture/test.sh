#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
cd "$root"
out=${1:-"$root/build/native-port"}
if [[ -z ${2:-} && ${LINUXSHUN_CAPTURE_TESTS:-} == services ]]; then
    # 第一阶段的聚合入口。后续测试分别在自己的隔离会话中运行。
    set -- "$out" "recovery,hostAndLatency,singleInstance,slowClipboard,storage,plugin"
fi
work=$(mktemp -d "$root/build/cw.XXXXXX")
source "$root/src/platform-linux/test-session.sh"
own_test_session "$work"
mkdir -p "$work/home/.config/menus" "$work/home/.local/share/applications" "$out/capture/screens"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
# 虚拟会话使用私有测试门户。禁止自动激活桌面门户和文档挂载。
services="$work/home/.local/share/dbus-1/services"
mkdir -p "$services"
printf '[D-BUS Service]\nName=org.freedesktop.portal.Desktop\nExec=/usr/bin/false\n' >"$services/org.freedesktop.portal.Desktop.service"
entry=org.linuxshun.capture.desktop
cp "$out/share/applications/$entry" "$work/home/.local/share/applications/"
sed '/^X-KDE-Wayland-Interfaces=/s/$/,org_kde_kwin_fake_input/;s@/LinuxShunCapture"@/capture_flow"@' "$out/share/applications/$entry" > "$work/home/.local/share/applications/org.linuxshun.capture.flow.desktop"
[[ ${2:-} != plainDesktop ]] || export LINUXSHUN_BACKEND=overlays:xdg,clipboard:none
export NESTED_KWIN_ARGS="--width 1280 --height 900 --output-count 2"
bash src/platform-linux/nested-session.sh "$work" bash -euc '
    umask 077
    export LANG="$3" QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic
    if [[ "$2" == software ]]; then export QT_QUICK_BACKEND=software; fi
    export CAPTURE_TEST="$4"
    if [[ $4 != hostAndLatency ]]; then
        export MESA_SHADER_CACHE_DIR="$1/test-cache/mesa" QML_DISK_CACHE_PATH="$1/test-cache/capture-qml"
        mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
    fi
    if [[ "$4" == dictionaries ]]; then
        mkdir -p "$WORK/dictionaries/components"
        cp -a "$1/capture/components/ppocr-v6-ort1.30.0-linux-x64" "$WORK/dictionaries/components/"
    fi
    if [[ "$4" == models || "$4" == languages || "$4" == dictionaries ]]; then
        export MODEL_TEST=1 https_proxy="$5"
    fi
    sleep 0.4
    kscreen-doctor output.Virtual-1.scale.1.5 output.Virtual-1.position.1280,0
    sleep 0.2
    cp "$1/bin/LinuxShunCapture" "$WORK/unregistered"
    if "$WORK/unregistered" --fullscreen "$WORK/denied.png" 2>"$WORK/denied.log"; then
        echo "Capture accepted without a desktop entry" >&2
        exit 1
    fi
    grep -q NoAuthorized "$WORK/denied.log" && test ! -e "$WORK/denied.png" || exit 1
    if [[ $4 == offline || $4 == cpu ]]; then
        exec python3 src/platform-linux/localmodel/offline.py "$1" "$4"
    fi
    "$1/bin/capture_flow" "$1/capture/screens"
' capture "$out" "${CAPTURE_RENDERER:-default}" "${LANG:-C.UTF-8}" "${2:-}" "${https_proxy:-}"

# 仅离线测试程序按其上游目录布局查找资源。发布程序的 bin 目录不放模型。
fixtures="$out/capture"
publish_fixture() {
    local source=$1 target=$2 stage
    mkdir -p "$(dirname "$target")"
    if [[ -f $target ]] && cmp -s "$source" "$target"; then return; fi
    stage=$(mktemp "$target.XXXXXX")
    cp "$source" "$stage"
    mv -T "$stage" "$target"
}
case "${2:-}" in
    models)
        chmod go-w "$fixtures"
        umask 077
        for file in libonnxruntime.so.1.30.0 ocr/PP-OCRv6_{det,rec}_tiny.onnx table/slanet-plus.onnx; do
            publish_fixture "$fixtures/components/ppocr-v6-ort1.30.0-linux-x64/$file" "$fixtures/$file"
        done
        ;;
    languages)
        publish_fixture "$fixtures/components/ppocr-v6-rec-small/PP-OCRv6_rec_small.onnx" "$fixtures/ocr-precise/PP-OCRv6_rec_small.onnx"
        ;;
esac
