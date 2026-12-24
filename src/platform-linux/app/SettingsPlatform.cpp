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
#include "UiLanguage.h"
#include <QStandardPaths>
#include <unistd.h>
#include <QFileInfo>

using namespace Qt::StringLiterals;
namespace ws {
struct SettingsEditor::TaskbarWatch {};
#include "editorInit.inc"
    m_windowsTaskbarSearchInSettings = false;
    m_searchBoxCanChooseSide = false;
    setProperty("globalHotkeysAvailable", false);
    setProperty("systemCatalogAvailable", false);
    setProperty("clipboardImportAvailable", false);
    setProperty("shareDiscoveryAvailable", false);
    unsupported("SettingsEditor::TaskbarWatch");
}
SettingsEditor::~SettingsEditor() = default;
bool taskbar::SearchBox::supported() { return false; }

#include "tapName.inc"
#include "tapActions.inc"
void SettingsEditor::refreshNumberKeys()
{
    unsupported("SettingsEditor::refreshNumberKeys");
    const auto note = tr("Linux 版暂不支持检查全局快捷键占用情况");
    if (m_numberKeysNote != note || m_clipboardNumberKeysNote != note) {
        m_numberKeysNote = m_clipboardNumberKeysNote = note;
        emit numberKeysNoteChanged();
    }
}
void SettingsEditor::refreshDoubleCtrlClash() { unsupported("SettingsEditor::refreshDoubleCtrlClash"); }
QString SettingsEditor::clipboardDoubleTapProblem() const { return tr("Linux 版暂不支持双击键"); }
QString SettingsEditor::recordClipboardDoubleTap(int, int)
{
    unsupported("SettingsEditor::recordClipboardDoubleTap");
    return clipboardDoubleTapProblem();
}
void SettingsEditor::setDoubleCtrl(bool) { unsupported("SettingsEditor::setDoubleCtrl"); }
void SettingsEditor::setDoubleCtrlKey(const QString&) { unsupported("SettingsEditor::setDoubleCtrlKey"); }
void SettingsEditor::setDoubleTapKey(const QString&) { unsupported("SettingsEditor::setDoubleTapKey"); }
void SettingsEditor::setClipboardDoubleTap(const QString&) { unsupported("SettingsEditor::setClipboardDoubleTap"); }

QString SettingsEditor::pickClipboardImportFile()
{
    importClipboard({}, 0);
    return {};
}
bool SettingsEditor::clipboardImportAsksSplit(const QString&) const
{
    unsupported("SettingsEditor::clipboardImportAsksSplit");
    return false;
}
QString SettingsEditor::dittoDatabase() const { unsupported("SettingsEditor::dittoDatabase"); return {}; }
QString SettingsEditor::copyqData() const { unsupported("SettingsEditor::copyqData"); return {}; }
void SettingsEditor::importClipboard(const QString&, int)
{
    unsupported("SettingsEditor::importClipboard");
    m_clipboardImportMessage = tr("Linux 版暂不支持导入剪贴板历史");
    m_clipboardImporting = false;
    emit clipboardImportChanged();
}
void SettingsEditor::startWslShare(int) { unsupported("SettingsEditor::startWslShare"); }
void SettingsEditor::listServerShares(const QString& server)
{
    unsupported("SettingsEditor::listServerShares");
    emit serverSharesListed(server, {}, tr("Linux 版暂不支持枚举网络共享和 WSL 发行版"), false);
}
void SettingsEditor::signInToServer(const QString& server)
{
    unsupported("SettingsEditor::signInToServer");
    setSignedIn(server, tr("Linux 版暂不支持登录网络共享"));
}
void SettingsEditor::refreshOnReturnAsync(bool, bool)
{
    // 不可用的源不发布空快照，保留已知目录、客户端及共享信息。
    unsupported("SettingsEditor::refreshOnReturnAsync");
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

QString Settings::defaultRenderer() { return u"software"_s; }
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
