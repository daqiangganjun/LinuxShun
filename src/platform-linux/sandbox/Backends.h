#pragma once
// 插件的运行方式。以后接 Wine 时在表里加一项，由它接管 exe 与 PowerShell。
#include "Manifest.h"
#include "Sandbox.h"
#include <optional>

namespace ws::plugin::sandbox {

enum class Support { Declarative, Try, Unsupported };

struct Backend {
    const char* name;
    bool (*handles)(Program program, QStringView file);
    Support support;
    // 把清单里的 runtime 变成沙箱内的命令，并补上它需要的只读目录。
    bool (*prepare)(const Runtime& runtime, const QString& dir, Policy& policy, Command& command, QString* error);
};

const Backend* backendFor(Program program, QStringView file);
// file：清单或插件库写的程序名，未知时留空。
Support supportOf(const std::optional<Program>& program, QStringView file = {});
// 不能装进来的原因，空表示可以。随包插件的标识不给下载的包用。
QString refusal(const Manifest& manifest);
// 从 stderr 末尾认出常见的启动失败。final 表示再试也没用。
QString explain(const QStringList& stderrTail, bool* final = nullptr);
// 启用前扫一遍 Python 源码，列出用到的 Windows 专用接口。只读文本，不执行。
QStringList windowsTraces(const QString& dir);

}
