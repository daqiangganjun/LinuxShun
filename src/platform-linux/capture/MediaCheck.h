#pragma once
#include "Media.h"
#include <QProcess>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <gif_lib.h>
namespace ws::capture::recording {
using HRESULT=int;
using UINT32=quint32;
constexpr int E_FAIL=-1;
inline bool SUCCEEDED(int code) { return code>=0; }
inline int forEachFrame(const QString& path,const std::function<void(qint64,const unsigned char*,LONG)>& visit)
{
    try {
        Decoder decoder(path);
        qint64 at=0, span=0;
        while (decoder.next(at,span)) {
            const auto image=decoder.image();
            visit(at/10000,image.constBits(),image.bytesPerLine());
        }
        return 0;
    } catch (...) { return -1; }
}
inline QImage lastFrame(const QString& path,QSize size,int scale)
{
    QImage final;
    forEachFrame(path,[&](qint64,const uchar* data,LONG stride) {
        final=QImage(data,size.width()*scale,size.height()*scale,stride,QImage::Format_RGB32).copy();
    });
    return final;
}
inline QByteArray decodeWith(const QString& exe,QStringList args)
{
    QProcess process;
    process.start(exe,args);
    if (!process.waitForFinished(5000) || process.exitCode()) {
        qWarning()<<process.readAllStandardError();
        return {};
    }
    return process.readAllStandardOutput();
}
inline QJsonObject probe(const QString& path)
{
    return QJsonDocument::fromJson(decodeWith(QStringLiteral("ffprobe"),
        {QStringLiteral("-v"),QStringLiteral("error"),QStringLiteral("-show_streams"),QStringLiteral("-show_format"),
         QStringLiteral("-of"),QStringLiteral("json"),path})).object();
}
inline int peakPcm(const QString& path)
{
    auto bytes=decodeWith(QStringLiteral("ffmpeg"),{QStringLiteral("-v"),QStringLiteral("error"),
        QStringLiteral("-threads"),QStringLiteral("1"),QStringLiteral("-i"),path,QStringLiteral("-vn"),
        QStringLiteral("-f"),QStringLiteral("s16le"),QStringLiteral("pipe:1")});
    int peak=0;
    for (int i=0;i+1<bytes.size();i+=2) {
        qint16 word;
        memcpy(&word,bytes.constData()+i,2);
        peak=std::max(peak,std::abs(int(word)));
    }
    return peak;
}
}
