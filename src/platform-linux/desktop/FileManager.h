#pragma once
#include "WindowList.h"

#include <QStringList>

#include <optional>

namespace ws::desktop {

struct MenuEntry {
    QString id, title, icon;
    QStringList command; // 选中的路径追加在末尾
    QStringList mimeTypes;
    QString english; // 英文界面下的标题
    int maxItems = 1;
};

// 文件管理器的菜单与状态。按装了哪个文件管理器选，不看桌面。
struct FileManager : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "files";
    static std::vector<Candidate<FileManager>> candidates();
    static std::unique_ptr<FileManager> none(Support why);
    virtual bool syncMenus(const QList<MenuEntry>& entries) = 0; // 只增删带本程序标记的文件
    virtual bool owns(const WindowInfo& window) const = 0;
    virtual std::optional<bool> showHidden(std::optional<bool> change = {}) = 0;
};

}
