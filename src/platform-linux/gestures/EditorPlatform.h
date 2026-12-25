#pragma once
#include "WindowDecor.h"
#include "SystemTheme.h"
#include "../BundledFont.h"
#include "StyleHook.h"
#include "PadReader.h"
#include "PhosphorGlyph.h"
#include "WindowFrame.h"
#include "HotkeyRule.h"
#include <QApplication>
#include <QFileInfo>
#include <QStyleHints>
#include <QFontDatabase>
#include <QtQml/qqml.h>
#include <unistd.h>
#include <csignal>

namespace ws::pluginwindow {
#include "appearance.inc"
inline void registerTypes()
{
    signal(SIGPIPE,SIG_IGN);
    qmlRegisterTypesAndRevisions<SystemTheme,StyleHook,PhosphorGlyph,WindowFrame,gestureseditor::GestureEditor,HotkeyRule,
        gestureseditor::PadReader,gestureseditor::RulesModel,gestureseditor::RulesFilter>("LinuxShun",1);
}
inline void writeToStderr(QByteArray text){fwrite(text.data(),1,text.size(),stderr);}
inline void logToStderrAsUtf8(QtMsgType,const QMessageLogContext&,const QString& text){writeToStderr(text.toUtf8()+'\n');}
inline QString uiFontFile(const QString&) { return bundledFont(); }
inline void useUiFont(const QString& path)
{
    auto fonts=QFontDatabase::applicationFontFamilies(QFontDatabase::addApplicationFont(path));
    if (!fonts.isEmpty()) QApplication::setFont(QFont(fonts.front()));
}
}
