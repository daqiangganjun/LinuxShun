#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// 只改托管的字段。将注释和尾逗号置空，保持偏移量与原始 JSONC 对齐。
namespace ws::clientjson {
inline qsizetype stringEnd(const QByteArray& bytes,qsizetype pos)
{
    for (++pos;pos<bytes.size();++pos) {
        if (bytes[pos]=='"') return pos+1;
        if (bytes[pos]=='\\') ++pos;
    }
    return bytes.size();
}
inline qsizetype skip(const QByteArray& bytes,qsizetype pos)
{
    while (pos<bytes.size() && uchar(bytes[pos])<=32) ++pos;
    return pos;
}
inline QByteArray plain(QByteArray bytes,bool comments)
{
    if (bytes.startsWith("\xef\xbb\xbf")) bytes.replace(0,3,"   ");
    if (!comments) return bytes;
    for (qsizetype i=0; i<bytes.size();) {
        if (bytes[i]=='"') { i=stringEnd(bytes,i); continue; }
        if (bytes[i]=='/' && i+1<bytes.size() && (bytes[i+1]=='/' || bytes[i+1]=='*')) {
            const bool line=bytes[i+1]=='/';
            auto end=line ? bytes.indexOf('\n',i+2) : bytes.indexOf("*/",i+2);
            if (end<0 && !line) return {};
            if (end<0) end=bytes.size();
            else if (!line) end+=2;
            while (i<end) bytes[i++]=' ';
        } else ++i;
    }
    for (qsizetype i=0;i<bytes.size();++i) {
        if (bytes[i]=='"') { i=stringEnd(bytes,i)-1; continue; }
        if (bytes[i]!=',') continue;
        auto next=skip(bytes,i+1);
        if (next<bytes.size() && (bytes[next]=='}' || bytes[next]==']')) bytes[i]=' ';
    }
    return bytes;
}
// 调用前已校验整个文档。-1 表示没有此键，-2 表示有歧义，不能安全更新。
inline qsizetype field(const QByteArray& text,qsizetype start,const QString& key)
{
    if (start<0 || start>=text.size() || text[start]!='{') return -2;
    qsizetype result=-1;
    int depth=0;
    for (qsizetype i=start;i<text.size();++i) {
        char c=text[i];
        if (c=='"') {
            auto after=stringEnd(text,i);
            auto colon=skip(text,after);
            if (depth==1 && colon<text.size() && text[colon]==':' &&
                QJsonDocument::fromJson("["+text.mid(i,after-i)+"]").array().first().toString()==key) {
                if (result>=0) return -2;
                result=skip(text,colon+1);
            }
            i=after-1;
        } else if (c=='{' || c=='[') ++depth;
        else if ((c=='}' || c==']') && !--depth) break;
    }
    return result;
}
inline QByteArray patch(QByteArray source,const QString& key,const QJsonObject& managed,const QJsonObject& expected)
{
    if (source.trimmed().isEmpty()) return QJsonDocument(expected).toJson();
    const bool comments=key==u"servers";
    auto text=plain(source,comments);
    const auto root=skip(text,0);
    const auto group=field(text,root,key);
    if (group==-2) return {};
    const auto item=group<0 ? -1 : field(text,group,QStringLiteral("linuxshun"));
    if (item==-2) return {};
    auto insert=[&](qsizetype parent,QByteArray member) {
        if (text[skip(text,parent+1)]!='}') member+=',';
        source.insert(parent+1,member);
    };
    if (item<0) {
        QByteArray member="\"linuxshun\":"+QJsonDocument(managed).toJson(QJsonDocument::Compact);
        if (group<0) member="\""+key.toUtf8()+"\":{"+member+"}";
        insert(group<0?root:group,member);
    } else {
        const auto old=QJsonDocument::fromJson(text).object()[key].toObject()[u"linuxshun"].toObject();
        for (auto it=managed.begin();it!=managed.end();++it) {
            // type 只在创建新服务器时写入，已有项只接管命令和默认启动开关。
            if (it.key()!=u"command" && it.key()!=u"args") continue;
            const auto pos=field(text,item,it.key());
            if (pos==-2) return {};
            if (old.value(it.key())==it.value()) continue;
            if (pos<0) {
                auto fragment=QJsonDocument(QJsonObject{{it.key(),it.value()}}).toJson(QJsonDocument::Compact);
                insert(item,fragment.mid(1,fragment.size()-2));
            } else if (it.key()==u"args" && text[pos]=='[' && text[skip(text,pos+1)]==']') {
                auto args=QJsonDocument(it.value().toArray()).toJson(QJsonDocument::Compact);
                source.insert(pos+1,args.mid(1,args.size()-2));
            } else if (it.key()==u"command" && text[pos]=='"') {
                auto value=QJsonDocument(QJsonArray{it.value()}).toJson(QJsonDocument::Compact);
                source.replace(pos,stringEnd(text,pos)-pos,value.mid(1,value.size()-2));
            } else return {};
            text=plain(source,comments);
        }
    }
    return QJsonDocument::fromJson(plain(source,comments)).object()==expected ? source : QByteArray();
}
}
