#!/usr/bin/env bash
# 卸载或升级先执行，失败保留旧程序和恢复记录。
set -euo pipefail
bin=$(cd "$(dirname "$0")" && pwd -P)
exec "$bin/linuxshun" "$@" --quit
