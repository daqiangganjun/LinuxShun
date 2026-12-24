#pragma once
#include <KGlobalAccel>
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/registry.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QPointer>
#include <QProcess>
#include <QDir>
#include <QTimer>
#include <linux/input-event-codes.h>

namespace {
class WindowChecks : public QObject {
    using Manager = KWayland::Client::PlasmaWindowManagement;
    using Window = KWayland::Client::PlasmaWindow;
    Manager* manager = nullptr;
    QProcess route;
    QString component;
    QString nextTitle;
    int switches = 0;
    bool measuring = false;
    QElapsedTimer elapsed;
    QTimer poll;

    void record(const char* name, qint64 value)
    {
        QFile file(qEnvironmentVariable("WORK") + QLatin1Char('/') + QString::fromLatin1(name));
        if (file.open(QIODevice::WriteOnly)) file.write(QByteArray::number(value));
    }
    void advance()
    {
        nextTitle = QStringLiteral("Ordinary %1").arg(switches%5);
        for (auto* window : manager->windows()) {
            if (window->title() != nextTitle) continue;
            if (window != manager->activeWindow()) window->requestActivate();
            return;
        }
        QTimer::singleShot(30,this,&WindowChecks::advance);
    }
    void active()
    {
        auto* window=manager->activeWindow();
        if (!window) return;
        if (!nextTitle.isEmpty() && window->title()==nextTitle) {
            nextTitle.clear();
            if (++switches==50) record("switches",switches);
            else QTimer::singleShot(155,this,&WindowChecks::advance);
        }
        if (!measuring) return;
        // KWin 可能在激活事件之后才送达父窗口，计时从激活开始。
        elapsed.start();
        qInfo() << "Active application" << window->appId() << "transient" << bool(window->parentWindow());
        poll.start();
    }
public:
    explicit WindowChecks(QObject* owner) : QObject(owner),component(qEnvironmentVariable("INTEGRATION_COMPONENT"))
    {
        if (component.isEmpty()) return;
        route.start(QCoreApplication::applicationDirPath()+QStringLiteral("/nested_input"),{QStringLiteral("integration-route")});
        auto* registry=new KWayland::Client::Registry(this);
        connect(registry,&KWayland::Client::Registry::plasmaWindowManagementAnnounced,this,[this,registry](quint32 id,quint32 version) {
            manager=registry->createPlasmaWindowManagement(id,version,registry);
            connect(manager,&Manager::activeWindowChanged,this,&WindowChecks::active);
        });
        registry->create(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
        registry->setup();
        poll.setInterval(3);
        connect(&poll,&QTimer::timeout,this,[this] {
            if (elapsed.elapsed()>2000) { poll.stop(); return; }
            if (KGlobalAccel::self()->globalShortcut(component,QStringLiteral("open82")).contains(QKeySequence(Qt::CTRL|Qt::Key_G))) {
                measuring=false;
                record("latency",elapsed.elapsed());
                poll.stop();
            }
        });
    }
    void key(int code,bool ctrl)
    {
        if (code==KEY_L && ctrl) route.write("l");
        else if (code==KEY_ENTER && !ctrl) route.write("r");
    }
    void start(const QString& operation)
    {
        if (operation==QStringLiteral("measure")) { measuring=true; return; }
        if (operation==QStringLiteral("switch")) {
            for (int i=0; i<5; ++i) {
                auto* window=new QLabel(QStringLiteral("Ordinary %1").arg(i));
                window->setWindowTitle(window->text());
                window->show();
            }
            QTimer::singleShot(250,this,&WindowChecks::advance);
            return;
        }
    }
};

// 选择器进程的界面线程可能忙于首次创建 KIO 视图，不能让它自己计时。
int chooser(bool save)
{
    QWidget parent;
    parent.setWindowTitle(QStringLiteral("KDE parent"));
    parent.show();
    QFileDialog dialog(&parent,QStringLiteral("KDE file chooser"),QDir::homePath()+QStringLiteral("/资料"));
    dialog.setAcceptMode(save ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    if (save) dialog.selectFile(QStringLiteral("demo.txt"));
    QObject::connect(&dialog,&QDialog::finished,qApp,&QApplication::quit);
    QTimer::singleShot(120,&dialog,[&dialog]{dialog.open();});
    return QApplication::exec();
}
}
