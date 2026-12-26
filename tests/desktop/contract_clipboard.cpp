// ClipboardControl 的契约测试。两套 data-control 协议和替身跑同一份，用嵌套合成器。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/Select.h"

#include <QElapsedTimer>
#include <QSignalSpy>

#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

class ClipboardContract : public QObject {
    Q_OBJECT
    static QByteArray read(ClipboardControl& clipboard, const QByteArray& type)
    {
        int fds[2];
        if (pipe2(fds, O_CLOEXEC | O_NONBLOCK)) return {};
        clipboard.receive(type, fds[1], false);
        QByteArray bytes;
        QTest::qWaitFor([&] {
            char buffer[256];
            const auto n = ::read(fds[0], buffer, sizeof buffer);
            if (n > 0) bytes.append(buffer, n);
            return n == 0;
        }, 2000);
        ::close(fds[0]);
        return bytes;
    }
    static void rules(ClipboardControl& writer, ClipboardControl& reader)
    {
        QSignalSpy changed(&reader, &ClipboardControl::selectionChanged);
        writer.publish({{"text/plain", "contract"}});
        QTRY_VERIFY(!changed.isEmpty() && reader.types(false).contains("text/plain"));
        QCOMPARE(read(reader, "text/plain"), QByteArray("contract"));
        writer.clear();
        QTRY_VERIFY(reader.types(false).isEmpty());
    }
private slots:
    void protocols_data()
    {
        QTest::addColumn<QByteArray>("backend");
        QTest::newRow("ext") << QByteArray("ext");
        QTest::newRow("wlr") << QByteArray("wlr");
    }
    void protocols()
    {
        QFETCH(QByteArray, backend);
        qputenv("LINUXSHUN_BACKEND", "clipboard:" + backend);
        std::unique_ptr<ClipboardControl> writer, reader;
        for (const auto& candidate : ClipboardControl::candidates())
            if (backend == candidate.name) {
                writer = candidate.make();
                reader = candidate.make();
            }
        QVERIFY(writer && reader);
        contract::backend(*writer);
        if (!writer->support()) QSKIP("Compositor does not offer this data-control protocol");
        rules(*writer, *reader);
        qunsetenv("LINUXSHUN_BACKEND");
    }
    void noCompositorIsReportedQuickly()
    {
        const auto display = qgetenv("WAYLAND_DISPLAY");
        qputenv("WAYLAND_DISPLAY", "linuxshun-none");
        QElapsedTimer timer;
        timer.start();
        inject<ClipboardControl>(nullptr);
        auto& clipboard = get<ClipboardControl>();
        QVERIFY(timer.elapsed() < 100);
        contract::backend(clipboard);
        QVERIFY(!clipboard.support());
        qputenv("WAYLAND_DISPLAY", display);
        inject<ClipboardControl>(nullptr);
    }
    void fakeFollowsTheSameRules()
    {
        fakes::FakeClipboardControl fake;
        contract::backend(fake);
        rules(fake, fake);
    }
};
QTEST_MAIN(ClipboardContract)
#include "contract_clipboard.moc"
