    if (processElevated()) return Failure{Exit::Failed,L"Refusing to open a file as a privileged user"};
    const auto file = QString::fromStdWString(path);
    if (reveal) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
            QStringLiteral("/org/freedesktop/FileManager1"),QStringLiteral("org.freedesktop.FileManager1"),QStringLiteral("ShowItems"));
        message << QStringList{QUrl::fromLocalFile(file).toString()} << QString();
        if (QDBusConnection::sessionBus().call(message,QDBus::Block,3000).type()==QDBusMessage::ReplyMessage) return {};
        return Failure{Exit::Failed,L"Cannot reveal the file. Check the file manager and session bus"};
    }
    QProcess process;
    process.setProgram(QStringLiteral("/usr/bin/xdg-open"));
    process.setArguments({file});
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    if (!process.startDetached()) return Failure{Exit::Failed,L"Cannot open the file. Check xdg-utils and the default application"};
    return {};
