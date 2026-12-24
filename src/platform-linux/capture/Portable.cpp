#include "CaptureTools.h"
#include "Geometry.h"
#include "platform/IniStore.h"
#include <QDir>
#include <QThreadPool>
#include <map>

namespace ws::ini {
namespace {
QThreadPool& writer()
{
    static QThreadPool pool;
    static const bool configured = [] { pool.setMaxThreadCount(1); return true; }();
    return pool;
}
}

void write(const QString& path, std::function<void(QSettings&)> change, std::function<void(QSettings::Status)> done)
{
    writer().start([path, change = std::move(change), done = std::move(done)] {
        auto status = QSettings::AccessError;
        try {
            QSettings ini(path, QSettings::IniFormat);
            if (ini.status() == QSettings::NoError) {
                change(ini);
                ini.sync();
                status = ini.status();
            }
            if (done)
                done(status);
        } catch (...) {
            qWarning("Settings writer failed");
        }
        if (status != QSettings::NoError)
            qWarning("Capture settings not written (%d)", int(status));
    });
}

bool flush(std::chrono::milliseconds wait) { return writer().waitForDone(int(wait.count())); }
bool flush(const QString&, std::chrono::milliseconds wait) { return flush(wait); }

Store::Store(QString file) : m_file(std::move(file)) {}
Store& Store::of(const QString& file)
{
    static QMutex mutex;
    static std::map<QString, std::unique_ptr<Store>> stores;
    QMutexLocker lock(&mutex);
    auto& store = stores[QDir::cleanPath(file)];
    if (!store)
        store.reset(new Store(file));
    return *store;
}
void Store::setValue(const QString& key, const QVariant& value)
{
    write(m_file, [key, value](QSettings& settings) { settings.setValue(key, value); });
}
QVariant Store::value(const QString& key, const QVariant& fallback) const
{
    return QSettings(m_file, QSettings::IniFormat).value(key, fallback);
}
}
namespace ws::capture {
#include "captureTools.inc"
}
