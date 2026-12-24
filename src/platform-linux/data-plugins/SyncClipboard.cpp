#include "ClipboardWin.h"
#include "Clipboard.h"
#include <QBuffer>
#include <QImage>
#include <QUrl>
namespace shunsync {
namespace {
std::optional<Copied> selection(bool local)
{
    const auto data=ws::capture::readSelection({},{},true);
    if (data.bytes.isEmpty() || data.origin==u"sync:secret" || (local && data.origin==u"sync:local")) return {};
    Copied c;
    if (data.mime.startsWith("text/plain")) c.text=data.bytes.toStdString();
    else if (data.mime.startsWith("image/")) {
        auto image=QImage::fromData(data.bytes);
        QBuffer encoded;
        if (!encoded.open(QIODevice::WriteOnly) || !image.save(&encoded,"PNG")) return {};
        c.kind=Copied::Kind::Image;
        c.png=encoded.data().toStdString();
        c.width=image.width();
        c.height=image.height();
    } else if (data.mime=="text/uri-list") {
        c.kind=Copied::Kind::Files;
        for (auto& line:data.bytes.split('\n')) {
            auto url=QUrl::fromEncoded(line.trimmed());
            if (url.isLocalFile() && url.host().isEmpty()) c.files.push_back(url.toLocalFile().toStdWString());
        }
        if (c.files.empty()) return {};
    } else return {};
    return c;
}
}
ClipboardWin::ClipboardWin(CopiedHandler copied,std::function<void(const std::string&)> log,std::function<bool()> wanted)
    :m_copied(std::move(copied)),m_log(std::move(log)),m_wanted(std::move(wanted)) {}
ClipboardWin::~ClipboardWin(){stop();}
bool ClipboardWin::start()
{
    if (!qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) return false;
    stopping=false;
    m_thread=std::thread([this] {
        auto last=ws::capture::clipboardSequence();
        while (!stopping) {
            std::this_thread::sleep_for(std::chrono::milliseconds(75));
            auto current=ws::capture::clipboardSequence();
            if (current==last) continue;
            last=current;
            if (!watching || (m_wanted && !m_wanted())) continue;
            if (auto copy=selection(true);copy && watching && !stopping && last==ws::capture::clipboardSequence()) m_copied(std::move(*copy));
        }
    });
    return true;
}
void ClipboardWin::stop(){ stopping=true;if (m_thread.joinable()) m_thread.join(); }
void ClipboardWin::setWatching(bool on){watching=on;}
std::optional<Copied> ClipboardWin::current(){return selection(false);}
bool ClipboardWin::putText(const std::string& text,const std::string&){return ws::capture::copySync('T',QByteArray::fromStdString(text));}
bool ClipboardWin::putImage(const Bytes& png,const std::string&){return ws::capture::copySync('I',QByteArray::fromStdString(png));}
bool ClipboardWin::putFiles(const std::vector<std::wstring>& paths,const std::string&)
{
    QByteArray urls;
    for (const auto& path:paths) urls+=QUrl::fromLocalFile(QString::fromStdWString(path)).toEncoded()+"\r\n";
    return ws::capture::copySync('F',urls);
}
bool ClipboardWin::putSecret(const std::string& text){return ws::capture::copySync('S',QByteArray::fromStdString(text));}
}
