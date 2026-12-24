#pragma once
#include "Capture.h"
#include "Desktop.h"
#include <QQuickWindow>

namespace ws::capture {
class WaylandOverlay : public QObject {
    friend class ws::captureplugin::CaptureFlow;
    Q_OBJECT
public:
    explicit WaylandOverlay(Capture& owner);
    bool grab();
    std::vector<QRect> snapshot();
    void prepare(QQuickWindow*, QScreen*, CaptureScreen*, bool);
    void geometry(CaptureScreen*, QQuickWindow*);
    void begin();
    void show(QQuickWindow*, CaptureScreen*);
    void withdraw();
    void topologyChanged();
    void movePointer(QPoint);
    bool cancelPending();
    bool deferQuick(Capture::QuickPurpose);
    void unavailable(const char*);
    bool accept(CaptureSession::Action);
    QRect whole(bool window);
    void dispatchWhole();
    QVector<double> firstFrames;
    bool frame(QQuickWindow*);
    void report();
    QRect countdownArea();
    void render(QImage, std::optional<annot::Project>, int, CaptureSession::Action,
        QPoint, QString, QString, double, QRect, Capture::Callbacks::Read);
    void save(QImage, QByteArray, QPoint, const QString&);
    void decode(const QImage&, QRect);
    QPair<QImage, QPoint> longFallback;
    QString explicitPath;
    bool interrupted() const { return locked || cancelled; }
    bool copyAsFile = false;
    bool freezing = false;
    bool waitingPointer = false;
    std::vector<Output> outputs;
    struct Timing { double grab, build, first, total; };
    QList<Timing> timings;
    bool eventFilter(QObject*, QEvent*) override;
private slots:
    void refreshSize();
    void lockChanged(bool);
    void deactivate();
    void sessionChanged(QString, QVariantMap, QStringList);
private:
    void focus(int);
    void check();
    void abort();
    Capture& c;
    WindowList windows;
    QTimer watchdog;
    QElapsedTimer lost;
    quint64 generation = 0;
    bool cancelled = false;
    bool displayed = false;
    bool locked = false;
    QRect active;
    int current = -1;
    double grabbed = 0;
    double built = 0;
};
}
