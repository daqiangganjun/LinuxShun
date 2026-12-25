    if (processElevated()) return Failure{Exit::Failed,L"Refusing to open a file as a privileged user"};
    const auto file = QString::fromStdWString(path);
    if (reveal) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
            QStringLiteral("/org/freedesktop/FileManager1"),QStringLiteral("org.freedesktop.FileManager1"),QStringLiteral("ShowItems"));
        message << QStringList{QUrl::fromLocalFile(file).toString()} << QString();
        if (QDBusConnection::sessionBus().call(message,QDBus::Block,3000).type()==QDBusMessage::ReplyMessage) return {};
        return Failure{Exit::Failed,L"Cannot reveal the file. Check the file manager and session bus"};
    }
    if (!opening::openUri(QUrl::fromLocalFile(file).toEncoded()))
        return Failure{Exit::Failed,L"Cannot open the file. Check its default application"};
    return {};
