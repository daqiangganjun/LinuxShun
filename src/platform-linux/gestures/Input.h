#pragma once
#include "Runtime.h"
#include <atomic>
#include <QThread>

namespace desktop {
bool nestedDevice();
struct Hooks {
    std::function<bool(WPARAM,const MSLLHOOKSTRUCT&)> input;
    std::function<void()> reset,abort,drag;
    std::function<void(UINT_PTR)> timer;
    std::function<int()> mask;
};
struct Window {
    QByteArray uuid;
    QString app;
    quint32 pid;
    QRect rect;
    bool fullscreen,usable;
};
struct View {
    QMap<HWND,Window> windows;
    QVector<HWND> stacking;
    HWND active=nullptr;
    QList<QRect> screens;
    int doubleTime=400,doubleDistance=5;
    bool initialized=false;
};
struct Shared {
    std::atomic<std::shared_ptr<const View>> view;
    std::array<std::atomic_bool,256> keys{};
    std::atomic<uint64_t> position=0,guiBeat=0,lastPointer=0;
    std::atomic_bool locked=false,emergency=false;
    std::atomic<unsigned> epoch=1;
    std::atomic<HWND> hit=nullptr;
};
using InputContext=std::shared_ptr<Shared>;
using Response=std::function<void(QString)>;
QObject* startInput(InputContext shared,Hooks hooks,Response feedback,std::function<void()> cancel);
void inputDevice(QObject* input,QString id,bool retry=false);
void emergencyStop(QObject* input);
void stopInput(QObject* input);
void waitInput();
void abortOn(QObject*);
void abortInput();
void waitForDrag(gestures::MouseButton);
std::optional<UINT_PTR> hookTimer(UINT_PTR id,UINT ms);
std::shared_ptr<const View> view();
void beginStop();
void waitActions();
unsigned epoch();
void switchWindow(QString name);
void powerCall(QString method);
void setBarVisible(bool);
void actionFailed(const QString& stage,const QString& help);
void onActivated(HWND,std::function<void()> fn);
void buttonEvent(HWND target,bool pressed,POINT pt);
void invalidateSelection();
unsigned selectionVersion(HWND target);
void dismissBar();
void runAction(std::function<void()> job);
void error(const QString& message);
void postUi(std::function<void()> fn);
enum class Move {Queued,Submitted,Active,Finished};
using MoveRequest=std::shared_ptr<std::atomic<Move>>;
void requestMove(HWND target,MoveRequest request);
void startMove(HWND target);
void power(gestures::Builtin action);
void type(HWND root,const std::wstring& text);
void pointerAction(gestures::Builtin action,POINT origin,HWND root);
void keyboardPointer(bool on,Notify notify,std::function<void()> denied);
bool pointerStep(int x,int y);
bool pointerPress(int button,bool pressed,int wheel);
bool canPaste();
bool canPoint();
void pasteText(const QString& text,HWND target);
int holdPaste(const QString& token);
}
