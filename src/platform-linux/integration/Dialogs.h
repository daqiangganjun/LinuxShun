#pragma once
#include "DialogWin.h"
#include "platform/FileDialog.h"
#include <QByteArray>
#include <QStringList>

namespace ws::integration {

// 对话框旁的搜索条只认句柄，这里记下每个句柄背后的对话框。
struct DialogInfo {
    QByteArray uuid;
    filedialog::Kind kind = filedialog::Kind::Open;
    QString folder;
    QString program;
    QRect frame;
};

HWND rememberDialog(const DialogInfo& info);
void moveDialog(HWND dialog, const QRect& frame);
void forgetDialog(HWND dialog);
std::optional<DialogInfo> dialogInfo(HWND dialog);
void setDialogReturn(void (*activate)(const QByteArray& uuid));
void setOpenFolders(const QStringList& folders);
}
