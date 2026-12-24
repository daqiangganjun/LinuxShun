#pragma once
#include <QLocalServer>
#include <QCommandLineParser>
#include <QProcess>
#include <QLockFile>
#include <memory>
#include <optional>

int linuxPreviewMain(int, char**);
namespace ws {
void addDesktopOptions(QCommandLineParser&);
std::optional<QString> desktopCommand(const QCommandLineParser&);
int watchCompositor(int, char**);
bool previewRequested(int, char**);
void prepareGraphics(int, char**);
class Instance {
public:
    std::optional<int> acquire(QString profile, bool quit, bool toggle, bool settings, const QString& at, const QString& query, bool background, bool capture);
    void release();
private:
    std::unique_ptr<QLockFile> lock;
    QLocalServer server;
    QProcess* watcher = nullptr;
};
}
