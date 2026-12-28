#include "Input.h"
#include "../RemoteInput.h"
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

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
            if (pointer) return again?u"鼠标动作连接中断，正在重连。"_s:u"鼠标动作没有授权。请重新打开“允许鼠标动作”，在系统的授权窗口里点允许。"_s;
            return again?u"键盘连接中断，正在重新连接。"_s:u"手势按键没有授权。请重新打开“允许手势按键”，在系统的授权窗口里点允许。"_s;
        };
        which=new RemoteInput(qGuiApp,path,pointer?RemoteInput::Capability::Pointer:RemoteInput::Capability::Keyboard,message);
        QObject::connect(which,&RemoteInput::failure,which,[notify,denied](const QString&,const QString& problem,bool again){
            if (notify) notify(problem.toStdWString());
            if (!again && denied) denied();
        });
    }
    which->enable(on);
}

// 主程序代发键鼠。请求在单独的线程上按顺序发出，动作不用停下来等应答。
class Hosted {
public:
    Hosted(HostInput call) : call(std::move(call)), worker([this]{run();}) {}
    ~Hosted()
    {
        canceled=true;
        { const std::lock_guard lock(mutex); }
        wake.notify_all();
        worker.join();
    }
    void post(const QJsonObject& request)
    {
        { const std::lock_guard lock(mutex); queue.push_back(request); }
        wake.notify_all();
    }
    void report(Notify notify) { const std::lock_guard lock(mutex); problem=std::move(notify); }
    void watch(std::function<void(const std::string&)> changed)
    {
        { const std::lock_guard lock(mutex); watcher=std::move(changed); last.clear(); queue.push_back({{u"op"_s,u"state"_s}}); }
        wake.notify_all();
    }
    std::atomic_bool keys=false,pointer=false;
private:
    void run()
    {
        std::unique_lock lock(mutex);
        while (!canceled) {
            if (queue.empty()) {
                // 设置窗口开着时跟着主程序的授权状态走。
                if (!wake.wait_for(lock,std::chrono::seconds(2),[this]{return canceled || !queue.empty();}) && watcher)
                    queue.push_back({{u"op"_s,u"state"_s}});
                continue;
            }
            const auto request=queue.front();
            queue.pop_front();
            lock.unlock();
            const auto reply=QJsonDocument::fromJson(QByteArray::fromStdString(
                call(QJsonDocument(request).toJson(QJsonDocument::Compact).toStdString(),&canceled))).object();
            lock.lock();
            if (canceled) break;
            answered(request,reply);
        }
    }
    void answered(const QJsonObject& request,const QJsonObject& reply)
    {
        const auto error=reply.value(u"error"_s).toObject().value(u"message"_s).toString();
        if (!error.isEmpty()) {
            const auto code=error.section(u':',0,0);
            // 占用和限速是一时的；松开失败说明本来就没按住。
            if (code!=u"occupied" && code!=u"not-held" && problem && (!told.isValid() || told.elapsed()>5000)) {
                told.start();
                const auto reason=error.section(u": "_s,1);
                problem((code==u"not-allowed"?u"这类动作没有被允许。请在手势设置的常规页打开对应开关。"_s
                    : code==u"locked"?u"屏幕已锁定，没有发送。"_s
                    : u"没能发送按键或鼠标动作。"_s+reason).toStdWString());
            }
        } else if (request.value(u"op"_s).toString()==u"state" && watcher) {
            const auto text=reply.value(u"reason"_s).toString().toStdString();
            if (text!=last) { last=text; watcher(text); }
        }
    }
    const HostInput call;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<QJsonObject> queue;
    std::atomic_bool canceled=false;
    Notify problem;
    std::function<void(const std::string&)> watcher;
    std::string last;
    QElapsedTimer told;
    std::thread worker;
};
std::unique_ptr<Hosted> hosted;
HostInput offered;
std::function<void(const std::string&)> stateWatcher;
bool keysSeen=false,pointerSeen=false;

// 开关在启动后从关到开才是用户的操作，这时才请求授权。
void allow(std::atomic_bool& wanted,bool& seen,bool on,Notify notify)
{
    hosted->report(notify);
    const bool before=wanted.exchange(on);
    if (std::exchange(seen,true) && on && !before) hosted->post({{u"op"_s,u"connect"_s}});
}
bool ask(const QJsonObject& request)
{
    hosted->post(request);
    return true;
}
}
void hostInput(HostInput call){offered=std::move(call);}
void watchHostInput(std::function<void(const std::string&)> changed)
{
    stateWatcher=std::move(changed);
    if (hosted) hosted->watch(stateWatcher);
}
void haltInput(bool on){if (hosted) hosted->post({{u"op"_s,u"halt"_s},{u"on"_s,on}});}
void openInputSettings(){if (hosted) hosted->post({{u"op"_s,u"show"_s}});}
namespace {
Hosted* broker()
{
    if (!hosted && offered) {
        hosted=std::make_unique<Hosted>(offered);
        if (stateWatcher) hosted->watch(stateWatcher);
    }
    return hosted.get();
}
}
void keyboard(bool on,Notify notify,std::function<void()> denied)
{
    if (broker()) allow(hosted->keys,keysSeen,on,notify);
    else enable(channel,false,on,notify,denied);
}
void keyboardPointer(bool on,Notify notify,std::function<void()> denied)
{
    if (broker()) allow(hosted->pointer,pointerSeen,on,notify);
    else enable(mouse,true,on,notify,denied);
}
void closeKeyboard()
{
    delete std::exchange(mouse,nullptr);
    delete std::exchange(channel,nullptr);
    hosted.reset();
    keysSeen=pointerSeen=false;
}
bool stroke(const QList<unsigned>& keys)
{
    if (keys.isEmpty()) return false;
    if (!hosted) return channel && channel->send(keys);
    QJsonArray codes;
    for (const auto key:keys) codes.append(int(key));
    return hosted->keys && ask({{u"op"_s,u"keys"_s},{u"keys"_s,codes}});
}
bool pointerStep(int x,int y)
{
    if (!hosted) return mouse && mouse->move(x,y);
    return hosted->pointer && ask({{u"op"_s,u"move"_s},{u"dx"_s,x},{u"dy"_s,y}});
}
bool pointerPress(int key,bool down,int ticks)
{
    if (!hosted) return mouse && mouse->click(key,down,ticks);
    if (!hosted->pointer && down) return false;
    return ask(ticks?QJsonObject{{u"op"_s,u"wheel"_s},{u"ticks"_s,ticks}}
        :QJsonObject{{u"op"_s,u"button"_s},{u"button"_s,key},{u"down"_s,down}});
}
bool canPoint(){return hosted?bool(hosted->pointer):mouse && mouse->available() && !mouse->isLocked();}
bool canPaste(){return hosted?bool(hosted->keys):channel && channel->available() && !channel->isLocked();}
}
