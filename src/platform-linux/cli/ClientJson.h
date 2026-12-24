#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// 写回保留原有字节，只替换 winshun 的值。VS Code 配置允许注释和尾逗号。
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
struct Field { qsizetype begin=-1,end=-1; };
inline Field field(const QByteArray& text,qsizetype start,const QString& key)
{
    Field result;
    int depth=0;
    for (qsizetype i=start;i<text.size();++i) {
        char c=text[i];
        if (c=='"') {
            auto after=stringEnd(text,i);
            auto colon=skip(text,after);
            if (depth==1 && colon<text.size() && text[colon]==':' &&
                QJsonDocument::fromJson("["+text.mid(i,after-i)+"]").array().first().toString()==key) {
                if (result.begin>=0) return {-2,-2};
                result.begin=skip(text,colon+1);
            }
            i=after-1;
        } else if (c=='{' || c=='[') ++depth;
        else if (c=='}' || c==']') {
            if (!--depth) break;
            if (depth==1 && result.begin>=0 && result.end<0) result.end=i+1;
        }
    }
    return result;
}
inline QByteArray patch(QByteArray source,const QString& key,const QJsonObject& entry,const QJsonObject& expected)
{
    if (source.trimmed().isEmpty()) return QJsonDocument(expected).toJson();
    auto text=plain(source,key==u"servers");
    auto root=skip(text,0);
    auto servers=field(text,root,key);
    if (servers.begin==-2) return {};
    qsizetype parent=servers.begin<0?root:servers.begin;
    if (parent>=text.size() || text[parent]!='{') return {};
    QByteArray member=QJsonDocument(entry).toJson(QJsonDocument::Compact);
    const auto item=servers.begin<0 ? Field{} : field(text,parent,QStringLiteral("winshun"));
    if (item.begin==-2) return {};
    if (item.begin>=0) {
        if (item.end<=item.begin || text[item.begin]!='{') return {};
        source.replace(item.begin,item.end-item.begin,member);
    } else {
        member="\"winshun\":"+member;
        if (servers.begin<0) member="\""+key.toUtf8()+"\":{"+member+"}";
        if (text[skip(text,parent+1)]!='}') member+=',';
        source.insert(parent+1,member);
    }
    if (QJsonDocument::fromJson(plain(source,key==u"servers")).object()!=expected) return {};
    return source;
}
}
