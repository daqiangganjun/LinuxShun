#pragma once

#include "../SettingsEditor.h"
#include "Win32Util.h"
#include <QFileSystemWatcher>
#include <QWinEventNotifier>

namespace ws {

// 任务栏固定项或搜索框设置变化后刷新设置窗口。
struct SettingsEditor::TaskbarWatch {
    QFileSystemWatcher pinned; // a shortcut there per program pinned to the taskbar
    win32::UniqueKey searchKey; // SearchboxTaskbarMode's
    win32::UniqueHandle searchChanged;
    std::unique_ptr<QWinEventNotifier> notifier;

    bool arm() // once per change
    {
        return searchKey.get() && searchChanged.valid()
            && ::RegNotifyChangeKeyValue(searchKey.get(), FALSE, REG_NOTIFY_CHANGE_LAST_SET, searchChanged.get(), TRUE)
            == ERROR_SUCCESS;
    }
};

} // namespace ws
