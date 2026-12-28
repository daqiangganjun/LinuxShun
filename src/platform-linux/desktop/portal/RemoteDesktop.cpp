#include "RemoteDesktop.h"

#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFile>
#include <QSaveFile>
#include <QUuid>

#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::portal {
namespace {
const QString root = u"/org/freedesktop/portal/desktop"_s;
const QString remote = u"org.freedesktop.portal.RemoteDesktop"_s;
const QString request = u"org.freedesktop.portal.Request"_s;
const QString sessionInterface = u"org.freedesktop.portal.Session"_s;
QString handle() { return u"linuxshun_"_s + QUuid::createUuid().toString(QUuid::Id128); }
}

bool safeToken(const QString& path)
{
    struct stat st{};
    if (lstat(QFile::encodeName(path), &st)) return errno == ENOENT;
    return S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_uid == getuid() && !(st.st_mode & 0077);
}
void forgetToken(const QString& path)
{
    if (safeToken(path)) QFile::remove(path);
}

RemoteDesktop::RemoteDesktop(QObject* parent, QString service, QString tokenPath, Device device, int callTimeout)
    : QObject(parent), m_service(std::move(service)), m_token(std::move(tokenPath)), m_device(device), m_timeout(callTimeout)
{
}
RemoteDesktop::~RemoteDesktop() { close(); }
void RemoteDesktop::close()
{
    cancelRequest();
    if (m_session.isEmpty()) return;
    m_bus.disconnect(m_service, m_session, sessionInterface, u"Closed"_s, this, SLOT(sessionClosed()));
    m_bus.send(QDBusMessage::createMethodCall(m_service, m_session, sessionInterface, u"Close"_s));
    m_session.clear();
}
void RemoteDesktop::start() { ask(u"CreateSession"_s, {{u"session_handle_token"_s, handle()}}); }
void RemoteDesktop::cancelRequest()
{
    if (m_request.isEmpty()) return;
    m_bus.disconnect(m_service, m_request, request, u"Response"_s, this, SLOT(response(uint,QVariantMap)));
    m_bus.send(QDBusMessage::createMethodCall(m_service, m_request, request, u"Close"_s));
    m_request.clear();
}
void RemoteDesktop::ask(const QString& step, QVariantMap options)
{
    m_method = step;
    const auto id = handle();
    options.insert(u"handle_token"_s, id);
    m_request = root + u"/request/"_s + m_bus.baseService().mid(1).replace(u'.', u'_') + u'/' + id;
    if (!m_bus.connect(m_service, m_request, request, u"Response"_s, this, SLOT(response(uint,QVariantMap)))) {
        emit failed(u"subscribe"_s);
        return;
    }
    auto call = QDBusMessage::createMethodCall(m_service, root, remote, step);
    if (!m_session.isEmpty()) call << QVariant::fromValue(QDBusObjectPath(m_session));
    if (step == u"Start") call << QString();
    call << options;
    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, m_timeout), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, expected = m_request, step] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (m_request == expected && (reply.isError() || reply.value().path() != expected)) emit failed(step);
    });
}
void RemoteDesktop::sessionClosed() { if (!m_session.isEmpty()) emit closed(); }
void RemoteDesktop::response(uint status, const QVariantMap& values)
{
    m_bus.disconnect(m_service, m_request, request, u"Response"_s, this, SLOT(response(uint,QVariantMap)));
    m_request.clear();
    if (status) {
        emit failed(m_method);
    } else if (m_method == u"CreateSession") {
        m_session = values.value(u"session_handle"_s).toString();
        if (!m_session.startsWith(root + u"/session/"_s)) {
            m_session.clear();
            emit failed(u"session handle"_s);
            return;
        }
        m_bus.connect(m_service, m_session, sessionInterface, u"Closed"_s, this, SLOT(sessionClosed()));
        QVariantMap options {{u"types"_s, unsigned(m_device)}, {u"persist_mode"_s, 2u}};
        QFile token(m_token);
        if (safeToken(m_token) && token.open(QIODevice::ReadOnly) && token.size() <= 4096)
            options.insert(u"restore_token"_s, QString::fromUtf8(token.readAll()));
        ask(u"SelectDevices"_s, options);
    } else if (m_method == u"SelectDevices") {
        ask(u"Start"_s, {});
    } else {
        if ((values.value(u"devices"_s).toUInt() & m_device) != unsigned(m_device)) {
            emit failed(u"keyboard denied"_s);
            return;
        }
        bool saved = true;
        const auto bytes = values.value(u"restore_token"_s).toString().toUtf8();
        if (!bytes.isEmpty() && bytes.size() <= 4096) {
            QSaveFile token(m_token);
            saved = safeToken(m_token) && token.open(QIODevice::WriteOnly)
                && token.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
                && token.write(bytes) == bytes.size() && token.commit();
        } else {
            forgetToken(m_token);
        }
        emit granted(saved);
    }
}
}
