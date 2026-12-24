set(access_test "${fixtures}/desktop.sh")
cli_read("${access_test}")
port_patch([=[fixtures=$(dirname "$(realpath "$0")")]=] "fixtures=\"${fixtures}\"")
# 测试也使用实际安装规则生成的授权入口。
string(FIND "${body}" "printf '[Desktop Entry]\\nType=Application\\nName=LinuxShun" first)
string(FIND "${body}" "export NESTED_KWIN_ARGS=" last)
if(first LESS 0 OR last LESS_EQUAL first)
    message(FATAL_ERROR "Review the AI screen test desktop entry")
endif()
string(SUBSTRING "${body}" 0 ${first} before)
string(SUBSTRING "${body}" ${last} -1 after)
set(body "${before}cp \"$out/share/applications/org.linuxshun.WinShun.desktop\" \"$apps/\"\n${after}")
port_patch([=[    /usr/bin/python3 "$1/targets.py" "$3" "$2"]=] [=[    case "$3" in
        window|kate|firefox|chromium)
            mkdir -p profile/WinShun "$XDG_CONFIG_HOME/WinShun" files
            printf "accessibility=true\n" >"$XDG_CONFIG_HOME/WinShun/integration.ini"
            printf "[Launcher]\nExplorerMenu=false\nUriProtocol=false\nDoubleCtrl=false\nDialogJump=false\nSpacePreview=false\n[Update]\nAutomatic=false\n[Plugin.winshun.capture]\nEnabled=false\n[Index]\nScope=folders\nFolders=%s/files\n" "$WORK" >profile/WinShun/WinShun.ini
            frontend=$2/bin/WinShun
            "$frontend" --profile "$WORK/profile" --background >frontend.log 2>&1 &
            application=$!
            cleanup() {
                "$frontend" --profile "$WORK/profile" --quit >>frontend.log 2>&1 || true
                wait "$application" || true
                kill "$registry" "$broker" 2>/dev/null || true
                wait || true
            }
            trap cleanup EXIT
            for i in {1..100}; do
                if busctl --user call org.linuxshun.Search /Search org.linuxshun.Search AccessibilityEnabled 2>/dev/null | grep -q true; then break; fi
                sleep .05
            done
            busctl --user call org.linuxshun.Search /Search org.linuxshun.Search AccessibilityEnabled | grep -q true
            ;;
    esac
    /usr/bin/python3 "$1/targets.py" "$3" "$2"]=])
set(access_script "${generated}/integration/access-desktop.sh")
file(CONFIGURE OUTPUT "${access_script}" CONTENT "${body}" @ONLY)
