#pragma once
#include <QTemporaryDir>
#include <QFileInfo>
#include <QDir>
#include "QtHttp.h"
namespace wsplugin::dict {
class WorkDir {
    QTemporaryDir dir;
    static QString staging(const std::filesystem::path& target)
    {
        const QString root=QString::fromStdString(target.parent_path().string());
        if (root.isEmpty() || !QDir::isAbsolutePath(root) || !QDir().mkpath(root)
            || QFileInfo(root).canonicalFilePath()!=QDir::cleanPath(root)) return QStringLiteral("/dev/null/invalid");
        return root+QStringLiteral("/.dictionary-XXXXXX");
    }
public:
    explicit WorkDir(const std::filesystem::path& target) : dir(staging(target)) {}
    bool valid() const { return dir.isValid(); }
    std::filesystem::path file(const char* name) const { return dir.filePath(QString::fromLatin1(name)).toStdString(); }
};
inline std::string testDictionaryUrl()
{
#ifdef TRANSLATION_FIXTURE
    const QUrl url(qEnvironmentVariable("LINUXSHUN_TEST_CEDICT_URL"));
    if (loopbackUrl(url)) return url.toString().toStdString();
#endif
    return {};
}
}
