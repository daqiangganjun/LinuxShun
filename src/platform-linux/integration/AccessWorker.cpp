#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QFileInfo>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <iostream>
#include <optional>

using namespace Qt::StringLiterals;
namespace {
// AT-SPI 的 Role 编号和 StateType 位序，与桌面语言无关。
enum Role : uint {
    CheckBox=7, Dialog=16, FileChooser=19, Frame=23, List=31, Menu=33, MenuBar=34, Table=55,
    Text=61, Tree=65, TreeTable=66, Web=95
};
enum State : uint {
    Active=1u<<1, Editable=1u<<7, Enabled=1u<<8, Focused=1u<<12, Selected=1u<<23, Sensitive=1u<<24, Showing=1u<<25
};
const auto accessible=u"org.a11y.atspi.Accessible"_s;
const auto properties=u"org.freedesktop.DBus.Properties"_s;
const auto text=u"org.a11y.atspi.Text"_s;
const auto root=u"/org/a11y/atspi/accessible/root"_s;

struct Node {
    const QDBusConnection* bus;
    QString service;
    QString path;

    QVariantList call(const QString& iface,const QString& method,const QVariantList& args={}) const
    {
        auto request=QDBusMessage::createMethodCall(service,path,iface,method);
        request.setArguments(args);
        const int timeout=path==root && method==u"GetChildren" ? 215 : 120;
        const auto response=bus->call(request,QDBus::Block,timeout);
        return response.type()==QDBusMessage::ReplyMessage ? response.arguments() : QVariantList{};
    }
    QString property(const QString& name) const
    {
        return call(properties,u"Get"_s,{accessible,name}).value(0).value<QDBusVariant>().variant().toString();
    }
    QString id() const { return property(u"AccessibleId"_s); }
    uint role() const { return call(accessible,u"GetRole"_s).value(0).toUInt(); }
    bool has(uint mask) const
    {
        const auto bits=qdbus_cast<QList<uint>>(call(accessible,u"GetState"_s).value(0));
        return (bits.value(0)&mask)==mask;
    }
    std::optional<Node> child(const QDBusArgument& ref,bool registry=false) const
    {
        QString name;
        QDBusObjectPath object;
        ref.beginStructure();
        ref >> name >> object;
        ref.endStructure();
        if ((!registry && name!=service) || !name.startsWith(u':') || !object.path().startsWith(u"/org/")) return {};
        return Node{bus,name,object.path()};
    }
    QList<Node> children(bool registry=false) const
    {
        QList<Node> result;
        const auto array=call(accessible,u"GetChildren"_s).value(0).value<QDBusArgument>();
        if (array.currentSignature()!=u"a(so)") return result;
        array.beginArray();
        while (!array.atEnd() && result.size()<(registry ? 1024 : 96))
            if (auto item=child(array,registry)) result.append(*item);
        array.endArray();
        return result;
    }
    // 只走单个窗口的结构，文件列表、网页、菜单等不向下枚举。
    template<class Visit> void walk(Visit visit) const
    {
        struct Step { Node node; int depth; QStringList parents; };
        QList<Step> queue{{*this,0,{}}};
        for (int i=0; i<queue.size() && i<600; ++i) {
            auto [node,depth,parents]=queue.at(i);
            const auto role=node.role();
            if (!role) continue;
            const auto id=node.id();
            if (visit(node,role,id,parents)) return;
            if (depth>=17 || queue.size()>=600 || role==List || role==Tree || role==TreeTable
                || role==Table || role==Menu || role==MenuBar || role==Web) continue;
            if (role==FileChooser && depth) parents.append(u"file-chooser-widget"_s);
            if (!id.isEmpty()) parents.append(id);
            for (const auto& sub : node.children()) queue.append({sub,depth+1,parents});
        }
    }
};

QString folder(const Node& view)
{
    const auto description=view.property(u"Description"_s);
    const auto offset=description.indexOf(u"file:///");
    if (offset<0) return {};
    auto path=description.mid(offset+7);
    if (!QFileInfo(path).isDir()) path=QUrl::fromPercentEncoding(path.toUtf8());
    return QFileInfo(path).isDir() ? path : QString();
}

QJsonObject dolphin(const Node& window, bool selected)
{
    QJsonObject result{{u"kind"_s,u"dolphin"_s},{u"window"_s,window.path}};
    if (!selected) return result;
    window.walk([&](const Node& view,uint,const QString& id,const QStringList&) {
        if (!id.endsWith(u".DolphinView") || !view.has(Focused)) return false;
        view.walk([&](const Node& list,uint,const QString& name,const QStringList&) {
            if (!name.endsWith(u".DolphinItemListView") || !list.has(Active)) return false;
            const auto ref=list.call(u"org.a11y.atspi.Selection"_s,u"GetSelectedChild"_s,{0}).value(0).value<QDBusArgument>();
            if (ref.currentSignature()!=u"(so)") return true;
            const auto entry=list.child(ref);
            if (!entry || !entry->has(Selected)) return true;
            const auto base=folder(list);
            const auto leaf=entry->property(u"Name"_s);
            if (base.isEmpty() || leaf.isEmpty() || leaf.contains(u'/') || leaf==u"." || leaf==u"..") return true;
            const auto path=QDir(base).filePath(leaf);
            if (QFileInfo::exists(path) && view.has(Focused) && window.has(Active)) result.insert(u"path"_s,path);
            return true;
        });
        return true;
    });
    return result;
}

QString kindOf(const Node& window,uint role,bool discovery)
{
    if (role==FileChooser) return u"gtk"_s;
    if (role!=Dialog) return {};
    const auto id=window.id();
    if (id==u"GtkFileChooserDialog") return u"gtk"_s;
    // KDE 选文件夹用的是另一个窗口：一棵目录树和下面的路径框。
    if (id.endsWith(u".KDirSelectDialog")) return u"kdedir"_s;
    if (discovery && id.endsWith(u".KDEPlatformFileDialog")) return u"kde"_s;
    bool kde=false;
    window.walk([&](const Node&,uint,const QString& id,const QStringList&) {
        return kde=id.split(u'.').contains(u"KFileWidget"_s);
    });
    return kde ? u"kde"_s : QString();
}

// 路径框和文件名框靠结构里的类名认，与界面语言无关。
bool kdeField(const QString& kind,const QString& into,const QString& id)
{
    if (kind==u"kdedir") return id.endsWith(u".KDirSelectDialog.QSplitter.QWidget.QWidget.KHistoryComboBox.KLineEdit");
    if (into==u"name") return id.contains(u".KFileWidget.") && !id.contains(u".KUrlNavigator.")
        && id.endsWith(u".QWidget.KUrlComboBox.KLineEdit");
    return id.contains(u".KFileWidget.") && id.endsWith(u".KUrlNavigator.KUrlComboBox.KLineEdit");
}

// 对话框刚出现时读一次：是不是另存为，现在在哪个文件夹。
void describe(const Node& window,const QString& kind,QJsonObject& result)
{
    bool save=false;
    QString current;
    const bool gtk4=window.id()==u"GtkFileChooserDialog";
    window.walk([&](const Node& node,uint role,const QString& id,const QStringList& parents) {
        if (kind==u"gtk") {
            // GTK 另存为的文件名框摆在外面；打开和选文件夹没有可见的输入框。
            if (role==Text && node.has(Editable|Showing)
                && (gtk4 ? parents.contains(u"headerbar"_s) : !parents.contains(u"file-chooser-widget"_s))) save=true;
            return false;
        }
        // “自动选择扩展名”只在另存为里有文字。
        if (role==CheckBox && id.contains(u".KFileWidget.") && id.endsWith(u".QWidget.QCheckBox"))
            save=!node.property(u"Name"_s).isEmpty();
        if (role==Text && kdeField(kind,u"directory"_s,id)) {
            auto path=node.call(text,u"GetText"_s,{0,-1}).value(0).toString();
            if (path.startsWith(u"file://"_s)) path=QUrl(path).toLocalFile();
            if (QFileInfo(path).isDir()) current=QDir::cleanPath(path);
        }
        return false;
    });
    result.insert(u"save"_s,save);
    result.insert(u"current"_s,current);
}

// 直接写进 KDE 对话框里指定的输入框。要接着按回车的，先确认焦点确实落在它上面。
QJsonObject put(const Node& window,const QJsonObject& query,const QJsonObject& result)
{
    const auto kind=result.value(u"kind"_s).toString();
    const auto into=query.value(u"into"_s).toString();
    std::optional<Node> field;
    window.walk([&](const Node& node,uint role,const QString& id,const QStringList&) {
        if (role!=Text || !kdeField(kind,into,id) || !node.has(Editable|Enabled)) return false;
        field=node;
        return true;
    });
    if (!field || !window.has(Active)) return {{u"waiting"_s,true}};
    const bool focus=query.value(u"focus"_s).toBool();
    if (focus && !field->has(Focused)) {
        field->call(u"org.a11y.atspi.Component"_s,u"GrabFocus"_s);
        if (!field->has(Focused)) return {{u"waiting"_s,true}};
    }
    const auto value=query.value(u"text"_s).toString();
    if (!field->call(u"org.a11y.atspi.EditableText"_s,u"SetTextContents"_s,{value}).value(0).toBool()) return {};
    const auto updated=field->call(text,u"GetText"_s,{0,-1}).value(0);
    if (!updated.isValid() || updated.toString()!=value || !window.has(Active) || (focus && !field->has(Focused))) return {};
    return result;
}

QJsonObject edit(const Node& window,const QJsonObject& query,QJsonObject result)
{
    const bool kde=result.value(u"kind"_s).toString()==u"kde";
    const bool gtk4=window.id()==u"GtkFileChooserDialog";
    const auto required=Focused|Editable|(gtk4 ? Sensitive : Enabled);
    std::optional<Node> field;
    bool filename=false, ambiguous=false, header=false, files=false;
    bool inChooser=false;
    window.walk([&](const Node& node,uint role,const QString& id,const QStringList& parents) {
        if (id==u"browse_header_stack") header=true;
        if (id==u"browse_files_stack") files=true;
        if (role==FileChooser && node.path!=window.path) inChooser=true;
        if (role!=Text || !node.has(required)) return false;
        if (field) { ambiguous=true; return true; }
        if (kde) {
            if (!id.contains(u".KFileWidget.") || !id.endsWith(u".KUrlNavigator.KUrlComboBox.KLineEdit")) return false;
        } else if (gtk4) {
            filename=parents.contains(u"headerbar"_s);
            if (!filename && !parents.contains(u"location_entry_box"_s)) return false;
        } else {
            const auto attrs=qdbus_cast<QMap<QString,QString>>(node.call(accessible,u"GetAttributes"_s).value(0));
            filename=!parents.contains(u"file-chooser-widget"_s);
            if (!filename && !attrs.contains(u"placeholder-text"_s)) return false;
        }
        field=node;
        return false;
    });
    if (ambiguous) return {};
    if (!field || (!kde && (gtk4 ? !header || !files : !inChooser))) {
        if (!query.contains(u"restore"_s) && window.has(Active)) return {{u"waiting"_s,true}};
        return {};
    }
    auto read=[&] { return field->call(text,u"GetText"_s,{0,-1}).value(0); };
    if (filename) {
        const auto prior=read();
        if (!prior.isValid()) return {};
        result.insert(u"filename"_s,prior.toString());
        result.insert(u"field"_s,field->path);
    }
    if (query.contains(u"restore"_s)) {
        if (!filename || query.value(u"restore"_s).toString()!=field->path) return {};
        const auto previous=result.value(u"filename"_s).toString();
        // 地址还原样留着，说明 GTK 尚未处理回车。
        if (previous==query.value(u"entered"_s).toString() && !previous.isEmpty()) return {{u"waiting"_s,true}};
        if (!previous.isEmpty()) {
            // GTK 有时会把唯一子目录自动补全并全选，不能覆盖手动输入。
            if (!previous.endsWith(u'/') || field->call(text,u"GetNSelections"_s).value(0).toInt()!=1) return {};
            auto selection=field->call(text,u"GetSelection"_s,{0});
            if (selection.size()!=2 || selection.at(0).toInt()!=0 || selection.at(1).toInt()!=previous.toUcs4().size()) return {};
        }
    }
    const auto value=query.value(u"text"_s).toString();
    if (!window.has(Active) || !field->has(required)) return {};
    if (!field->call(u"org.a11y.atspi.EditableText"_s,u"SetTextContents"_s,{value}).value(0).toBool()) return {};
    const auto updated=read();
    if (!updated.isValid() || updated.toString()!=value || !field->has(Focused) || !window.has(Active)) return {};
    return result;
}

class Inspector {
    QDBusConnection bus;
    QHash<QString,uint> pids;
public:
    explicit Inspector(const QString& address) : bus(QDBusConnection::connectToBus(address,u"access"_s)) {}
    QJsonObject inspect(const QJsonObject& query)
    {
        if (!bus.isConnected()) return {};
        const auto pid=query.value(u"pid"_s).toInteger();
        if (pid<=0) return {};
        const Node registry{&bus,u"org.a11y.atspi.Registry"_s,root};
        if (pids.size()>1024) pids.clear();
        const auto apps=registry.children(true);
        std::optional<Node> active;
        for (const auto& app : apps) {
            if (!pids.contains(app.service)) {
                auto reply=bus.interface()->servicePid(app.service);
                if (!reply.isValid()) continue;
                pids.insert(app.service,reply.value());
            }
            if (pids.value(app.service)!=pid) continue;
            for (const auto& window : app.children()) {
                if (!window.has(Active)) continue;
                if (active) return {};
                active=window;
            }
        }
        if (!active) return {};
        const auto& window=*active;
        const auto role=window.role();
        if (role==Frame && window.id().startsWith(u"QApplication.Dolphin#")
            && Node{&bus,window.service,root}.id()==u"org.kde.dolphin")
            return dolphin(window,query.value(u"selection"_s).toBool());
        const auto kind=kindOf(window,role,query.size()==1);
        if (kind.isEmpty()) {
            if (!role || role==Frame || role==Dialog) return {};
            return {{u"unrelated"_s,true}};
        }
        QJsonObject result{{u"kind"_s,kind},{u"window"_s,window.path}};
        if (query.contains(u"window"_s) && (query.value(u"window"_s)!=result.value(u"window"_s)
            || query.value(u"kind"_s)!=result.value(u"kind"_s))) return {};
        if (query.contains(u"directory"_s) && !QFileInfo(query.value(u"directory"_s).toString()).isDir()) return {};
        if (query.contains(u"into"_s)) return put(window,query,result);
        if (query.contains(u"text"_s)) return edit(window,query,result);
        if (query.size()==1) describe(window,kind,result);
        if (query.contains(u"folders"_s)) {
            QJsonArray paths;
            const auto managers=query.value(u"folders"_s).toArray();
            // 途中任何一次查询超时都会漏掉整个窗口，一个目录也没取到时再走一遍。
            for (int attempt=0; attempt<2 && paths.isEmpty() && !managers.isEmpty(); ++attempt) for (const auto& app : apps) {
                if (!managers.contains(qint64(pids.value(app.service))) || app.id()!=u"org.kde.dolphin") continue;
                for (const auto& frame : app.children()) {
                    if (frame.role()!=Frame) continue;
                    frame.walk([&](const Node& node,uint,const QString& id,const QStringList&) {
                        if (id.endsWith(u".DolphinItemListView")) {
                            const auto directory=folder(node);
                            if (!directory.isEmpty()) paths.append(directory);
                        }
                        return paths.size()>=5;
                    });
                }
            }
            result.insert(u"folders"_s,paths);
        }
        if (query.contains(u"recent"_s)) {
            QJsonArray paths;
            for (const auto& entry : query.value(u"recent"_s).toArray()) {
                const auto path=entry.toString();
                if (!path.startsWith(u'/') || path.contains(QChar::Null)) continue;
                const QFileInfo info(path);
                const auto directory=info.isDir() ? path : info.absolutePath();
                if (QFileInfo(directory).isDir()) paths.append(directory);
            }
            result.insert(u"recent"_s,paths);
        }
        return result;
    }
};
}

int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    const auto call=QDBusMessage::createMethodCall(u"org.a11y.Bus"_s,u"/org/a11y/bus"_s,u"org.a11y.Bus"_s,u"GetAddress"_s);
    QDBusReply<QString> address=QDBusConnection::sessionBus().call(call,QDBus::Block,500);
    if (!address.isValid() || address.value().isEmpty()) return 2;
    Inspector inspector(address.value());
    for (std::string line; std::getline(std::cin,line);) {
        const auto result=inspector.inspect(QJsonDocument::fromJson(QByteArray::fromStdString(line)).object());
        const auto json=QJsonDocument(result).toJson(QJsonDocument::Compact);
        std::cout.write(json.constData(),json.size()) << std::endl;
    }
}
