namespace ws::integration {
Front front()
{
    auto* active = paste::manager ? paste::manager->activeWindow() : nullptr;
    if (!active || !active->isValid() || !active->isActive() || active->isMinimized()
        || active->uuid().isEmpty() || paste::screenLocked()) return {};
    return {active->pid(), active->uuid(), active->appId()};
}

void observe(QObject* observer, std::function<void()> change)
{
    if (!paste::manager) {
        QTimer::singleShot(300, observer, [observer, change] {
            if (paste::manager) observe(observer, change);
            else unsupported("Window integration: missing Plasma window management");
        });
        return;
    }
    if (paste::keyboard)
        QObject::connect(paste::keyboard, &paste::Keyboard::changed, observer, change);
    QObject::connect(paste::manager, &paste::PlasmaWindowManagement::activeWindowChanged, observer, change);
    change();
}

bool chord(const Front& target, unsigned code)
{
    if ((code != KEY_ENTER && code != KEY_L) || !paste::authorized() || target != front()
        || paste::modifiersDown() || QGuiApplication::focusWindow()) return false;
    return paste::keyboard->send(false, false, code);
}
}
