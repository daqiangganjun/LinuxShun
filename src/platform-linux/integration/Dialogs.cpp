#include "Dialogs.h"
#include "platform/FileManagers.h"
#include "platform/Integrity.h"
#include "RecentFolders.h"
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMutex>

using namespace Qt::StringLiterals;
namespace ws::integration {
namespace {
// 搜索条在自己的工作线程里查询打开的文件夹和对话框状态。
QMutex mutex;
QHash<HWND,DialogInfo> dialogs;
QStringList folders;
quintptr next = 0;
void (*activation)(const QByteArray&) = nullptr;
}

HWND rememberDialog(const DialogInfo& info)
{
    QMutexLocker lock(&mutex);
    for (auto it=dialogs.begin(); it!=dialogs.end(); ++it)
        if (it->uuid==info.uuid) { *it=info; return it.key(); }
    const auto handle=reinterpret_cast<HWND>(++next);
    dialogs.insert(handle,info);
    return handle;
}
void moveDialog(HWND dialog,const QRect& frame)
{
    QMutexLocker lock(&mutex);
    if (const auto it=dialogs.find(dialog); it!=dialogs.end()) it->frame=frame;
}
void forgetDialog(HWND dialog)
{
    QMutexLocker lock(&mutex);
    dialogs.remove(dialog);
}
std::optional<DialogInfo> dialogInfo(HWND dialog)
{
    QMutexLocker lock(&mutex);
    if (const auto it=dialogs.constFind(dialog); it!=dialogs.cend()) return *it;
    return {};
}
void setDialogReturn(void (*activate)(const QByteArray&)) { activation=activate; }
void setOpenFolders(const QStringList& list)
{
    QMutexLocker lock(&mutex);
    folders=list;
}
std::optional<QRect> dialogFrame(HWND dialog)
{
    const auto info=dialogInfo(dialog);
    if (!info || info->frame.isEmpty()) return {};
    return info->frame;
}
QString dialogProgram(HWND dialog) { return dialogInfo(dialog).value_or(DialogInfo{}).program; }
}

bool IsWindow(HWND dialog) { return ws::integration::dialogInfo(dialog).has_value(); }
bool IsWindowVisible(HWND dialog) { return IsWindow(dialog); }
bool IsIconic(HWND) { return false; } // 最小化的窗口不再是活动窗口，搜索条随之收起
bool IsZoomed(HWND) { return false; }
bool SetForegroundWindow(HWND dialog)
{
    const auto info=ws::integration::dialogInfo(dialog);
    if (!info || !ws::integration::activation) return false;
    ws::integration::activation(info->uuid);
    return true;
}
bool EqualRect(const RECT* a,const RECT* b)
{
    return a->left==b->left && a->top==b->top && a->right==b->right && a->bottom==b->bottom;
}

namespace ws::integrity {
bool higherThanOurs(HWND) { return false; } // 没有权限隔离一说
}

namespace ws::filedialog {
Kind kind(HWND dialog)
{
    const auto info=integration::dialogInfo(dialog);
    return info ? info->kind : Kind::None;
}
bool opensFiles(HWND,Kind kind) { return kind==Kind::Open; }
bool isTessoaPicker(HWND) { return false; }
bool byRule(HWND) { return false; }
std::wstring fileType(HWND) { return {}; }
std::wstring currentFolder(HWND dialog) { return integration::dialogInfo(dialog).value_or(integration::DialogInfo{}).folder.toStdWString(); }
}

namespace ws::filemanager {
std::vector<Folder> openFolders()
{
    QMutexLocker lock(&integration::mutex);
    std::vector<Folder> result;
    for (const auto& path : std::as_const(integration::folders)) result.push_back({path.toStdWString(),Kind::Explorer});
    return result;
}
}

namespace ws::recentfolders {
LocalDrives::LocalDrives() = default;
bool LocalDrives::contain(const QString& path) const { return path.startsWith(u'/'); }
Reader::Reader(QString shortcuts) : m_shortcuts(std::move(shortcuts)) {}
void Reader::recheck() {}
// 只有自己的历史：打开过的文件夹，和打开过的文件所在的文件夹。
QStringList Reader::read(const QList<TimedPath>& history,int max,const ListFile& listFile,QStringList* files)
{
    auto sorted=history;
    std::ranges::stable_sort(sorted,std::greater{},&TimedPath::lastMs);
    QStringList folders;
    for (const auto& entry : sorted) {
        const QFileInfo info(entry.path);
        if (!entry.path.startsWith(u'/') || !info.exists()) continue;
        const auto folder=info.isDir() ? QDir::cleanPath(entry.path) : info.absolutePath();
        if (folders.size()<max && !folders.contains(folder)) folders.append(folder);
        if (files && !info.isDir() && files->size()<max && (!listFile || listFile(entry.path))) files->append(entry.path);
    }
    return folders;
}
}
