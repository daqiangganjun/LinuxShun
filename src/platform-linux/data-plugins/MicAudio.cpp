#include "AudioInput.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QTimer>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/props.h>
#include <cstring>
#include <mutex>
#include <map>
#include <thread>

namespace micfeedback {
namespace {
struct Node {
    std::string name,label,kind,app,icon;
    unsigned pid=0;
    bool muted=false;
    pw_node* proxy=nullptr;
    spa_hook hook{};
};
struct Link {uint32_t from,to;};
std::string field(const spa_dict* properties,const char* key)
{
    const char* value=properties?spa_dict_lookup(properties,key):nullptr;
    return value?value:"";
}
std::wstring wide(const std::string& text){return QString::fromStdString(text).toStdWString();}
}
class AudioInput::Impl {
public:
    LevelCallback level;
    StateCallback state;
    ConsumerCallback users;
    std::mutex lock;
    std::atomic_bool quit=false,paused=false,reconfigure=true;
    std::thread worker;
    std::wstring requested;
    DeviceRole role=DeviceRole::Console;
    std::vector<CaptureDevice> devices;
    ConsumerSummary summary;
    AudioStateInfo info;
    pw_main_loop* loop=nullptr;
    pw_context* context=nullptr;
    pw_core* core=nullptr;
    pw_registry* registry=nullptr;
    pw_stream* stream=nullptr;
    spa_hook globals{},streamHook{},connection{};
    std::map<unsigned,Node> nodes;
    std::map<unsigned,Link> links;
    std::atomic_bool disconnected=false;
    unsigned idle=0;
    Impl(LevelCallback l,StateCallback s,ConsumerCallback u):level(l),state(s),users(u)
    {
        worker=std::thread([this]{run();});
    }
    ~Impl(){quit=true;worker.join();}
    static void global(void* data,uint32_t id,uint32_t,const char* type,uint32_t version,const spa_dict* props)
    {
        auto* self=static_cast<Impl*>(data);
        if (!strcmp(type,PW_TYPE_INTERFACE_Link)) {
            self->links[id]={uint32_t(std::atoi(field(props,PW_KEY_LINK_OUTPUT_NODE).c_str())),
                             uint32_t(std::atoi(field(props,PW_KEY_LINK_INPUT_NODE).c_str()))};
            return;
        }
        if (strcmp(type,PW_TYPE_INTERFACE_Node)) return;
        auto& n=self->nodes[id];
        n.kind=field(props,PW_KEY_MEDIA_CLASS);
        n.name=field(props,PW_KEY_NODE_NAME);
        n.label=field(props,PW_KEY_NODE_DESCRIPTION);
        n.app=field(props,PW_KEY_APP_NAME);
        n.icon=field(props,PW_KEY_APP_ICON_NAME);
        n.pid=std::atoi(field(props,PW_KEY_APP_PROCESS_ID).c_str());
        if (n.kind!="Audio/Source") return;
        n.proxy=static_cast<pw_node*>(pw_registry_bind(self->registry,id,type,std::min(version,uint32_t(PW_VERSION_NODE)),0));
        if (!n.proxy) return;
        static const pw_node_events events=[] {
            pw_node_events e{};e.version=PW_VERSION_NODE_EVENTS;
            e.param=[](void* ptr,int,uint32_t,uint32_t,uint32_t,const spa_pod* value) {
                if (!value) return;
                if (auto prop=spa_pod_find_prop(value,nullptr,SPA_PROP_mute))
                    spa_pod_get_bool(&prop->value,&static_cast<Node*>(ptr)->muted);
            };
            return e;
        }();
        pw_node_add_listener(n.proxy,&n.hook,&events,&n);
        uint32_t prop=SPA_PARAM_Props;
        pw_node_subscribe_params(n.proxy,&prop,1);
    }
    static void remove(void* data,uint32_t id)
    {
        auto& self=*static_cast<Impl*>(data);
        self.links.erase(id);
        if (auto it=self.nodes.find(id);it!=self.nodes.end()) {
            if(it->second.proxy) pw_proxy_destroy(reinterpret_cast<pw_proxy*>(it->second.proxy));
            self.nodes.erase(it);
        }
    }
    static void sample(void* data)
    {
        auto& self=*static_cast<Impl*>(data);
        auto* block=pw_stream_dequeue_buffer(self.stream);
        if (!block) return;
        if (block->buffer->n_datas && !self.paused) {
            const auto& channel=block->buffer->datas[0];
            auto* chunk=channel.chunk;
            if (channel.data && chunk && chunk->offset<=channel.maxsize && chunk->size<=channel.maxsize-chunk->offset) {
                const auto* buf=static_cast<const char*>(channel.data)+chunk->offset;
                self.level(measureFloat32(reinterpret_cast<const float*>(buf),chunk->size/sizeof(float)),GetTickCount64());
            }
        }
        pw_stream_queue_buffer(self.stream,block);
    }
    void start(const std::wstring& choice,DeviceRole current)
    {
        auto props=pw_properties_new(PW_KEY_MEDIA_TYPE,"Audio",PW_KEY_MEDIA_CATEGORY,"Capture",
            PW_KEY_MEDIA_ROLE,current==DeviceRole::Console?"Production":"Communication",
            PW_KEY_NODE_NAME,"linuxshun.mic.feedback",PW_KEY_NODE_LATENCY,"480/48000",nullptr);
        if (!choice.empty()) pw_properties_set(props,PW_KEY_TARGET_OBJECT,QString::fromStdWString(choice).toUtf8());
        stream=pw_stream_new(core,"LinuxShunMicFeedback",props);
        if (!stream) return;
        static const pw_stream_events events=[] {
            pw_stream_events e{};e.version=PW_VERSION_STREAM_EVENTS;e.process=sample;return e;
        }();
        pw_stream_add_listener(stream,&streamHook,&events,this);
        uint8_t memory[1024];
        spa_pod_builder builder=SPA_POD_BUILDER_INIT(memory,sizeof memory);
        spa_audio_info_raw raw{.format=SPA_AUDIO_FORMAT_F32_LE,.rate=48000,.channels=1,.position={SPA_AUDIO_CHANNEL_MONO}};
        const spa_pod* format=spa_format_audio_raw_build(&builder,SPA_PARAM_EnumFormat,&raw);
        if (pw_stream_connect(stream,PW_DIRECTION_INPUT,PW_ID_ANY,pw_stream_flags(PW_STREAM_FLAG_MAP_BUFFERS|PW_STREAM_FLAG_AUTOCONNECT),&format,1)<0)
            closeStream();
    }
    void closeStream(){ if (stream) {pw_stream_destroy(stream);stream=nullptr;} }
    void publish(AudioStateInfo next,ConsumerSummary seen={},std::vector<CaptureDevice> inputs={})
    {
        bool signal,changed;
        {
            std::lock_guard guard(lock);
            signal=info.status!=next.status || info.deviceId!=next.deviceId || info.errorCode!=next.errorCode;
            changed=!summary.sameMetadata(seen);
            info=next;summary=seen;devices=std::move(inputs);
        }
        if (signal && state) state(next);
        if (changed && users) users(seen);
    }
    void refresh()
    {
        std::wstring choice;
        DeviceRole current;
        {std::lock_guard guard(lock);choice=requested;current=role;}
        std::vector<CaptureDevice> inputs;
        for (const auto& [id,n]:nodes) if (n.kind=="Audio/Source")
            inputs.push_back({wide(n.name),wide(n.label.empty()?n.name:n.label)});
        const bool missing=!choice.empty() && !std::ranges::any_of(inputs,[&](auto& d){return d.id==choice;});
        if (reconfigure.exchange(false) || paused || missing || inputs.empty()) closeStream();
        if (!stream && !paused && !missing && !inputs.empty()) start(choice,current);
        AudioStateInfo next;
        next.status=paused ? AudioStatus::Paused : missing ? AudioStatus::SelectedMissing : AudioStatus::NoDevice;
        std::vector<RawCaptureSession> sessions;
        if (stream) {
            auto state=pw_stream_get_state(stream,nullptr);
            auto own=pw_stream_get_node_id(stream);
            uint32_t source=PW_ID_ANY;
            for (auto& [id,link]:links) if (link.to==own) source=link.from;
            if (auto it=nodes.find(source);it!=nodes.end()) {
                auto& n=it->second;
                next.deviceName=wide(n.label.empty()?n.name:n.label);
                next.deviceId=wide(n.name);
                next.status=n.muted ? AudioStatus::Muted:AudioStatus::Active;
                idle=0;
                for (auto& d:inputs) if (choice.empty() && d.id==next.deviceId) {
                    d.isDefaultConsole=current==DeviceRole::Console;
                    d.isDefaultComms=current!=DeviceRole::Console;
                }
                for (auto& [id,link]:links) if (link.from==source && link.to!=own && nodes.contains(link.to)) {
                    auto& app=nodes.at(link.to);
                    if (app.kind!="Stream/Input/Audio") continue;
                    sessions.push_back({true,false,app.pid,wide(app.name),wide(app.name),wide(app.icon),
                        wide(app.app.empty()?app.name:app.app),false,!app.icon.empty()});
                }
            } else if (++idle>=12 || state==PW_STREAM_STATE_ERROR) {
                next.status=state==PW_STREAM_STATE_ERROR ? AudioStatus::Error:AudioStatus::NoDevice;
                closeStream();idle=0;
            } else next.status=AudioStatus::Starting;
        }
        publish(next,classifySessions(sessions,getpid()),std::move(inputs));
    }
    void run()
    {
        pw_init(nullptr,nullptr);
        while (!quit) {
            disconnected=false;
            loop=pw_main_loop_new(nullptr);
            if (loop) {
                pw_loop_enter(pw_main_loop_get_loop(loop));
                context=pw_context_new(pw_main_loop_get_loop(loop),nullptr,0);
            }
            if (context) core=pw_context_connect(context,nullptr,0);
            if (core) registry=pw_core_get_registry(core,PW_VERSION_REGISTRY,0);
            if (registry) {
                static const pw_registry_events events{PW_VERSION_REGISTRY_EVENTS,global,remove};
                static const pw_core_events coreEvents=[] {
                    pw_core_events e{};e.version=PW_VERSION_CORE_EVENTS;
                    e.error=[](void* ptr,uint32_t id,int,int res,const char*) {
                        auto self=static_cast<Impl*>(ptr);
                        if (id==PW_ID_CORE || res==-EPIPE) self->disconnected=true;
                        if (res==-EACCES || res==-EPERM) self->publish({AudioStatus::AccessDenied});
                    };
                    return e;
                }();
                pw_core_add_listener(core,&connection,&coreEvents,this);
                pw_registry_add_listener(registry,&globals,&events,this);
                auto last=GetTickCount64();
                while (!quit && !disconnected) {
                    const int result=pw_loop_iterate(pw_main_loop_get_loop(loop),75);
                    if (result<0 && result!=-EINTR) break;
                    if (reconfigure || GetTickCount64()-last>=250) { refresh(); last=GetTickCount64(); }
                }
            }
            closeStream();
            for (auto& [id,node]:nodes)
                if (node.proxy) pw_proxy_destroy(reinterpret_cast<pw_proxy*>(node.proxy));
            if (registry) pw_proxy_destroy(reinterpret_cast<pw_proxy*>(registry));
            if (core) pw_core_disconnect(core);
            if (context) pw_context_destroy(context);
            if (loop) {
                pw_loop_leave(pw_main_loop_get_loop(loop));
                pw_main_loop_destroy(loop);
            }
            registry=nullptr;core=nullptr;context=nullptr;loop=nullptr;
            nodes.clear();links.clear();idle=0;
            if (!quit) publish({AudioStatus::NoDevice});
            for (int i=0;!quit && i<10;i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
};
AudioInput::AudioInput(LevelCallback a,StateCallback b,ConsumerCallback c):m_impl(std::make_unique<Impl>(a,b,c)) {}
AudioInput::~AudioInput()=default;
void AudioInput::setPaused(bool on){m_impl->paused=on;m_impl->reconfigure=true;}
bool AudioInput::paused()const noexcept{return m_impl->paused;}
void AudioInput::setRole(DeviceRole role){std::lock_guard guard(m_impl->lock);m_impl->role=role;m_impl->reconfigure=true;}
void AudioInput::setDeviceId(const std::wstring& id){std::lock_guard guard(m_impl->lock);m_impl->requested=id;m_impl->reconfigure=true;}
std::vector<CaptureDevice> AudioInput::listDevices()const{std::lock_guard guard(m_impl->lock);return m_impl->devices;}
AudioStateInfo AudioInput::state()const{std::lock_guard guard(m_impl->lock);return m_impl->info;}
ConsumerSummary AudioInput::consumers()const{std::lock_guard guard(m_impl->lock);return m_impl->summary;}
}
