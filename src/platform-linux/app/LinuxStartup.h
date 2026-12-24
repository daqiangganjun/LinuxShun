#pragma once
#include <QLocalServer>
#include <QLockFile>
#include <memory>
#include <optional>

int linuxPreviewMain(int, char**);
namespace ws {
bool previewRequested(int, char**);
void prepareGraphics(int, char**);
class Instance {
public:
    std::optional<int> acquire(QString profile, bool quit, bool toggle, bool settings, const QString& at, const QString& query, bool background);
    void release();
private:
    std::unique_ptr<QLockFile> lock;
    QLocalServer server;
};
}
