#pragma once
#include <QDir>
#include <QFile>
// 只允许指向测试自己的临时目录。
inline bool makeJunction(const QString& link, const QString& target)
{
    const auto real = QFileInfo(target).canonicalFilePath();
    return !real.isEmpty() && real.startsWith(QFileInfo(QDir::tempPath()).canonicalFilePath() + u'/') && QFile::link(real, link);
}
class MadeLinks {
public:
    ~MadeLinks() { for (const auto& link : m_links) if (QFileInfo(link).isSymLink()) QFile::remove(link); }
    void operator<<(const QString& link) { m_links.append(link); }
private:
    QStringList m_links;
};
