#include "Dav.h"
#include "Login.h"
#include "Unc.h"
#include "WebDav.h"

#include <QAuthenticator>
#include <QCoreApplication>
#include <QDateTime>
#include <QHttp1Configuration>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPointer>
#include <QSslError>
#include <QThread>
#include <QTimeZone>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>
#include <condition_variable>
#include <mutex>

namespace ws::net {
using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace {
constexpr int kStallMs = 60'000; // 多久收不到数据算超时，与 WebClient 相同
constexpr qsizetype kMaxListing = 256 << 20;
constexpr int kConnections = 16; // 索引首次读取的最大并发

bool latin(const Login& login)
{
    return std::ranges::all_of(login.user + login.password, [](QChar c) { return c.unicode() < 128; });
}

// 一次请求。由调用方和网络线程共享，调用方可随时放弃。
struct Exchange {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    std::atomic<bool> dropped {false};
    std::atomic<bool> stopped {false}; // sink 不要后面的内容
    int status = 0;
    QNetworkReply::NetworkError error = QNetworkReply::NoError;
    bool untrusted = false;
    bool asked = false; // 服务器要过账号
    bool signedIn = false; // 给过账号
    bool offersBasic = false;
    QByteArray body;
    QUrl redirect;
    std::function<bool(const QNetworkReply&)> head; // 网络线程里调用
    std::function<bool(QByteArrayView)> sink; // 同上。为空则存入 body
};
using Shared = std::shared_ptr<Exchange>;

// 所有请求共用一个网络线程和一个连接池。它从不阻塞，因此放弃请求和退出都不等服务器。
class Client {
public:
    static Client& instance()
    {
        static auto* const client = new Client;
        return *client;
    }

    void send(const Shared& exchange, const QNetworkRequest& request, const QByteArray& verb, const QByteArray& body)
    {
        QMetaObject::invokeMethod(m_context, [this, exchange, request, verb, body] {
            if (exchange->dropped || !m_manager) return;
            auto* const reply = m_manager->sendCustomRequest(request, verb, body);
            reply->setReadBufferSize(1 << 20);
            m_open.push_back({reply, exchange});
            const auto receive = [reply, exchange] {
                {
                    // 持锁调用：放弃等待的一方返回后，它的回调不再被使用。
                    std::lock_guard lock(exchange->mutex);
                    if (!exchange->dropped && exchange->head && !std::exchange(exchange->head, {})(*reply)) exchange->stopped = true;
                    while (!exchange->dropped && !exchange->stopped && reply->bytesAvailable()) {
                        const auto part = reply->read(1 << 20);
                        if (part.isEmpty()) break;
                        if (exchange->sink ? !exchange->sink(part) : exchange->body.size() + part.size() > kMaxListing) exchange->stopped = true;
                        else if (!exchange->sink) exchange->body += part;
                    }
                }
                if (exchange->stopped || exchange->dropped) reply->abort();
            };
            QObject::connect(reply, &QIODevice::readyRead, reply, [reply, receive] {
                // 重定向和错误的正文不交给调用方。
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (status >= 200 && status < 300) receive();
                else reply->skip(reply->bytesAvailable());
            });
            QObject::connect(reply, &QNetworkReply::sslErrors, reply, [exchange] { exchange->untrusted = true; });
            QObject::connect(reply, &QNetworkReply::finished, m_context, [this, reply, exchange, receive] {
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (!exchange->stopped && !exchange->dropped && reply->error() == QNetworkReply::NoError && status >= 200 && status < 300)
                    receive();
                std::erase_if(m_open, [&](const auto& open) { return open.first == reply; });
                {
                    std::lock_guard lock(exchange->mutex);
                    exchange->status = status;
                    exchange->error = reply->error();
                    exchange->offersBasic = reply->rawHeader("WWW-Authenticate").toLower().contains("basic");
                    exchange->redirect = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
                    exchange->done = true;
                }
                exchange->cv.notify_all();
                reply->deleteLater();
            });
        }, Qt::QueuedConnection);
    }

    // 等到结束或放弃。放弃后网络线程自行中止请求。
    bool wait(const Shared& exchange, const Cancelled& cancelled)
    {
        std::unique_lock lock(exchange->mutex);
        while (!exchange->cv.wait_for(lock, 50ms, [&] { return exchange->done; })) {
            if ((!cancelled || !cancelled()) && !m_stopping) continue;
            exchange->dropped = true;
            lock.unlock();
            QMetaObject::invokeMethod(m_context, [this, exchange] {
                for (const auto& [reply, owner] : std::vector(m_open))
                    if (owner == exchange && reply) reply->abort();
            }, Qt::QueuedConnection);
            return false;
        }
        return true;
    }

    void forget()
    {
        QMetaObject::invokeMethod(m_context, [this] { m_manager->clearAccessCache(); }, Qt::QueuedConnection);
    }

private:
    Client()
    {
        m_thread.setObjectName(u"WebDAV"_s);
        m_context = new QObject;
        m_context->moveToThread(&m_thread);
        m_thread.start();
        QMetaObject::invokeMethod(m_context, [this] {
            m_manager = new QNetworkAccessManager(m_context);
            m_manager->setProxy(QNetworkProxy::NoProxy); // 上游的在线探测也直接连接
            QObject::connect(m_manager, &QNetworkAccessManager::authenticationRequired, m_context,
                [this](QNetworkReply* reply, QAuthenticator* authenticator) {
                    const auto it = std::ranges::find_if(m_open, [&](const auto& open) { return open.first == reply; });
                    if (it == m_open.end() || std::exchange(it->second->asked, true)) return; // 已试过，密码不对
                    const auto host = webdav::uncFromUrl(reply->url().toString().toStdWString());
                    const auto known = login(unc::host(host));
                    if (known && !latin(*known)) return; // Qt 按 Latin-1 编码，见 perform()
                    if (known) {
                        authenticator->setUser(known->user);
                        authenticator->setPassword(known->password);
                        it->second->signedIn = true;
                    }
                });
        }, Qt::BlockingQueuedConnection);
        // 网络模块的全局对象在 QCoreApplication 之后销毁，线程要先停。
        qAddPostRoutine([] {
            auto& self = instance();
            self.m_stopping = true;
            QMetaObject::invokeMethod(self.m_context, [&self] {
                for (const auto& [reply, owner] : std::vector(self.m_open))
                    if (reply) reply->abort();
                delete std::exchange(self.m_manager, nullptr);
                QThread::currentThread()->quit();
            }, Qt::QueuedConnection);
            self.m_thread.wait(2000);
        });
    }

    QThread m_thread;
    QObject* m_context = nullptr;
    QNetworkAccessManager* m_manager = nullptr;
    std::vector<std::pair<QPointer<QNetworkReply>, Shared>> m_open; // 网络线程
    std::atomic<bool> m_stopping {false};
};

unsigned long failure(const Exchange& e)
{
    using Error = QNetworkReply::NetworkError;
    if (e.dropped) return ERROR_CANCELLED;
    if (e.untrusted) return kUntrusted;
    switch (e.status) {
    case 0: break;
    case 401: return e.signedIn ? ERROR_LOGON_FAILURE : ERROR_NOT_AUTHENTICATED;
    case 403: return ERROR_CANT_ACCESS_FILE;
    case 404: case 410: return ERROR_FILE_NOT_FOUND;
    case 405: case 501: return ERROR_BAD_NET_NAME; // 有服务器，但这里不是 WebDAV 文件夹
    case 423: return ERROR_SHARING_VIOLATION;
    case 429: case 502: case 503: case 504: return ERROR_NETWORK_BUSY;
    default:
        if (e.status >= 500) return ERROR_GEN_FAILURE;
        if (e.status >= 300) return ERROR_BAD_NET_NAME;
        if (e.error == Error::NoError) return 0;
    }
    switch (e.error) {
    case Error::NoError: return ERROR_GEN_FAILURE;
    case Error::ConnectionRefusedError: return ERROR_CONNECTION_REFUSED;
    case Error::HostNotFoundError: return ERROR_BAD_NETPATH;
    case Error::TimeoutError: case Error::OperationCanceledError: return ERROR_SEM_TIMEOUT;
    case Error::SslHandshakeFailedError: return kUntrusted;
    default: return ERROR_NETNAME_DELETED;
    }
}

QUrl urlOf(std::wstring_view path, bool folder)
{
    // 逐段编码，名字里的 "%"、"#"、"?" 都是普通字符。
    const auto host = webdav::parseHost(unc::host(unc::canonical(path)));
    if (!host) return {};
    QUrl url;
    url.setScheme(host->tls ? u"https"_s : u"http"_s);
    url.setHost(QString::fromStdWString(host->name));
    if (host->port != (host->tls ? 443 : 80)) url.setPort(host->port);
    auto rest = QString::fromStdWString(unc::canonical(path)).mid(2);
    rest.remove(0, rest.indexOf(u'\\'));
    if (const auto root = u"\\DavWWWRoot"_s; rest.startsWith(root, Qt::CaseInsensitive) && (rest.size() == root.size() || rest[root.size()] == u'\\'))
        rest.remove(0, root.size());
    QByteArray encoded;
    for (const auto& part : rest.split(u'\\', Qt::SkipEmptyParts)) encoded += '/' + QUrl::toPercentEncoding(part);
    if (folder || encoded.isEmpty()) encoded += '/';
    url.setPath(QString::fromLatin1(encoded), QUrl::TolerantMode);
    return url;
}

std::int64_t httpDate(QStringView text)
{
    // "Fri, 25 Dec 2026 00:33:48 GMT"，creationdate 则是 ISO 8601。
    QDateTime time;
    if (const auto words = text.trimmed().split(u' ', Qt::SkipEmptyParts); words.size() >= 5 && words[0].endsWith(u',')) {
        static constexpr QStringView months = u"JanFebMarAprMayJunJulAugSepOctNovDec";
        time = QDateTime(QDate(words[3].toInt(), int(months.indexOf(words[2]) / 3) + 1, words[1].toInt()),
            QTime::fromString(words[4].toString(), u"H:mm:ss"_s), QTimeZone::UTC);
    } else {
        time = QDateTime::fromString(text.trimmed().toString(), Qt::ISODate);
    }
    return time.isValid() ? (time.toSecsSinceEpoch() + 11644473600LL) * 10000000LL : 0;
}

struct Row {
    QString path; // 解码后的路径，不带末尾的斜杠
    Item item;
};

std::optional<std::vector<Row>> parse(const QByteArray& xml)
{
    std::vector<Row> rows;
    QXmlStreamReader reader(xml);
    bool dav = false;
    while (reader.readNextStartElement()) {
        if (reader.name() != u"multistatus") return {};
        dav = true;
        while (reader.readNextStartElement()) {
            if (reader.name() != u"response") { reader.skipCurrentElement(); continue; }
            Row row;
            bool usable = false;
            while (reader.readNextStartElement()) {
                if (reader.name() == u"href") {
                    const auto url = QUrl::fromEncoded(reader.readElementText().trimmed().toUtf8());
                    row.path = url.path(QUrl::FullyDecoded);
                    while (row.path.endsWith(u'/')) row.path.chop(1);
                    usable = url.isValid() && !row.path.contains(QChar::ReplacementCharacter);
                    continue;
                }
                if (reader.name() != u"propstat") { reader.skipCurrentElement(); continue; }
                Item found;
                bool good = true;
                while (reader.readNextStartElement()) {
                    if (reader.name() == u"status") { good = reader.readElementText().contains(u" 200"); continue; }
                    if (reader.name() != u"prop") { reader.skipCurrentElement(); continue; }
                    while (reader.readNextStartElement()) {
                        const auto name = reader.name().toString();
                        if (name == u"resourcetype") {
                            while (reader.readNextStartElement()) {
                                if (reader.name() == u"collection") found.attributes |= FILE_ATTRIBUTE_DIRECTORY;
                                reader.skipCurrentElement();
                            }
                            continue;
                        }
                        const auto value = reader.readElementText(QXmlStreamReader::SkipChildElements);
                        if (name == u"getcontentlength") found.size = value.trimmed().toULongLong();
                        else if (name == u"getlastmodified") found.written = httpDate(value);
                        else if (name == u"creationdate") found.created = httpDate(value);
                        else if (name == u"ishidden" && value.trimmed() == u"1") found.attributes |= FILE_ATTRIBUTE_HIDDEN;
                    }
                }
                if (!good) continue;
                row.item.attributes |= found.attributes;
                row.item.size = std::max(row.item.size, found.size);
                row.item.written = std::max(row.item.written, found.written);
                row.item.created = std::max(row.item.created, found.created);
            }
            if (!usable) continue;
            const auto name = row.path.mid(row.path.lastIndexOf(u'/') + 1);
            if (name.startsWith(u'.')) row.item.attributes |= FILE_ATTRIBUTE_HIDDEN;
            if (row.item.attributes & FILE_ATTRIBUTE_DIRECTORY) row.item.size = 0;
            row.item.name = name.toStdWString();
            rows.push_back(std::move(row));
        }
    }
    if (!dav || reader.hasError()) return {};
    return rows;
}

class Dav final : public Transport {
public:
    unsigned long list(const std::wstring& path, std::vector<Item>& items, const Cancelled& cancelled) override
    {
        std::vector<Row> rows;
        if (const auto error = properties(path, true, "1", rows, cancelled)) return error;
        // 文件夹自己也在结果里。服务器经反向代理改写路径时对不上请求的地址，此时它是最短的那个。
        auto own = urlOf(path, false).path(QUrl::FullyDecoded);
        while (own.endsWith(u'/')) own.chop(1);
        if (std::ranges::none_of(rows, [&](const Row& r) { return r.path == own; }) && !rows.empty())
            own = std::ranges::min_element(rows, {}, [](const Row& r) { return r.path.size(); })->path;
        for (auto& row : rows)
            if (row.path != own && !row.item.name.empty() && row.item.name.find_first_of(L"\\/") == std::wstring::npos)
                items.push_back(std::move(row.item));
        return 0;
    }

    unsigned long stat(const std::wstring& path, Item& item, const Cancelled& cancelled) override
    {
        std::vector<Row> rows;
        if (const auto error = properties(path, false, "0", rows, cancelled)) return error;
        if (rows.empty()) return ERROR_FILE_NOT_FOUND;
        item = std::move(rows.front().item);
        return 0;
    }

    unsigned long read(const std::wstring& path, const std::function<bool(const Item&)>& opened,
        const std::function<bool(std::string_view)>& data) override
    {
        Item listed; // 有的服务器下载时不给长度和时间
        if (const auto error = stat(path, listed, {})) return error;
        if (listed.attributes & FILE_ATTRIBUTE_DIRECTORY) return ERROR_PATH_NOT_FOUND;
        bool wanted = true;
        const auto exchange = std::make_shared<Exchange>();
        exchange->head = [&](const QNetworkReply& reply) {
            if (const auto length = reply.header(QNetworkRequest::ContentLengthHeader); length.isValid()) listed.size = length.toULongLong();
            return wanted = opened(listed);
        };
        exchange->sink = [&](QByteArrayView part) { return wanted = data({part.data(), std::size_t(part.size())}); };
        perform(exchange, urlOf(path, false), "GET", {}, {}, {});
        if (exchange->status >= 200 && exchange->status < 300 && !wanted) return 0; // 调用方不要了
        const auto error = failure(*exchange);
        if (!error && exchange->head) opened(listed); // 空文件没有正文
        return error;
    }

    void loginChanged(const std::wstring&) override { Client::instance().forget(); }

private:
    static unsigned long properties(const std::wstring& path, bool folder, const QByteArray& depth, std::vector<Row>& rows,
        const Cancelled& cancelled)
    {
        static const QByteArray body = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:propfind xmlns:D=\"DAV:\"><D:prop><D:resourcetype/>"
            "<D:getcontentlength/><D:getlastmodified/><D:creationdate/><D:ishidden/></D:prop></D:propfind>";
        const auto exchange = std::make_shared<Exchange>();
        perform(exchange, urlOf(path, folder), "PROPFIND", body, depth, cancelled);
        if (const auto error = failure(*exchange)) return error;
        auto found = exchange->status == 207 ? parse(exchange->body) : std::nullopt;
        if (!found) return ERROR_BAD_NET_NAME; // 普通网站也会应答
        rows = std::move(*found);
        return 0;
    }

    static void reset(Exchange& exchange)
    {
        std::lock_guard lock(exchange.mutex);
        exchange.done = exchange.asked = false;
        exchange.status = 0;
        exchange.body.clear();
    }

    static void perform(const Shared& exchange, QUrl url, const QByteArray& verb, const QByteArray& body, const QByteArray& depth,
        const Cancelled& cancelled)
    {
        if (!url.isValid() || url.host().isEmpty()) { exchange->error = QNetworkReply::HostNotFoundError; return; }
        QByteArray authorization;
        for (int hop = 0; hop < 5; ++hop) {
            QNetworkRequest request(url);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
            request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
            request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
            request.setTransferTimeout(kStallMs);
            request.setHeader(QNetworkRequest::UserAgentHeader, u"LinuxShun"_s);
            QHttp1Configuration http;
            http.setNumberOfConnectionsPerHost(kConnections);
            request.setHttp1Configuration(http);
            if (!depth.isEmpty()) request.setRawHeader("Depth", depth);
            if (!authorization.isEmpty()) request.setRawHeader("Authorization", authorization);
            if (!body.isEmpty()) request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/xml; charset=utf-8"_s);
            auto& client = Client::instance();
            client.send(exchange, request, verb, body);
            if (!client.wait(exchange, cancelled)) return;
            if (exchange->status == 401 && exchange->offersBasic && authorization.isEmpty()) {
                if (const auto known = login(unc::host(webdav::uncFromUrl(url.toString().toStdWString()))); known && !latin(*known)) {
                    authorization = "Basic " + (known->user + u':' + known->password).toUtf8().toBase64();
                    reset(*exchange);
                    exchange->signedIn = true;
                    continue;
                }
            }
            if (exchange->status < 300 || exchange->status >= 400 || exchange->redirect.isEmpty()) return;
            // 只在同一服务器内跟随，账号不发往别处。
            const auto next = url.resolved(exchange->redirect);
            if (next.scheme() != url.scheme() || next.host() != url.host() || next.port() != url.port()) return;
            url = next;
            reset(*exchange);
        }
    }
};
}

std::shared_ptr<Transport> makeDav() { return std::make_shared<Dav>(); }
}
