#include "Logins.h"
#include "SecretStore.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace ws::net {
using namespace Qt::StringLiterals;

namespace {
class Store final : public LoginStore {
public:
    explicit Store(std::shared_ptr<desktop::SecretStore> secrets) : m_secrets(std::move(secrets)) {}

    Result load(const QString& server, Login& login) override
    {
        desktop::Support support;
        const auto value = m_secrets->read(keyOf(server), support);
        if (!value) return resultOf(support);
        const auto stored = QJsonDocument::fromJson(*value).object();
        if (stored.isEmpty()) return {Status::Missing, {}};
        login = {stored[u"user"].toString(), stored[u"password"].toString()};
        return {Status::Done, {}};
    }
    Result save(const QString& server, const Login& login) override
    {
        const auto value = QJsonDocument(QJsonObject {{u"user"_s, login.user}, {u"password"_s, login.password}}).toJson(QJsonDocument::Compact);
        desktop::Support support;
        return m_secrets->write(keyOf(server), value, support) ? Result {Status::Done, {}} : resultOf(support);
    }
    Result remove(const QString& server) override
    {
        desktop::Support support;
        return m_secrets->write(keyOf(server), {}, support) ? Result {Status::Done, {}} : resultOf(support);
    }
    Result unlock() override
    {
        desktop::Support support;
        return m_secrets->unlock(support) ? Result {Status::Done, {}} : resultOf(support);
    }

private:
    static QString keyOf(const QString& server) { return u"share/"_s + server; }
    static Result resultOf(const desktop::Support& support)
    {
        using State = desktop::State;
        const auto status = support.state == State::Ready ? Status::Missing : support.state == State::NeedsConsent ? Status::Locked
            : support.state == State::Unsupported ? Status::Unavailable : Status::Failed;
        return {status, support.reason};
    }
    const std::shared_ptr<desktop::SecretStore> m_secrets;
};
}

std::shared_ptr<LoginStore> makeLoginStore(std::shared_ptr<desktop::SecretStore> secrets)
{
    return std::make_shared<Store>(std::move(secrets));
}
}
