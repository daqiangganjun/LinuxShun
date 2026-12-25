#pragma once
#include "Json.h"
#include "Lite.h"
#include <vector>

// 上游 --probe 报告的是 Windows 令牌，Linux 的沙箱另有 isolation.py。
namespace ws::plugin::sandbox {
struct FactsOptions {
    std::wstring spawnExe, parentMark;
    bool clipboard = false;
    std::vector<std::wstring> writeDirs;
};
inline json::Value collectFacts(const FactsOptions&) { return json::Value::Object {}; }
inline DWORD integrityRid(HANDLE) { return 0; }
inline bool tokenElevated(HANDLE) { return false; }
}
