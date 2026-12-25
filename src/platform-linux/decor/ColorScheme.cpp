// 主题的跟随系统、浅色、深色。QStyleHints::setColorScheme 靠平台主题实现：generic 和 KDE
// （plasma-integration）都不接受，所以自己改 Qt 记录的配色并换上对应的调色板。
#include "WindowDecor.h"
#include <private/qguiapplication_p.h>
#include <private/qstylehints_p.h>
#include <qpa/qplatformtheme.h>
#include <QFile>
#include <QPalette>
#include <QStandardPaths>
#include <QStyleHints>

// QStyleHintsPrivate::updateColorScheme 没有导出。显式实例化可以点名私有成员（标准允许）。
using SchemeMember = Qt::ColorScheme QStyleHintsPrivate::*;
SchemeMember colorSchemeMember();
template<SchemeMember member> struct Expose {
    friend SchemeMember colorSchemeMember() { return member; }
};
template struct Expose<&QStyleHintsPrivate::m_colorScheme>;

namespace ws::decor {
namespace {
Qt::ColorScheme s_wanted = Qt::ColorScheme::Unknown;
bool s_applying = false;

Qt::ColorScheme systemScheme()
{
    auto* theme = QGuiApplicationPrivate::platformTheme();
    const auto scheme = theme ? theme->colorScheme() : Qt::ColorScheme::Unknown;
    if (scheme != Qt::ColorScheme::Unknown) return scheme;
    // 平台主题说不出深浅时看它给的窗口底色。
    const QPalette* palette = theme ? theme->palette() : nullptr;
    return palette && palette->window().color().lightness() < 128 ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light;
}

QPalette paletteFor(Qt::ColorScheme scheme)
{
    const bool dark = scheme == Qt::ColorScheme::Dark;
    const QColor window = dark ? QColor(32, 35, 38) : QColor(239, 240, 241);
    const QColor base = dark ? QColor(20, 22, 24) : QColor(255, 255, 255);
    const QColor text = dark ? QColor(252, 252, 252) : QColor(35, 38, 41);
    const QColor button = dark ? QColor(41, 44, 48) : QColor(252, 252, 252);
    QPalette out(button, window);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText})
        out.setColor(role, text);
    out.setColor(QPalette::Window, window);
    out.setColor(QPalette::Base, base);
    out.setColor(QPalette::AlternateBase, window);
    out.setColor(QPalette::Button, button);
    out.setColor(QPalette::ToolTipBase, button);
    out.setColor(QPalette::PlaceholderText, QColor(text.red(), text.green(), text.blue(), 128));
    // 强调色仍用系统的。
    auto* theme = QGuiApplicationPrivate::platformTheme();
    const QPalette* system = theme ? theme->palette() : nullptr;
    const QColor accent = system ? system->highlight().color() : QColor(61, 174, 233);
    out.setColor(QPalette::Highlight, accent);
    out.setColor(QPalette::Accent, accent);
    out.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
    out.setColor(QPalette::Link, accent);
    return out;
}

// KDE 的系统标题栏按这个属性取色；别的桌面忽略它。
QVariant titleBarScheme(Qt::ColorScheme scheme)
{
    const QString file = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
        scheme == Qt::ColorScheme::Dark ? QStringLiteral("color-schemes/BreezeDark.colors")
                                        : QStringLiteral("color-schemes/BreezeLight.colors"));
    return file.isEmpty() ? QVariant() : QVariant(file);
}

void apply()
{
    if (s_applying) return;
    s_applying = true;
    const auto system = systemScheme();
    const auto scheme = s_wanted == Qt::ColorScheme::Unknown ? system : s_wanted;
    const bool own = scheme != system;
    static bool replaced = false;
    if (own) {
        qApp->setProperty("KDE_COLOR_SCHEME_PATH", titleBarScheme(scheme));
        QGuiApplication::setPalette(paletteFor(scheme));
    } else if (replaced) {
        qApp->setProperty("KDE_COLOR_SCHEME_PATH", QVariant());
        QGuiApplication::setPalette(QPalette()); // 交还给平台主题
    }
    replaced = own;
    auto* hints = QGuiApplication::styleHints();
    if (hints->colorScheme() != scheme) {
        static_cast<QStyleHintsPrivate*>(QObjectPrivate::get(hints))->*colorSchemeMember() = scheme;
        emit hints->colorSchemeChanged(scheme);
    }
    s_applying = false;
}
}

void setColorScheme(Qt::ColorScheme wanted)
{
    static const auto watching = [] {
        // 系统配色一变，Qt 会改回系统的值。
        return QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp, [] { apply(); });
    }();
    Q_UNUSED(watching)
    s_wanted = wanted;
    apply();
}
}
