#pragma once
#include "Dialogs.h"
#include "Settings.h"
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <functional>
#include <memory>

class QQmlEngine;

namespace ws {
class AppCatalog;
class DialogBar;
class Favorites;
class History;
class IndexService;
class SearchEngine;
class SystemCatalog;

namespace integration {

struct DialogContext {
    Settings* settings;
    IndexService* index;
    AppCatalog* apps;
    SystemCatalog* places;
    History* history;
    Favorites* favorites;
    std::function<QQmlEngine*()> engine;
    std::function<void(const std::function<void(Settings&)>&)> change; // 写回设置并生效
    std::function<void()> openSettings;
    std::function<void()> historyRecorded;
};

// 上游 App 里对话框搜索条的那部分接线（AppDialogs.cpp），以及它的 layer-shell 键盘交接。
class DialogHost final : public QObject {
public:
    using Mover = std::function<void(HWND,const QString&,filedialog::Destination)>;
    DialogHost(DialogContext context,Mover mover,QObject* parent);
    ~DialogHost() override;

    void apply(); // 按设置建立或撤掉搜索条
    void show(HWND dialog);
    void hide();
    void moved();
    void refresh();
    void origin(HWND dialog,const QString& from);
    void copyPath(HWND dialog,const QString& path);
    bool holds() const; // 键盘在搜索条或它的菜单上
    bool toggle();
    void release(); // 交出键盘，回到对话框之前
    void shutdown();

private:
    bool createWindow();
    bool eventFilter(QObject* watched,QEvent* event) override;
    void acquire();
    DialogContext m_context;
    Mover m_mover;
    std::unique_ptr<SearchEngine> m_engine;
    std::unique_ptr<DialogBar> m_bar;
    QPointer<QQuickWindow> m_window;
    QTimer m_acquiring;
    HWND m_dialog = nullptr;
};
}
}
