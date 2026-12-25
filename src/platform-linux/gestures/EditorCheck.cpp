// 手势编辑器各页加载后按一下录制框：不得出现 ReferenceError 或 TypeError，F1 要录进规则。
#include "GestureEditor.h"
#include "RuleModels.h"
#include "EditorPlatform.h"
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {
QStringList problems;
QtMessageHandler previous;
void collect(QtMsgType type,const QMessageLogContext& context,const QString& text)
{
    if (text.contains(u"ReferenceError") || text.contains(u"TypeError")) problems.append(text);
    previous(type,context,text);
}
QQuickItem* recorder(QQuickItem* item)
{
    if (item->isVisible() && QByteArrayView(item->metaObject()->className()).startsWith("HotkeyRecorder_")) return item;
    for (auto* child : item->childItems())
        if (auto* found=recorder(child)) return found;
    return nullptr;
}
}

int main(int argc,char** argv)
{
    previous=qInstallMessageHandler(collect);
    QApplication app(argc,argv);
    ws::pluginwindow::registerTypes();
    ws::gestureseditor::GestureEditor editor;
    editor.useSample();
    ws::WindowFrame frame(true);
    QQmlApplicationEngine engine;
    QQmlComponent component(&engine,QUrl(u"qrc:/qt/qml/LinuxShun/GesturesWindow.qml"_s));
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{u"editor"_s,QVariant::fromValue(&editor)},{u"frame"_s,QVariant::fromValue(&frame)}}));
    auto* window=qobject_cast<QQuickWindow*>(object.get());
    if (!window) {
        qCritical().noquote()<<component.errorString();
        return 1;
    }
    editor.setWindow(window);
    window->resize(1000,900);
    window->show();
    window->requestActivate();
    if (!QTest::qWaitForWindowActive(window)) {
        qCritical("Editor window is not active");
        return 2;
    }
    int recorded=0;
    for (int page=0;page<5;++page) {
        window->setProperty("page",page);
        QTest::qWait(150);
        auto* found=recorder(window->contentItem());
        if (!found) continue;
        QSignalSpy spy(found,SIGNAL(recorded(QString)));
        found->forceActiveFocus();
        QTest::keyClick(window,Qt::Key_F1);
        if (spy.size()==1 && spy.front().front().toString()==u"F1") ++recorded;
        else qCritical()<<"Recorder did not take F1 on page"<<page;
    }
    if (!problems.isEmpty()) qCritical().noquote()<<problems.join(u'\n');
    qInfo()<<"Recorders checked"<<recorded;
    return problems.isEmpty() && recorded ? 0 : 1;
}
