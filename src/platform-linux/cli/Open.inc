    if (processElevated()) return Failure{Exit::Failed,L"Refusing to open a file as a privileged user"};
    const auto file = QString::fromStdWString(path);
    if (reveal) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
            QStringLiteral("/org/freedesktop/FileManager1"),QStringLiteral("org.freedesktop.FileManager1"),QStringLiteral("ShowItems"));
        message << QStringList{QUrl::fromLocalFile(file).toString()} << QString();
        if (QDBusConnection::sessionBus().call(message,QDBus::Block,3000).type()==QDBusMessage::ReplyMessage) return {};
        return Failure{Exit::Failed,L"Cannot reveal the file. Check the file manager and session bus"};
    }
    switch (opening::openFile(QFile::encodeName(file)).issue) {
    case opening::Issue::None: break;
    case opening::Issue::NeedsPermission:
        return Failure{Exit::Failed,L"The program has no execute permission. Open it in LinuxShun to allow it, or run chmod u+x"};
    case opening::Issue::NoHandler:
        return Failure{Exit::Failed,L"Cannot open the file. Set a default application for this type"};
    default:
        return Failure{Exit::Failed,L"Cannot start the program. Check the architecture, the mount options and the file"};
    }
    return {};
