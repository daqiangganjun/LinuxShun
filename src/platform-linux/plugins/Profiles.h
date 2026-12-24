#pragma once
#include "Bookmarks.h"
#include <QDir>
#include <QFile>
#include <QStandardPaths>

namespace bm {
inline void collect(const QString& path, std::initializer_list<const wchar_t*> names, std::vector<std::string>& files)
{
    for (const auto& profile : QDir(path).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        for (auto* name : names) {
            auto file = profile.absoluteFilePath() + u'/' + QString::fromWCharArray(name).remove(u'\\');
            if (QFileInfo(file).isFile()) files.push_back(file.toStdString());
        }
    }
}
inline void chromiumProfiles(Browsers browsers, std::initializer_list<const wchar_t*> names, std::vector<std::string>& files)
{
    using namespace Qt::StringLiterals;
    auto home = QDir::homePath();
    auto config = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    auto scan = [&](QString dir, QString flatpak, QString snap) {
        collect(config + u'/' + dir, names, files);
        auto flat = home + u"/.var/app/" + flatpak + u"/config/";
        collect(flat + dir, names, files);
        auto root = home + u"/snap/" + snap;
        for (const auto& sub : {u"/current/.config/"_s,u"/common/.config/"_s,u"/common/"_s})
            collect(root + sub + dir, names, files);
    };
    if (browsers.chrome) scan(u"google-chrome"_s,u"com.google.Chrome"_s,u"google-chrome"_s);
    if (browsers.edge) scan(u"microsoft-edge"_s,u"com.microsoft.Edge"_s,u"microsoft-edge"_s);
    if (browsers.chromium) scan(u"chromium"_s,u"org.chromium.Chromium"_s,u"chromium"_s);
    if (browsers.brave) scan(u"BraveSoftware/Brave-Browser"_s,u"com.brave.Browser"_s,u"brave"_s);
}
inline void firefoxProfiles(std::vector<std::string>& files)
{
    using namespace Qt::StringLiterals;
    auto home = QDir::homePath();
    for (const auto& prefix : {u""_s,u"/snap/firefox/common"_s,u"/snap/firefox/current"_s,u"/.var/app/org.mozilla.firefox"_s}) {
        collect(home + prefix + u"/.mozilla/firefox",{L"places.sqlite"},files);
        collect(home + prefix + u"/.config/mozilla/firefox",{L"places.sqlite"},files);
    }
    collect(home + u"/.var/app/org.mozilla.firefox/config/mozilla/firefox",{L"places.sqlite"},files);
}
}
