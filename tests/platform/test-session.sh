#!/usr/bin/env bash
# 会删目录的清理函数：拒绝仓库外、链接、上级目录、空路径和名字不对的目录，只删自己的会话。
# Usage: test-session.sh <platform-linux-dir>
set -euo pipefail
port=$(realpath "$1")
build=$(realpath "$port/../../build")
mkdir -p "$build"
work=$(mktemp -d "$build/clean.XXXXXX")
# 假仓库：即使函数判断错了，被删的也只是这里的数据。
fake=$work/repo
mkdir -p "$fake/src/platform-linux" "$fake/build/plain" "$work/outside.abcdef"
cp "$port/test-session.sh" "$fake/src/platform-linux/"
# shellcheck source=/dev/null
HOME_BASE=$work
getent() { echo "x:x:1:1::$HOME_BASE/home:/bin/sh"; }
source "$fake/src/platform-linux/test-session.sh"
echo keep >"$work/outside.abcdef/data"
session=$(mktemp -d "$fake/build/s.XXXXXX")
ln -s "$session" "$fake/build/link.abcdef"
ln -s "$work/outside.abcdef" "$session/out"
ln -s "$work/outside.abcdef/data" "$session/file"

refuse() {
    if remove_test_session "$1" 2>/dev/null; then echo "Accepted: '$1'"; exit 1; fi
}
refuse ""
refuse "relative/s.abcdef"
refuse "$work/outside.abcdef"
refuse "$fake/build"
refuse "$fake/build/plain"
refuse "$fake/build/link.abcdef"
refuse "$session/.."
refuse "$fake/build/../../outside.abcdef"
refuse "$session/out"
[[ -f $work/outside.abcdef/data && -d $session && -d $fake/build/plain ]]

(export KEEP_TEST_SESSION=1; finish_test_session 0 "$session" 2>/dev/null)
finish_test_session 1 "$session" 2>/dev/null
[[ -d $session ]]
finish_test_session 0 "$session"
[[ ! -e $session && $(<"$work/outside.abcdef/data") == keep ]]

unset -f getent
source "$port/test-session.sh"
finish_test_session 0 "$work"
[[ ! -e $work ]]
echo "Test session cleanup: passed"
