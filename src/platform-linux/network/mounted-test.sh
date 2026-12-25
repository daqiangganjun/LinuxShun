#!/usr/bin/env bash
# 在私有目录里挂载测试用的 FUSE 文件系统，结束后确认已卸载。
# Usage: mounted-test.sh TEST_PROGRAM [test arguments...]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
test=$(realpath "$1"); shift
[[ -c /dev/fuse ]] && command -v fusermount3 >/dev/null || { echo "FUSE is not available" >&2; exit 77; }
work=$(mktemp -d "$(realpath "$here/../../../build")/mt.XXXXXX")
mkdir -p "$work"/{source,control,mnt,local,home}
export MOUNT_WORK=$work SLOWFS=$here/slowfs.py HOME=$work/home XDG_RUNTIME_DIR=$work/home
status=0
timeout -k 5 60 "$test" "$@" || status=$?
rm -f "$work/control/hang"
if grep -qF " $work/mnt " /proc/self/mountinfo; then
    fusermount3 -u -z "$work/mnt"
    echo "The test left a mount behind" >&2
    status=1
fi
# 只有确认没有挂载时才清理。
if ((status == 0)) && [[ $work == */build/mt.* ]] && ! grep -qF " $work/" /proc/self/mountinfo; then
    rm -rf --one-file-system -- "$work"
else
    echo "Kept $work" >&2
fi
exit "$status"
