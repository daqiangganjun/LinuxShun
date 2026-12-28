#include "InputBroker.h"
#include "desktop/Select.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QSettings>
#include <linux/input-event-codes.h>

#include <algorithm>

using namespace Qt::StringLiterals;
namespace ws::input {
namespace {
constexpr int kLeaseMs = 250; // 一串指针移动期间不让别人插入
const QString kTokenFile = u"/input-token"_s;
// 改为统一授权之前各处自己存的凭据。
const QString kLegacy[] {u"/paste.restore"_s, u"/plugins/linuxshun.gestures.data/gestures.restore"_s,
    u"/plugins/linuxshun.gestures.data/pointer.restore"_s, u"/plugins/linuxshun.capture.data/scroll-input-token"_s};
}

InputBroker::InputBroker(desktop::InputInjector& device, desktop::Session& session, QString folder, QObject* parent)
    : QObject(parent), m_device(device), m_session(session), m_folder(std::move(folder))
{
    connect(&m_device, &desktop::Backend::supportChanged, this, &InputBroker::update);
    connect(&m_device, &desktop::InputInjector::failed, this, [this](const QString&, const QString& problem, bool retrying) {
        releaseAll();
        m_note = problem;
        // 正在自动重连时不算结束；用户自己拒绝授权窗口也不算。
        if (!retrying && m_granted) {
            m_granted = false;
            m_lost = true;
            m_note = tr("模拟键鼠的授权已被结束，自动粘贴、手势按键和鼠标动作、长截图自动滚动已停用。点“授权”恢复。");
            emit lost(m_note);
        }
        emit changed();
    });
    connect(&m_session, &desktop::Session::lockedChanged, this, [this](bool on) {
        if (on) releaseAll();
        emit changed();
    });
    connect(&m_session, &desktop::Session::activeChanged, this, [this](bool on) {
        if (!on) releaseAll();
        emit changed();
    });
    connect(&m_session, &desktop::Session::deactivated, this, &InputBroker::releaseAll);
    m_hold.setSingleShot(true);
    m_hold.setInterval(3000);
    connect(&m_hold, &QTimer::timeout, this, [this] {
        qWarning("Input button held too long, releasing");
        releaseAll();
    });
    m_notify.setSingleShot(true);
    m_notify.setInterval(1000);
    connect(&m_notify, &QTimer::timeout, this, &InputBroker::changed);
}

InputBroker::~InputBroker()
{
    releaseAll();
    for (auto& [id, client] : m_clients) logUse(id, client);
}

bool InputBroker::locked() const { return m_session.locked() || !m_session.active(); }
bool InputBroker::busy() const { return m_device.busy(); }

QString InputBroker::state() const
{
    const auto support = m_device.support();
    if (support.state == desktop::State::Unsupported) return u"unsupported"_s;
    if (locked()) return u"locked"_s;
    if (support.state == desktop::State::Ready) return u"connected"_s;
    if (m_device.busy()) return u"asking"_s;
    return m_lost ? u"lost"_s : u"off"_s;
}

QString InputBroker::reason() const
{
    const auto current = state();
    if (current == u"unsupported") return m_device.support().reason;
    if (current == u"locked") return tr("屏幕已锁定或会话不在前台，暂不模拟键鼠。");
    if (current == u"connected") return tr("已授权，可以模拟键盘和鼠标。");
    if (current == u"asking") return tr("等待你在系统的授权窗口里点允许。");
    return m_note.isEmpty() ? tr("还没有授权模拟键鼠。") : m_note;
}

void InputBroker::update()
{
    if (m_device.support().state == desktop::State::Ready) {
        m_granted = true;
        m_lost = false;
        m_note.clear();
        forgetLegacy();
    }
    emit changed();
}

void InputBroker::connectInput()
{
    if (m_device.support().state == desktop::State::Unsupported || m_device.busy()
        || m_device.support().state == desktop::State::Ready) return;
    m_note.clear();
    m_lost = false;
    m_device.enable(true);
    emit changed();
}

void InputBroker::disconnectInput()
{
    releaseAll();
    m_granted = m_lost = false;
    m_note.clear();
    m_device.enable(false);
    forgetLegacy();
    emit changed();
}

void InputBroker::restore()
{
    if (QFile::exists(m_folder + kTokenFile)) {
        m_granted = true; // 恢复不成也要告诉用户
        m_device.enable(true);
    } else if (legacy()) {
        m_lost = true;
        m_note = tr("模拟键鼠改为统一授权一次。点“授权”后，自动粘贴和手势动作恢复使用。");
        // 旧凭据要到新授权成功才清除，提示只给一次。
        QSettings state(m_folder + u"/input.ini"_s, QSettings::IniFormat);
        if (!state.value(u"MigrationTold"_s).toBool()) {
            state.setValue(u"MigrationTold"_s, true);
            emit lost(m_note);
        }
    }
    emit changed();
}

bool InputBroker::legacy() const
{
    return std::ranges::any_of(kLegacy, [this](const QString& file) { return QFile::exists(m_folder + file); });
}

void InputBroker::forgetLegacy()
{
    for (const auto& file : kLegacy)
        if (QFile::exists(m_folder + file) && !QFile::remove(m_folder + file)) qWarning("Cannot remove an old input token");
}

void InputBroker::attach(const QString& id, const QString& name, quint32 pid, Policy policy)
{
    auto& client = m_clients[id];
    client.name = name;
    client.pid = pid;
    client.policy = std::move(policy);
    client.halted = client.asked = false;
    client.tokens = kBurst;
    emit changed();
}

void InputBroker::detach(const QString& id)
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end()) return;
    release(id);
    logUse(id, found->second);
    m_clients.erase(found);
    emit changed();
}

bool InputBroker::allowed(const QString& id) const
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end() || !found->second.policy.access) return false;
    const auto access = found->second.policy.access();
    return access.keyboard || access.pointer;
}

bool InputBroker::ready(const QString& id) const { return allowed(id) && state() == u"connected"; }

void InputBroker::setAllowed(const QString& id, bool on)
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end() || !found->second.policy.allow) return;
    if (!on) release(id);
    found->second.policy.allow(on);
    emit changed();
}

QVariantList InputBroker::clients() const
{
    QVariantList rows;
    for (const auto& [id, client] : m_clients) {
        const auto access = client.policy.access ? client.policy.access() : Access {};
        const bool allowed = access.keyboard || access.pointer;
        const auto shown = allowed ? access : client.policy.kinds;
        rows.append(QVariantMap {{u"id"_s, id}, {u"name"_s, client.name}, {u"pid"_s, client.pid},
            {u"official"_s, client.policy.official}, {u"keyboard"_s, shown.keyboard}, {u"pointer"_s, shown.pointer}, {u"allowed"_s, allowed},
            {u"active"_s, m_owner == id && (m_button || (m_lease.isValid() && m_lease.elapsed() < kLeaseMs))},
            {u"lastUsed"_s, client.lastUsed}});
    }
    return rows;
}

void InputBroker::release(const QString& id)
{
    if (m_owner != id) return;
    if (m_button) m_device.click(int(std::exchange(m_button, 0)), false, 0);
    m_hold.stop();
    m_owner.clear();
}

void InputBroker::releaseAll()
{
    if (!m_owner.isEmpty()) release(QString(m_owner));
}

void InputBroker::touched()
{
    if (!m_notify.isActive()) m_notify.start();
}

void InputBroker::logUse(const QString& id, Client& client)
{
    if (!client.keys && !client.pointer && !client.refused) return;
    qInfo("Input client %s: %d keyboard, %d pointer, %d refused", qPrintable(id), client.keys, client.pointer, client.refused);
    client.keys = client.pointer = client.refused = 0;
}

QString InputBroker::perform(const QString& id, const QList<unsigned>& keys)
{
    QJsonArray codes;
    for (const auto key : keys) codes.append(int(key));
    return perform(id, {{u"op"_s, u"keys"_s}, {u"keys"_s, codes}});
}

QList<QList<unsigned>> InputBroker::strokes(const QString& text) { return locked() ? QList<QList<unsigned>> {} : m_device.strokes(text); }

QString InputBroker::perform(const QString& id, const QJsonObject& arguments, QJsonObject* data)
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end()) return u"unknown-client"_s;
    auto& client = found->second;
    const auto op = arguments.value(u"op"_s).toString();
    const auto access = client.policy.access ? client.policy.access() : Access {};
    const auto report = [&](const QString& code) {
        // 只回授权状态，不带键盘布局和任何按键。
        if (data) *data = {{u"state"_s, state()}, {u"reason"_s, reason()}, {u"keyboard"_s, access.keyboard}, {u"pointer"_s, access.pointer}};
        return code;
    };
    if (op == u"state") return report({});
    if (op == u"show") {
        if (!client.policy.official) return report(u"not-allowed"_s);
        emit showRequested();
        return report({});
    }
    if (op == u"release") {
        release(id);
        return report({});
    }
    if (op == u"halt") { // 使用者的紧急停用
        client.halted = arguments.value(u"on"_s).toBool(true);
        if (client.halted) release(id);
        return report({});
    }
    const auto refuse = [&](const QString& code) {
        if (!client.refused++) qWarning("Input request from %s refused: %s", qPrintable(id), qPrintable(code));
        return report(code);
    };
    if (op == u"connect") {
        if (client.policy.consent) client.policy.consent();
        if (!allowed(id)) return refuse(u"not-allowed"_s);
        // 授权窗口只能因用户操作出现，插件反复请求时不跟着反复弹。
        if (!client.policy.official && std::exchange(client.asked, true)) return report({});
        if (m_told.isValid() && m_told.elapsed() < m_askInterval) return report({});
        m_told.start();
        connectInput();
        return report({});
    }

    unsigned button = 0;
    int dx = 0, dy = 0, ticks = 0;
    QList<unsigned> keys;
    bool pointer = true, down = false, sideways = false;
    const auto whole = [&](const QString& name, int limit, int& out) {
        const auto value = arguments.value(name);
        const double number = value.toDouble(limit + 1.0);
        if (!value.isDouble() || std::abs(number) > limit || number != int(number)) return false;
        out = int(number);
        return true;
    };
    if (op == u"keys") {
        pointer = false;
        const auto list = arguments.value(u"keys"_s).toArray();
        if (list.isEmpty() || list.size() > kChordKeys) return refuse(u"bad-request"_s);
        for (const auto& value : list) {
            const int code = value.toInt(-1);
            if (code < 1 || code > 255 || keys.contains(unsigned(code))) return refuse(u"bad-request"_s);
            keys.append(unsigned(code));
        }
    } else if (op == u"move") {
        if (!whole(u"dx"_s, kMoveLimit, dx) || !whole(u"dy"_s, kMoveLimit, dy)) return refuse(u"bad-request"_s);
    } else if (op == u"button") {
        const int code = arguments.value(u"button"_s).toInt();
        if (code < BTN_LEFT || code > BTN_EXTRA || !arguments.value(u"down"_s).isBool()) return refuse(u"bad-request"_s);
        button = unsigned(code);
        down = arguments.value(u"down"_s).toBool();
    } else if (op == u"wheel") {
        if (!whole(u"ticks"_s, kWheelLimit, ticks) || !ticks) return refuse(u"bad-request"_s);
        sideways = arguments.value(u"horizontal"_s).toBool();
    } else {
        return refuse(u"bad-request"_s);
    }

    // 松开自己按着的键任何时候都放行。
    if (op == u"button" && !down) {
        if (m_owner != id || m_button != button) return refuse(u"not-held"_s);
        release(id);
        m_owner = id;
        m_lease.start();
        return report({});
    }
    if (client.halted) return refuse(u"halted"_s);
    if (pointer ? !access.pointer : !access.keyboard) return refuse(u"not-allowed"_s);
    if (locked()) return refuse(u"locked"_s);
    if (state() != u"connected") return refuse(u"not-connected"_s);
    if (!m_owner.isEmpty() && m_owner != id && (m_button || (m_lease.isValid() && m_lease.elapsed() < kLeaseMs)))
        return refuse(u"occupied"_s);
    if (!client.refill.isValid()) client.refill.start();
    else client.tokens = std::min<double>(kBurst, client.tokens + client.refill.restart() * kPerSecond / 1000.0);
    if (client.tokens < 1) return refuse(u"rate-limited"_s);
    client.tokens -= 1;

    bool sent = false;
    if (op == u"keys") sent = m_device.send(keys);
    else if (op == u"move") sent = m_device.move(dx, dy);
    else if (op == u"button") sent = !m_button && m_device.click(int(button), true, 0);
    else sent = sideways ? m_device.scrollSideways(ticks) : m_device.click(0, false, ticks);
    if (!sent) return refuse(u"failed"_s);
    // 组合键发完即松开，不占用。
    if (pointer) {
        m_owner = id;
        m_lease.start();
        if (op == u"button") {
            m_button = button;
            m_hold.start();
        }
    }
    if (!client.lastUsed.isValid()) qInfo("Input client %s started using input", qPrintable(id));
    client.lastUsed = QDateTime::currentDateTime();
    ++(pointer ? client.pointer : client.keys);
    touched();
    return report({});
}

InputBroker& broker(const QString& folder)
{
    static QPointer<InputBroker> instance;
    if (!instance) {
        qApp->setProperty("inputTokenFolder", folder);
        instance = new InputBroker(desktop::get<desktop::InputInjector>(), desktop::get<desktop::Session>(), folder, qApp);
    }
    return *instance;
}
}
