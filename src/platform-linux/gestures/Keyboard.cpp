#include "Input.h"
#include "../RemoteInput.h"
#include <QGuiApplication>

using namespace Qt::StringLiterals;
namespace desktop {
namespace {
using ws::RemoteInput;
RemoteInput *channel=nullptr,*mouse=nullptr;
void enable(RemoteInput*& which,bool pointer,bool on,Notify notify,std::function<void()> denied)
{
    if (!which) {
        const auto path=qEnvironmentVariable("WS_DATA_DIR")+(pointer?u"/pointer.restore"_s:u"/gestures.restore"_s);
        auto message=[pointer](bool again) {
            if (pointer) return again?u"鼠标动作连接中断，正在重连。"_s:u"鼠标动作没有授权。请重新打开“允许鼠标动作”，在系统的“远程控制”窗口里点允许。"_s;
            return again?u"键盘连接中断，正在重新连接。"_s:u"手势按键没有授权。请重新打开“允许手势按键”，在系统的“远程控制”窗口里点允许。"_s;
        };
        which=new RemoteInput(qGuiApp,path,pointer?RemoteInput::Capability::Pointer:RemoteInput::Capability::Keyboard,message);
        QObject::connect(which,&RemoteInput::failure,which,[notify,denied](const QString&,const QString& problem,bool again){
            if (notify) notify(problem.toStdWString());
            if (!again && denied) denied();
        });
    }
    which->enable(on);
}
}
void keyboard(bool on,Notify notify,std::function<void()> denied){enable(channel,false,on,notify,denied);}
void keyboardPointer(bool on,Notify notify,std::function<void()> denied){enable(mouse,true,on,notify,denied);}
void closeKeyboard()
{
    delete std::exchange(mouse,nullptr);
    delete std::exchange(channel,nullptr);
}
bool stroke(const QList<unsigned>& keys){return channel && !keys.isEmpty() && channel->send(keys);}
bool pointerStep(int x,int y){return mouse && mouse->move(x,y);}
bool pointerPress(int key,bool down,int ticks){return mouse && mouse->click(key,down,ticks);}
bool canPoint(){return mouse && mouse->available() && !mouse->isLocked();}
bool canPaste(){return channel && channel->available() && !channel->isLocked();}
}
