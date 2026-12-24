#include "Win.h"
#include "Encoding.h"
#include <QFileInfo>
namespace ws::cli {
std::wstring environment(const wchar_t* name)
{
    return QString::fromUtf8(qgetenv(QString::fromWCharArray(name).toUtf8().data())).toStdWString();
}
bool environmentSet(const wchar_t* name) { return qEnvironmentVariableIsSet(QString::fromWCharArray(name).toUtf8().data()); }
std::wstring modulePath() { return QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget().toStdWString(); }
std::wstring extendedPath(const std::wstring& p) { return p; }
std::wstring absolutePath(std::wstring_view path)
{
    auto file=QString::fromWCharArray(path.data(),path.size());
    if (file.startsWith(u"~/") || file==u"~") file=QDir::homePath()+file.mid(1);
    return QDir::cleanPath(QDir::current().absoluteFilePath(file)).toStdWString();
}
PathKind pathKind(const std::wstring& path)
{
    QFileInfo file(QString::fromStdWString(path));
    return file.isFile()?PathKind::File:file.isDir()?PathKind::Folder:PathKind::None;
}
bool pathExists(const std::wstring& path) { return pathKind(path)!=PathKind::None; }
bool readFile(const std::wstring& path,std::string& data,std::size_t limit)
{
    QFile file(QString::fromStdWString(path));
    if (!file.open(QIODevice::ReadOnly) || file.size()>qint64(limit)) return false;
    data=file.read(limit+1).toStdString();
    return file.error()==QFile::NoError && data.size()<=limit;
}
std::wstring systemMessage(DWORD code) { return QString::fromLocal8Bit(strerror(code)).toStdWString(); }
}
