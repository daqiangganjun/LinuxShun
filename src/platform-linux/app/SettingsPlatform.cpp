#include "SettingsEditor.h"
#include "CliSetup.h"
#include "DoubleTapAction.h"
#include "FavoritesSettings.h"
#include "PluginSettings.h"
#include "UserAppsSettings.h"
#include "platform/FormulaModel.h"
#include "platform/OcrFiles.h"
#include "platform/Shell.h"
#include "platform/ShortcutCapture.h"
#include "platform/SiteIcons.h"
#include "platform/TaskbarSearchBox.h"
#include "Unsupported.h"
#include "Unc.h"
#include <QPointer>
#include <QThreadPool>
#include "UiLanguage.h"
#include <QStandardPaths>
#include <unistd.h>
#include <QFileInfo>

using namespace Qt::StringLiterals;
namespace ws {
struct SettingsEditor::TaskbarWatch {};
#include "editorInit.inc"
    m_settings.usageReport = false;
    m_windowsTaskbarSearchInSettings = false;
    m_searchBoxCanChooseSide = false;
    setProperty("globalHotkeysAvailable", false);
    setProperty("systemCatalogAvailable", false);
    setProperty("clipboardImportAvailable", true);
    unsupported("SettingsEditor::TaskbarWatch");
}
SettingsEditor::~SettingsEditor() = default;
bool taskbar::SearchBox::supported() { return false; }

#include "tapName.inc"
#include "tapActions.inc"
QString SettingsEditor::clipboardDoubleTapProblem() const
{
    if (m_settings.clipboardDoubleTap.isEmpty()) return {};
    if (m_settings.clipboardTapKey().isEmpty()) return tr("这个键已经在快捷键页使用，请换一个。");
    if (tapkey::family(m_settings.clipboardDoubleTap).isEmpty()) return tr("KDE 支持双击 Ctrl、Alt 或 Shift。");
    return {};
}
QString SettingsEditor::recordClipboardDoubleTap(int key, int)
{
    const auto name=key==Qt::Key_Control ? u"ctrl"_s : key==Qt::Key_Alt ? u"alt"_s : key==Qt::Key_Shift ? u"shift"_s : QString();
    if (name.isEmpty()) return tr("KDE 支持双击 Ctrl、Alt 或 Shift。");
    if (m_settings.doubleCtrl && name==m_settings.doubleTapKey) return tr("这个键已经在快捷键页使用，请换一个。");
    setClipboardDoubleTap(name);
    return {};
}
#include "doubleKey.inc"
void SettingsEditor::setDoubleCtrlKey(const QString&) { unsupported("SettingsEditor::setDoubleCtrlKey"); }
#include "clipboardTap.inc"

void SettingsEditor::startWslShare(int) { unsupported("SettingsEditor::startWslShare"); }
void SettingsEditor::refreshOnReturnAsync(bool, bool knownPlaces)
{
    // 只有访问过的共享会在别处变化。任务栏、文件管理器等探测是 Windows 专用的。
    if (!knownPlaces) return;
    QThreadPool::globalInstance()->start([guard = QPointer<SettingsEditor>(this)] {
        auto shares = unc::knownShares();
        QMetaObject::invokeMethod(qApp, [guard, shares = std::move(shares)]() mutable {
            if (guard) guard->applyKnownPlaces(std::move(shares), {}, Settings::knownFolders());
        }, Qt::QueuedConnection);
    });
}

std::vector<Settings::KnownFolder> Settings::knownFolders()
{
    std::vector<KnownFolder> known;
    for (auto id : {QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation, QStandardPaths::DownloadLocation,
                    QStandardPaths::PicturesLocation, QStandardPaths::MoviesLocation, QStandardPaths::MusicLocation}) {
        const auto path = QStandardPaths::writableLocation(id);
        if (QFileInfo(path).isDir())
            known.push_back({QStandardPaths::displayName(id), path, false});
    }
    return known;
}

QString Settings::defaultRenderer() { return u"opengl"_s; }
bool Settings::lowMemory() { return sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE) <= (16LL << 30); }
bool Settings::windowsClipboardHistory() { return false; }

QString Settings::portableFolder()
{
    const QString folder = QCoreApplication::applicationDirPath() + u"/data"_s;
    return QFileInfo(folder).isDir() ? folder : QString();
}

QString Settings::resolveLanguage(const QString& language)
{
    if (language == u"zh" || language == u"en" || language == u"ru")
        return language;
    return uiLanguage::code(QLocale::system().language());
}
}
