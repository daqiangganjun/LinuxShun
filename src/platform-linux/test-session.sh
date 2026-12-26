# 测试会话目录的清理和共享安装前缀。由各测试脚本 source。
# KEEP_TEST_SESSION=1 时保留会话目录。
_session_repo=$(realpath "$(dirname "${BASH_SOURCE[0]}")/../..")

# 只删本仓库 build 下或 ~/my_tmp 下、mktemp 生成的目录（名字以 .XXXXXX 那样的随机后缀结尾）。
remove_test_session() {
    local dir=${1:-} real root home inside=
    if [[ $dir != /* || $dir == */ || $dir == */../* || $dir == */.. || ! -d $dir || -L $dir ]]; then
        echo "Refusing to remove test session: '$dir'" >&2; return 1
    fi
    real=$(realpath -e -- "$dir") || return 1
    home=$(getent passwd "$(id -u)" | cut -d: -f6)
    for root in "$_session_repo/build" "$home/my_tmp"; do
        root=$(realpath -m -- "$root")
        [[ $real == "$root"/* ]] && inside=1
    done
    if [[ $real != "$dir" || -z $inside || ! ${real##*/} =~ ^[A-Za-z][A-Za-z0-9-]*\.[A-Za-z0-9_]{5,8}$ ]]; then
        echo "Refusing to remove test session: '$dir'" >&2; return 1
    fi
    if awk -v p="$real" '$5 == p || index($5, p "/") == 1 { found = 1 } END { exit !found }' /proc/self/mountinfo; then
        echo "Refusing to remove test session with mounts: '$dir'" >&2; return 1
    fi
    # 先单独删掉里面的链接，删目录时就没有东西能指到外面。
    find "$real" -xdev -type l -delete 2>/dev/null
    rm -rf --one-file-system -- "$real"
}

# finish_test_session <退出码> <目录>：成功就删，失败保留并打印路径。总是返回 0，不改变脚本的退出码。
finish_test_session() {
    if (($1 == 0)) && [[ ${KEEP_TEST_SESSION:-} != 1 ]]; then
        remove_test_session "$2" || echo "Kept test session: $2" >&2
    else
        echo "Kept test session: $2" >&2
    fi
    return 0
}

# install_test_prefix <构建目录> <目标前缀> [cmake]：装进该构建共享的一份安装，再硬链接过去。
# 目标里的文件与共享安装同一份数据：要改内容的测试须换成新文件（mv、sed -i、cp --remove-destination）。
install_test_prefix() {
    local out prefix=$2 cmake=${3:-cmake} shared
    out=$(realpath -e -- "$1")
    shared=$out/test-prefix
    mkdir -p "$prefix"
    (
        flock 9
        "$cmake" --install "$out" --prefix "$shared"
        cp -al "$shared/." "$prefix/" 2>/dev/null || cp -a "$shared/." "$prefix/"
    ) 9>"$out/test-prefix.lock"
    # 带安装路径的文字文件换成本会话的路径；sed -i 生成新文件，不影响共享安装。
    { grep -rlIF -- "$shared" "$prefix" || true; } | while IFS= read -r file; do sed -i "s|$shared|$prefix|g" "$file"; done
}

# own_test_session <目录>：脚本退出时按退出码收尾。脚本另有 EXIT 处理时，改为在处理里调用 finish_test_session。
own_test_session() {
    trap "finish_test_session \$? $(printf %q "$1")" EXIT
    trap 'exit 143' TERM
    trap 'exit 130' INT
}
