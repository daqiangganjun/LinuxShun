bool winShunRunning(const wchar_t* mutex)
{
    if (std::wstring_view(mutex)!=kInstanceMutex) return false;
    QFile lock(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+QStringLiteral("/linuxshun/instance.lock"));
    if (!lock.open(QIODevice::ReadOnly)) return false;
    return pipe::sameImage(lock.readLine(32).trimmed().toInt(),pipe::sibling(u"linuxshun"));
}
bool runAutostartTask() { return false; }
std::wstring winShunExe()
{
    auto path=pipe::sibling(u"linuxshun");
    return QFileInfo(path).isExecutable()?path.toStdWString():std::wstring();
}
bool runsElevated() { return !geteuid() || geteuid()!=getuid(); }
bool startProgram(const std::wstring& path)
{
    QProcess app;
    app.setProgram(QString::fromStdWString(path));
    app.setArguments({QStringLiteral("--background")});
    app.setStandardInputFile(QProcess::nullDevice());
    app.setStandardOutputFile(QProcess::nullDevice());
    app.setStandardErrorFile(QProcess::nullDevice());
    return app.startDetached();
}
