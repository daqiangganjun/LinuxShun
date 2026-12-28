#pragma once
#include <QByteArray>
#include <QString>
#include <functional>

// 打开本机文件。程序文件（ELF 程序、AppImage）通常没有默认程序，有运行权限时直接启动。
// 脚本按默认程序打开，不自动执行。
namespace ws::opening {
enum class Issue {
    None,
    Missing,           // 文件不存在
    NoHandler,         // 没有能打开它的程序
    NeedsPermission,   // 程序文件缺运行权限，经用户同意后调 allowProgram
    NotOwner,          // 缺运行权限，且文件属于别的用户
    NoExecMount,       // 所在分区禁止运行程序
    CannotSetPermission,
    WrongArchitecture, // detail：文件的架构
    MissingLoader,     // detail：缺少的加载器
    CannotStart,       // detail：系统错误
    NoFuse,
    MissingLibrary,    // detail：库名
    ExitedEarly,       // detail：退出码或信号
};
struct Outcome {
    Issue issue = Issue::None;
    QString detail;
    explicit operator bool() const { return issue == Issue::None; }
};
bool isProgram(const QByteArray& path); // 只看文件头
// failed 只在程序启动后很快异常退出时调用，在后台线程。
Outcome openFile(const QByteArray& path, std::function<void(const Outcome&)> failed = {});
Outcome allowProgram(const QByteArray& path); // 给属主加运行权限
QString explain(const Outcome& outcome, const QString& name); // 给用户看的原因和办法
}
