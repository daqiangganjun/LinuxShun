#pragma once
#include "WindowDecor.h"
#include "SavedFile.h"
#include "DiagnosticLog.h"
#include "CaptureApp.h"
#include "CaptureEditor.h"
#include "UiFont.h"
#include <QLocalServer>
#include <QLockFile>
#include <QTimer>
#include <QDir>
#include <QStyleHints>
#include <QGuiApplication>
#include "SystemTheme.h"

namespace ws::pluginwindow {
#include "appearance.inc"
}

namespace ws::capture {
QString publishPng(const QImage&, QDir, const QString& nameFormat, const QString& sourceApp, QString& path);
}

namespace ws::captureplugin {
constexpr int ERROR_INVALID_PARAMETER = 87;
void playShutter();
void registerCaptureTypes();
void configureWindowHooks(capture::CaptureEditor::Hooks&);
void removeHandoff(const QString&, const QString&);
QString nextTransfer(const QString&, quint64);
class DesktopRuntime : public QObject {
public:
    std::optional<int> prepare(int& argc, char** argv);
    bool standalone() const { return local; }
    std::optional<QJsonObject> initialize() const;
    QString profile(const QJsonObject& params);
    std::optional<int> claim(const QString& folder);
    void attach(CaptureApp& app);
private:
    bool local = false;
    QStringList args;
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<QLocalServer> server;
};
}
