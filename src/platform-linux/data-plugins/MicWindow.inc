    void wake() noexcept
    {
        QMetaObject::invokeMethod(pill,[this]{ if (!m_timerRunning) step(nullptr); },Qt::QueuedConnection);
    }
    class Pill:public QRasterWindow {
    public:
        QImage bitmap;
        float opacity=1;
        Pill() {
            setFlags(Qt::FramelessWindowHint|Qt::WindowTransparentForInput|Qt::WindowDoesNotAcceptFocus|Qt::Tool);
            auto fmt=format();fmt.setAlphaBufferSize(8);setFormat(fmt);
        }
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(QRect(QPoint(),size()),Qt::transparent);
            p.setOpacity(opacity);
            p.drawImage(QPoint(),bitmap);
        }
    };
    Pill* pill=nullptr;
    QTimer* timer=nullptr;
