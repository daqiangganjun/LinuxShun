// ScreenCast 的契约测试（带 PipeWire），并检查取流方对门户描述符和裁剪的处理。
#include "Contract.h"
#include "Fakes.h"
#include "capture/Media.h"
#include "desktop/Select.h"

#include <QGuiApplication>
#include <QPainter>
#include <QProcess>
#include <QScopeGuard>
#include <QRasterWindow>
#include <QScreen>

#include <mutex>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
using namespace ws::desktop;
namespace recording = ws::capture::recording;

namespace {
class Half : public QRasterWindow {
    int painted = 0;
public:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(QRect({}, size()), Qt::red);
        p.fillRect(QRect(width() / 2, 0, width() - width() / 2, height()), Qt::blue);
        p.fillRect(++painted % 2, 0, 4, 4, Qt::white); // 每次都有变化，投放才继续出帧
        update();
    }
};
// 与门户给的一样：一个已经连到 PipeWire 的描述符。
int pipewireSocket()
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    const auto path = qgetenv("XDG_RUNTIME_DIR") + "/pipewire-0";
    qstrncpy(address.sun_path, path.constData(), sizeof address.sun_path);
    if (fd >= 0 && ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0) return fd;
    ::close(fd);
    return -1;
}
}

class CastContract : public QObject {
    Q_OBJECT
    static void exercise(ScreenCast& cast, const QRect& region)
    {
        Stream stream;
        Support result;
        const auto session = cast.open(region, {}, 0, stream, result);
        QVERIFY2(session && result, qPrintable(result.reason));
        QVERIFY(stream.node);
        QCOMPARE(stream.covers, region);
    }
private slots:
    void bare() { contract::bare<ScreenCast>(); }
    void kde()
    {
        CONTRACT_SERVICE_ONLY();
        const auto cast = ScreenCast::candidates().front().make();
        contract::backend(*cast);
        QVERIFY(cast->support());
        // 投放不含申请者自己的窗口，画面内容由另一个进程提供。
        QProcess page;
        page.setProcessChannelMode(QProcess::ForwardedChannels);
        page.start(QCoreApplication::applicationFilePath(), {u"--window"_s});
        QVERIFY(page.waitForStarted());
        const auto stop = qScopeGuard([&] { page.terminate(); page.waitForFinished(2000); });
        QTest::qWait(1000);
        const QRect region(QGuiApplication::primaryScreen()->geometry());
        exercise(*cast, region);

        Stream stream;
        Support result;
        const auto session = cast->open(region, {}, 0, stream, result);
        QVERIFY2(session, qPrintable(result.reason));
        const int remote = pipewireSocket();
        QVERIFY(remote >= 0);
        recording::Options options;
        options.node = stream.node;
        options.region = region;
        options.fps = 30;
        std::mutex mutex;
        QImage frame;
        {
            // 只取右半边。
            recording::Source source(options, [&](const QImage& image) {
                const std::lock_guard lock(mutex);
                frame = image.copy();
            }, remote, QRectF(0.5, 0, 0.5, 1));
            QTRY_VERIFY_WITH_TIMEOUT([&] {
                const std::lock_guard lock(mutex);
                return !frame.isNull() && frame.pixelColor(frame.width() / 2, frame.height() / 2) == QColor(Qt::blue);
            }(), 5000);
        }
        QCOMPARE(frame.width(), qRound(region.width() * stream.scale / 2));
        QCOMPARE(frame.pixelColor(1, frame.height() / 2), QColor(Qt::blue));
        ::close(remote);
    }
    void fake()
    {
        CONTRACT_SERVICE_ONLY();
        fakes::FakeScreenCast cast;
        cast.next.node = 7;
        contract::backend(cast);
        exercise(cast, {0, 0, 10, 10});
    }
};
int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    if (argc > 1 && QByteArrayView(argv[1]) == "--window") {
        Half window;
        window.showFullScreen();
        return app.exec();
    }
    CastContract contract;
    return QTest::qExec(&contract, argc, argv);
}
#include "contract_cast.moc"
