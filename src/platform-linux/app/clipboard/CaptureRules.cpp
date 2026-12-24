#include "CaptureRules.h"
#include "ClipMisread.h"
#include "Formats.h"
#include "PosixPath.h"
#include <QBuffer>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>
#include <QUrl>
#include <cstring>

using namespace Qt::StringLiterals;
namespace ws::clipmime {
namespace {
using SIZE_T = size_t;
constexpr bool FALSE = false;
#include "clipLimits.inc"
#include "trimNuls.inc"

// 数字仅为本次适配的格式表下标，Windows 专有介质在 Wayland 上不声明。
enum Format : UINT { None, CF_UNICODETEXT, CF_HDROP, CF_DIB, CF_DIBV5, CF_ENHMETAFILE,
    Html,Rtf,Gif,Png,Jpeg,Bmp,Math,MathPresentation,Chromium,Firefox,Office,Descriptor,Wps };
struct FormatIds {
    static constexpr UINT html=Html,rtf=Rtf,mathMl=Math,chromiumData=Chromium,firefoxData=Firefox,
        officeTable=Office,wpsDocument=Wps,native=None,objectDescriptor=None,embeddedObject=None,embedSource=None;
};
struct Mime {
    Format code;
    QByteArray type;
    QString registered;
};
const QList<Mime> formats {
    {CF_UNICODETEXT,"text/plain;charset=utf-8",{}},{CF_UNICODETEXT,"text/plain;charset=UTF-8",{}},
    {CF_UNICODETEXT,"text/plain",{}},{CF_UNICODETEXT,"UTF8_STRING",{}},
    {CF_HDROP,"text/uri-list",{}},{CF_HDROP,"x-special/gnome-copied-files",{}},
    {Html,"text/html",u"HTML Format"_s},{Html,"text/html;charset=utf-8",u"HTML Format"_s},
    {Rtf,"text/rtf",u"Rich Text Format"_s},{Rtf,"application/rtf",u"Rich Text Format"_s},
    {Math,"application/mathml+xml",u"MathML"_s},{MathPresentation,"application/mathml-presentation+xml",u"MathML Presentation"_s},
    {Chromium,"chromium/x-web-custom-data",u"Chromium Web Custom MIME Data Format"_s},
    {Firefox,"application/x-moz-custom-clipdata",u"application/x-moz-custom-clipdata"_s},
    {Office,"application/x-openoffice-sylk;windows_formatname=\"Sylk\"",u"Art::Table ClipFormat"_s},
    {Wps,"application/x-kingsoft-wps",u"Kingsoft WPS 9.0 Format"_s},
    {Descriptor,"application/x-kingsoft-descriptor",u"Kingsoft Data Descriptor"_s},
    {Gif,"image/gif",{}},{Png,"image/png",{}},{Jpeg,"image/jpeg",{}},{Bmp,"image/bmp",{}}
};
QString registeredName(UINT id)
{
    for (const auto& f : formats) if (f.code == id) return f.registered;
    return {};
}
const QList<UINT>& imageFormats()
{
    static const QList<UINT> ids{Gif,Png,Jpeg,Bmp};
    return ids;
}
#include "clipNames.inc"

struct Reader {
    using Formats = FormatIds;
    FormatIds f;
    QMap<UINT,QByteArray> bytes;
    QSet<UINT> excess;
    QStringList local, locations;
    QString words;
    const ClipboardWatcher::Options& options;
    ClipboardWatcher::Callbacks m_callbacks;
    ClipCapture capture;
    QString openedOwnerExe;
    QJsonObject diagnostic;

    explicit Reader(const ClipboardWatcher::Options& options) : options(options) {}
    bool available(UINT id) const { return bytes.contains(id) || excess.contains(id); }
    UINT nextFormat(UINT after) const
    {
        for (UINT id=after+1;id<=Wps;++id) if (available(id)) return id;
        return None;
    }
    QByteArray readBytes(UINT id, SIZE_T limit, bool* large=nullptr, bool* =nullptr) const
    {
        auto data=bytes.value(id);
        if (excess.contains(id) || size_t(data.size())>limit) {
            if (large) *large=true;
            return {};
        }
        return data;
    }
    QString readText(qint64* tooBig,QJsonObject&,bool*) const
    {
        if (words.size()>kMaxText || excess.contains(CF_UNICODETEXT)) {
            *tooBig=std::max(2*words.size(),2*kMaxText+2);
            return {};
        }
        return words;
    }
    QStringList readFiles(bool*) const { return local; }
    template<typename T> static auto timedRead(QStringView,T fn,UINT =0) { return fn(); }
    static bool equationClass(const QByteArray&) { return false; }
    static QByteArray metafileBits(SIZE_T,bool*) { return {}; }
#include "clipObjects.inc"
#include "clipKeep.inc"
    void choose()
    {
        QList<ClipFormat> keptFormats;
        qint64 tooBig=0;
        bool refused=false;
        const bool hasText=!words.trimmed().isEmpty() || excess.contains(CF_UNICODETEXT);
#include "clipTextRules.inc"
        if (wantPicture) {
#include "clipImageRead.inc"
                picture=decodeClipImage(std::move(bytes));
                imageTooBig |= picture.tooBig;
                if (!picture.firstFrame.isNull() || !remaining) break;
            }
        }
#include "clipPack.inc"
#include "clipResult.inc"
        if (capture.kind==ClipKind::Files) capture.text=posix::fileList(local);
        if (capture.text.isEmpty() && capture.imageData.isEmpty()) return;
        if (capture.hash.isEmpty()) capture.hash=clipHash(capture.kind,capture.text);
    }

    void load(const clipmime::Formats& data,const QSet<QByteArray>& large)
    {
        for (const auto& mime : formats) {
            if (large.contains(mime.type)) excess.insert(mime.code);
            if (data.contains(mime.type) && !bytes.contains(mime.code)) bytes.insert(mime.code,data.value(mime.type));
        }
        words=textOf(data);
        const QByteArray urls=bytes.value(CF_HDROP);
        bool remote=false;
        for (auto line : urls.split('\n')) {
            if (line.endsWith('\r')) line.chop(1);
            if (line.isEmpty() || line.startsWith('#') || line=="copy" || line=="cut") continue;
            const auto url=QUrl::fromEncoded(line,QUrl::StrictMode);
            if (!url.isValid() || url.scheme().isEmpty() || locations.size()>=10000) {
                local.clear();
                locations.clear();
                break;
            }
            auto file=url.toLocalFile();
            locations.append(url.toString(QUrl::FullyEncoded));
            if (!url.isLocalFile() || !url.host().isEmpty() || !file.startsWith(u'/') || file.contains(QChar::Null))
                remote=true;
            else local.append(file);
        }
        if (remote) {
            local.clear();
            if (words.isEmpty() && !available(Html)) words=locations.join(u'\n');
        }
        if (words.trimmed().isEmpty() && !available(Html) && available(Rtf)) {
            doctext::DocText text;
            extract::Writer writer(text,4*kMaxText);
            if (extract::extractRtf(bytes.value(Rtf).toStdString(),writer,1252)==extract::Status::Ok) {
                writer.finish();
                if (text.truncated) excess.insert(CF_UNICODETEXT);
                else words=QString::fromStdString(text.text).trimmed();
            }
        }
    }
};
}

QList<QByteArray> wanted(const QList<QByteArray>& types,bool plain,bool images)
{
    QList<QByteArray> result;
    QSet<UINT> taken;
    for (const auto& mime : formats) {
        if ((plain && mime.code!=CF_UNICODETEXT) || (!images && imageFormats().contains(mime.code))) continue;
        if (types.contains(mime.type) && !taken.contains(mime.code)) {
            result.append(mime.type);
            taken.insert(mime.code);
        }
    }
    return result;
}

QString textOf(const Formats& data)
{
    for (const auto& mime : formats)
        if (mime.code==CF_UNICODETEXT && data.contains(mime.type))
            return QString::fromUtf8(withoutTrailingNuls(data.value(mime.type)));
    return {};
}

ClipCapture capture(const Formats& data,const QSet<QByteArray>& oversized,
    const ClipboardWatcher::Options& options,const QString& app,qint64& skipped)
{
    Reader reader(options);
    reader.openedOwnerExe=app;
    reader.m_callbacks.skippedTooBig=[&](qint64 size){ skipped=std::max<qint64>(size,1); };
    reader.load(data,oversized);
    reader.choose();
    if (skipped) return {};
    auto result=std::move(reader.capture);
    if (!reader.locations.isEmpty() && reader.local.isEmpty() && !result.text.isEmpty()) {
        auto kept=unpackClipFormats(result.formats);
        kept.append({u"text/uri-list"_s,reader.locations.join(u"\r\n"_s).toUtf8()+"\r\n"});
        result.formats=packClipFormats(kept);
    }
    result.source=app;
    result.sourcePath=app;
    if (!app.isEmpty() && !app.contains(u'/')) {
        auto id=app.endsWith(u".desktop") ? app : app+u".desktop"_s;
        const auto file=QStandardPaths::locate(QStandardPaths::ApplicationsLocation,id);
        if (!file.isEmpty()) {
            QSettings desktop(file,QSettings::IniFormat);
            desktop.beginGroup(u"Desktop Entry"_s);
            const auto locale=QLocale().name();
            for (const auto& key : {u"Name[%1]"_s.arg(locale),u"Name[%1]"_s.arg(locale.section(u'_',0,0)),u"Name"_s}) {
                auto name=desktop.value(key).toString().trimmed();
                if (!name.isEmpty()) { result.source=name; break; }
            }
            const auto icon=desktop.value(u"Icon"_s).toString();
            if (!icon.isEmpty()) result.sourcePath=u"desktop-icon:"_s+icon;
        }
    }
    return result;
}

void restoreCustom(Formats& result,const QByteArray& packed)
{
    for (const auto& item : unpackClipFormats(packed)) {
        if (item.name==u"text/uri-list") result["text/uri-list"]=item.data;
        for (const auto& mime : formats)
            if (!mime.registered.isEmpty() && mime.registered==item.name && !result.contains(mime.type))
                result[mime.type]=item.data;
    }
}

bool Recent::accepts(const ClipCapture& capture)
{
    QJsonObject diagnostic;
    bool accepted=false;
    auto check=[&] {
#include "clipMisread.inc"
        accepted=true;
    };
    check();
    return accepted;
}
}
