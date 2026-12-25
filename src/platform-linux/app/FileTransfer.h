#pragma once
#include <QByteArrayList>
#include <QString>
#include <functional>

typedef struct _GCancellable GCancellable;

namespace ws::filetransfer {
enum class Code { Done, Cancelled, Missing, Exists, Inside, Denied, ReadOnly, NoSpace, NoLinks, Special, Mounted, Busy, Changed, Kept, Failed };
struct Request {
    QByteArrayList sources; // 绝对路径，按文件系统的原始字节
    QByteArray folder;
    bool move = false;
    GCancellable* cancel = nullptr;
    std::function<void(int percent)> progress; // 在工作线程调用，每 0.5 秒至多一次
};
struct Result {
    Code code = Code::Done;
    QByteArray name; // 出错的那一项
    qsizetype finished = 0, count = 0;
    explicit operator bool() const { return code == Code::Done; }
    QString text() const; // 界面直接显示，成功时为空
};
// 会阻塞，在工作线程调用。不覆盖已有文件；没做完的那一项不留半成品，源文件保持原样。
Result run(const Request& request);
}
