#pragma once
#include <QByteArray>
#include <QProcessEnvironment>
#include <QStringList>
#include <functional>

typedef struct _GAppLaunchContext GAppLaunchContext;

// 用已链接的 GIO 打开文件、链接和桌面应用，不调用 xdg-open、gio 等外部命令。
namespace ws::opening {
extern const char* const privateKeys[]; // 不传给用户程序的环境变量，以空指针结尾
GAppLaunchContext* launchContext(); // 用完 g_object_unref
QProcessEnvironment cleanEnvironment(); // 当前环境去掉 privateKeys
QByteArray fileUri(const QByteArray& path); // 绝对路径，原始字节
bool openUri(const QByteArray& uri); // 会短暂阻塞；回收站用 trash:///
bool launchEntry(const QByteArray& desktopFile);
// QDesktopServices 的网页、邮件和文件链接也走这里。failed 在界面线程回调。
void handleLinks(std::function<void()> failed = {});
}
