#pragma once
#include "Gallery.h"
namespace ws {
// 插件库、插件包和说明的下载，只允许 GitHub。
plugin::gallery::Fetcher pluginFetcher(int timeoutMs);
}
