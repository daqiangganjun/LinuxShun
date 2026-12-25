#pragma once
// 主程序与 WinShunSmb 之间的消息。先是 4 字节长度，再是 QDataStream 内容。
#include <QByteArray>
#include <QDataStream>
#include <QIODevice>

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

namespace ws::net::smb {

enum class Ask : quint8 { Open, List, Stat, Read, Shares, Follow };
// Open 只发一次：库文件名、是否有账号、用户名、密码。应答 Done。
// 其余：地址，是否为共享本身。Follow 再加是否关心写入。
enum class Tell : quint8 {
    Done, // 错误码，0 为成功
    Items, // 一批目录项
    Head, // Read：大小和时间
    Data, // Read：内容
    Started, // Follow：服务器已接受
    Changes, // Follow：一批变化
};
constexpr quint32 kLargest = 8u << 20;

inline bool sendAll(int fd, const char* data, std::size_t size)
{
    while (size > 0) {
        const auto sent = ::send(fd, data, size, MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) continue;
        if (sent <= 0) return false;
        data += sent;
        size -= std::size_t(sent);
    }
    return true;
}

template<class... Values> bool post(int fd, quint8 kind, const Values&... values)
{
    QByteArray body;
    QDataStream out(&body, QIODevice::WriteOnly);
    out << kind;
    (out << ... << values);
    const quint32 size = quint32(body.size());
    QByteArray frame(sizeof size, Qt::Uninitialized);
    std::memcpy(frame.data(), &size, sizeof size);
    frame += body;
    return sendAll(fd, frame.constData(), std::size_t(frame.size()));
}

}
