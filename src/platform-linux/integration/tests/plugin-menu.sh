# 由 live.sh 在隔离的安装前缀和会话下加载。
plugin() {
    if [[ $1 != enable ]]; then
        "$bin/ws" plugin "$1" "linuxshun.$2" --no-start
        return
    fi
    # ws 打开插件要用户在窗口里点确认，这里直接改设置文件，应用会重新读。
    python3 -I - "$ini" "Plugin.linuxshun.$2" <<'PY'
import os, re, sys
path, group = sys.argv[1:]
text = open(path, encoding='utf-8').read()
found = re.search(r'^\[%s\]\n(?:(?!\[).*\n?)*' % re.escape(group), text, re.M)
if found:
    block = re.sub(r'^Enabled=.*\n?', '', found[0], flags=re.M).replace(']\n', ']\nEnabled=true\n', 1)
    text = text[:found.start()] + block + text[found.end():]
else:
    text += '\n[%s]\nEnabled=true\n' % group
with open(path + '.new', 'w', encoding='utf-8') as out:
    out.write(text)
os.replace(path + '.new', path)
PY
}
prepare_plugin() {
    folder="$HOME/目标"
    menus=$XDG_DATA_HOME/kio/servicemenus
    wait_for test -f "$menus/linuxshun-search-in.desktop"
    case $mode in
        json_menu|send_menu)
            folder="$HOME/文档"
            mkdir -p "$folder"
            printf '{"linuxshun":"fixture 2026","count":42}' >"$folder/document & 1.json"
            if [[ $mode == json_menu ]]; then owner=devtools; name=json
            else owner=localsend; name=send; fi ;;
        plugin_menus|md5_menu|sha1_menu)
            folder="$HOME/文件"
            mkdir -p "$folder"
            printf 'sample input' >"$folder/file & 1.txt"
            owner=tools; hash=sha256
            if [[ $mode != plugin_menus ]]; then hash=${mode%_menu}; fi
            name=hash-$hash ;;
        archive_menu)
            folder="$HOME/目标/known"
            python3 -c 'import sys, zipfile; z=zipfile.ZipFile(sys.argv[1],"w");z.writestr("unique-orbit.txt","text");z.close()' "$folder/test & 1.zip"
            owner=archive; name=find ;;
        model_menu)
            folder="$HOME/模型"
            mkdir -p "$folder"
            cp "$root/src/modelview-plugin/tests/data/cube.fbx" "$folder/模型 & 1.fbx"
            owner=models; name=models ;;
        ocr_menu) owner=ocr-search; name=find ;;
    esac
    entry=$menus/linuxshun-plugin-linuxshun.$owner-$name.desktop
    [[ ! -e $entry ]]
    plugin enable "$owner"
    wait_for test -x "$entry"
    grep -F -- "--plugin-files linuxshun.$owner/$name " "$entry"
}
run_plugin() {
    open_menu 1
    key "$(head -1 rows)" 272
    case $mode in
        json_menu) wait_for grep -sF "linuxshun.$owner/LinuxShun" "$data/plugins.log"; sleep .55 ;;
        send_menu) wait_for view rows 'document & 1.json' ;;
        plugin_menus|md5_menu|sha1_menu)
            expected=$("${hash}sum" "$folder/file & 1.txt" | cut -d" " -f1)
            key 56+15
            copied() { test_action read | grep -iq "$expected"; }
            wait_for copied
            key 56+15
            plugin disable tools
            wait_for test ! -e "$entry"
            open_menu 0
            key 1
            if [[ $mode != plugin_menus ]]; then return; fi
            for pair in localsend:send devtools:json models:models ocr-search:find archive:find; do
                owner=${pair%:*}
                entry="$menus/linuxshun-plugin-linuxshun.$owner-${pair#*:}.desktop"
                plugin enable "$owner"
                wait_for test -x "$entry"
                plugin disable "$owner"
                wait_for test ! -e "$entry"
            done
            return ;;
        archive_menu)
            wait_for view folder "$folder/test & 1.zip"
            key 24 19 48 23 20
            wait_for view rows unique-orbit.txt
            ;;
        model_menu)
            sleep .95
            grep -F "linuxshun.models/LinuxShunModels" "$data/plugins.log"
            ;;
        ocr_menu)
            wait_for grep -q '^folders=' "$data/plugins/linuxshun.ocr-search.data/ocr-search.ini"
            grep -F 'known' "$data/plugins/linuxshun.ocr-search.data/ocr-search.ini"
            ;;
    esac
    sleep .45
    photo "$mode-result"
    if [[ $mode == model_menu ]]; then view model; fi
    plugin disable "$owner"
    wait_for test ! -e "$entry"
}
