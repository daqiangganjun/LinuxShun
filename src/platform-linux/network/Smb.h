#pragma once
#include "RemoteFs.h"
#include <QString>
namespace ws::net {
// SMB 由 WinShunSmb 进程访问，每个连接一个。helper 为空时用主程序旁边的那个。
std::shared_ptr<Transport> makeSmb(const QString& helper = {}, const char* library = "libsmbclient.so.0");
}
