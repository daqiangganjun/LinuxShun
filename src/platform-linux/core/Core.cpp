#include "AppCatalog.h"
#include "ContentIndex.h"
#include "Crawler.h"
#include "DocExtractor.h"
#include "Documents.h"
#include "TextUtil.h"
#include "IndexFolder.h"
#include "SearchEngine.h"
#include "SystemCatalog.h"
#include "Unc.h"
#include "Win32Util.h"
#include "Unsupported.h"

#include <QDir>
#include <QRegularExpression>
#include <QStorageInfo>

using namespace Qt::StringLiterals;
namespace ws {

bool win32::equalsIgnoreCase(std::wstring_view a, std::wstring_view b) noexcept
{
    if (a.starts_with(L"/") || b.starts_with(L"/")) return a == b;
    return QString::fromWCharArray(a.data(), a.size()).compare(QString::fromWCharArray(b.data(), b.size()), Qt::CaseInsensitive) == 0;
}

std::wstring win32::expandEnvironment(std::wstring_view text)
{
    QString path = QString::fromWCharArray(text.data(), text.size());
    static const QRegularExpression var(u"%([A-Za-z_][A-Za-z0-9_]*)%"_s);
    auto matches = var.globalMatch(path);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const QByteArray key = match.captured(1).toLatin1();
        if (qEnvironmentVariableIsSet(key.constData()))
            path.replace(match.captured(), qEnvironmentVariable(key.constData()));
    }
    return path.toStdWString();
}

std::wstring unc::fromMappedDrive(std::wstring_view)
{
    unsupported("unc::fromMappedDrive");
    return {};
}

std::vector<unc::Known> unc::knownShares()
{
    unsupported("unc::knownShares");
    return {};
}

std::wstring unc::preferredOpenPath(std::wstring_view path) { return std::wstring(path); }

#include "cleanName.inc"
}
