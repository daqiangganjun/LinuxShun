#pragma once
#include <QString>

#include <functional>

namespace ws::net {
// 把服务器上的一个文件下载到本机的私有目录。副本只读，免得改了以为写回了服务器。
struct Copy {
    QString path; // 空为失败
    unsigned long error = 0;
    bool tooLarge = false;
    bool folder = false;
};
void setCopyFolder(const QString& folder); // 启动时设置，并清掉上次留下的副本
Copy fetch(const QString& remote, qint64 most, const std::function<bool()>& cancelled);
}
