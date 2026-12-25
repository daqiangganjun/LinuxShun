// 只在私有测试会话里用：打印一次密钥操作的结果码、内容和耗时。
#include "Vault.h"
#include "common/SecretService.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <cstdio>

int main(int argc, char** argv)
{
    if (argc < 2 || qgetenv("LINUXSHUN_NESTED") != "1"
        || !qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").startsWith(QStringLiteral("unix:path=") + qEnvironmentVariable("WORK") + QStringLiteral("/run/bus")))
        return 2;
    QCoreApplication app(argc, argv);
    const QByteArrayView mode(argv[1]);
    const auto key = QString::fromUtf8(argv[argc > 2 ? 2 : 1]);
    ws::desktop::Support state;
    QElapsedTimer timer;
    timer.start();
    QByteArray value;
    if (mode == "raw") value = ws::desktop::makeSecretService()->read(key, state).value_or(QByteArray());
    else {
        ws::vault::Vault vault;
        if (mode == "read") value = vault.read(key, state).value_or(QByteArray());
        else if (mode == "write") vault.write(key, argc > 3 ? argv[3] : "", state);
        else if (mode == "keys") value = vault.keys(key, state).join(u',').toUtf8();
        else if (mode == "unlock") vault.unlock(state);
        else return 2;
    }
    std::printf("%s|%s\n", state.code, value.constData());
    std::fprintf(stderr, "%s took %lld ms\n", argv[1], static_cast<long long>(timer.elapsed()));
}
