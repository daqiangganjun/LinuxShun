#include "DesktopHints.h"
#include "desktop/ClipboardControl.h"
#include "desktop/ModifierKeys.h"
#include "desktop/Select.h"

#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;
namespace ws {
DesktopHints* DesktopHints::instance()
{
    static auto* hints = new DesktopHints(qApp);
    return hints;
}
QString DesktopHints::tapReason() const
{
    if (desktop::get<desktop::ModifierKeys>().support()) return {};
    return tr("当前桌面不让后台程序读取修饰键，不能用双击呼出。请改用下面的快捷键。");
}
QString DesktopHints::clipboardReason() const
{
    if (desktop::get<desktop::ClipboardControl>().support()) return {};
    return tr("当前桌面不让后台程序读取剪贴板，无法记录历史。在搜索框里复制不受影响。");
}
QString DesktopHints::toggleCommand() { return u"linuxshun --toggle"_s; }
void DesktopHints::copyToggleCommand() const { QGuiApplication::clipboard()->setText(toggleCommand()); }
void DesktopHints::openKeyboardSettings() const
{
    if (!QStandardPaths::findExecutable(u"gnome-control-center"_s).isEmpty())
        QProcess::startDetached(u"gnome-control-center"_s, {u"keyboard"_s});
    else if (!QStandardPaths::findExecutable(u"systemsettings"_s).isEmpty())
        QProcess::startDetached(u"systemsettings"_s, {u"kcm_keys"_s});
}
void DesktopHints::showShortcutGuide(const QString& suggested, std::function<void()> bind)
{
    auto* dialog = new QDialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("设置呼出快捷键"));
    auto* layout = new QVBoxLayout(dialog);
    auto text = tr("当前桌面不能用双击 Ctrl 呼出 LinuxShun。可以在系统键盘设置里新建一个自定义快捷键，命令填：");
    text += u"\n\n    "_s + toggleCommand();
    if (bind) text += u"\n\n"_s + tr("也可以直接绑定 %1，系统会弹框让你确认或改键。").arg(suggested);
    auto* label = new QLabel(text, dialog);
    label->setWordWrap(true);
    label->setMinimumWidth(420);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(label);
    auto* buttons = new QDialogButtonBox(dialog);
    if (bind) {
        auto* take = buttons->addButton(tr("绑定 %1").arg(suggested), QDialogButtonBox::AcceptRole);
        connect(take, &QPushButton::clicked, dialog, [dialog, bind = std::move(bind)] {
            dialog->close();
            bind();
        });
    }
    auto* copy = buttons->addButton(tr("复制命令"), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, dialog, [this] { copyToggleCommand(); });
    auto* open = buttons->addButton(tr("打开键盘设置"), QDialogButtonBox::ActionRole);
    connect(open, &QPushButton::clicked, dialog, [this] { openKeyboardSettings(); });
    connect(buttons->addButton(tr("关闭"), QDialogButtonBox::RejectRole), &QPushButton::clicked, dialog, &QDialog::close);
    layout->addWidget(buttons);
    dialog->show();
    dialog->activateWindow();
}
}
