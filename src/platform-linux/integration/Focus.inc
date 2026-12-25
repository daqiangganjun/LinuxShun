namespace ws::integration {
Front front()
{
    auto* active = paste::manager ? paste::manager->activeWindow() : nullptr;
    if (!active || !active->isValid() || !active->isActive() || active->isMinimized()
        || active->uuid().isEmpty() || paste::screenLocked()) return {};
    return {active->pid(), active->uuid(), active->appId(),bool(active->parentWindow())};
}

QList<qint64> dolphinProcesses()
{
    QList<qint64> processes;
    if (!paste::manager || paste::screenLocked()) return processes;
    for (auto* window : paste::manager->windows())
        if (window->isValid() && (window->appId()==u"org.kde.dolphin" || window->appId()==u"dolphin")
            && !processes.contains(window->pid())) processes.append(window->pid());
    return processes;
}

void returnFocus()
{
    if (!paste::manager || paste::screenLocked()) return;
    for (auto* window : paste::manager->windows())
        if (window->isValid() && !window->isMinimized() && window->uuid()==paste::lastExternal) return window->requestActivate();
}

void observe(QObject* observer, std::function<void()> change)
{
    if (!paste::manager) {
        paste::whenReady=[observer=QPointer(observer),change=std::move(change)]{
            if (observer) observe(observer,change);
        };
        return;
    }
    if (paste::keyboard)
        QObject::connect(paste::keyboard, &RemoteInput::changed, observer, change);
    auto watch=[observer,change](paste::PlasmaWindow* window) {
        auto update=[window,change] {
            if (paste::manager && paste::manager->activeWindow()==window) change();
        };
        QObject::connect(window,&paste::PlasmaWindow::parentWindowChanged,observer,update);
        QObject::connect(window,&paste::PlasmaWindow::appIdChanged,observer,update);
        if (window->parentWindow()) update();
    };
    for (auto* window : paste::manager->windows()) watch(window);
    QObject::connect(paste::manager,&paste::PlasmaWindowManagement::windowCreated,observer,watch);
    QObject::connect(paste::manager,&paste::PlasmaWindowManagement::activeWindowChanged,observer,change);
    change();
}

bool chord(const Front& target, unsigned code)
{
    if ((code != KEY_ENTER && code != KEY_L) || !accessibility().enabled() || !paste::authorized() || target != front()
        || paste::modifiersDown() || QGuiApplication::focusWindow()) return false;
    return code==KEY_ENTER ? paste::keyboard->send({KEY_ENTER}) : paste::keyboard->send({KEY_LEFTCTRL,KEY_L});
}
}
