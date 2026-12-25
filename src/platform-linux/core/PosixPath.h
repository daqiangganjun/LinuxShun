#pragma once
#include <QFile>
#include <string_view>
#include <fcntl.h>
#include <unistd.h>

namespace ws::posix {
// 目录项字节只在这个边界转义。界面、索引、快照使用同一个可逆的 UTF-8 表示。
QString text(std::string_view raw);
void appendName(std::u16string& out, std::string_view raw);
QByteArray display(QByteArrayView raw);
QByteArray native(QStringView path);
QByteArray native(std::wstring_view path);
QStringList files(QStringView value);
void normalizeFavorite(QString& path);
QString fileList(const QStringList& paths);
bool under(std::wstring_view path, std::wstring_view root);
bool forbidden(std::wstring_view path);
std::wstring join(std::wstring_view parent, std::wstring_view name);
std::wstring_view leaf(std::wstring_view path);
// 本机路径用 "/"，服务器路径（"\\\\主机\\共享\\..."）用 "\\"。
constexpr char16_t separator(QStringView path) { return path.startsWith(u"\\\\") ? u'\\' : u'/'; }
constexpr wchar_t separator(std::wstring_view path) { return path.starts_with(L"\\\\") ? L'\\' : L'/'; }

struct Fd {
    explicit Fd(int value = -1) : fd(value) {}
    ~Fd() { if (fd >= 0) ::close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int fd;
};
int openPath(const QByteArray& path, int flags, mode_t mode = 0);
int openRegular(const QByteArray& path, int flags = O_RDONLY, mode_t mode = 0);
enum class Read { Missing, Opened, Unknown };
Read openForLoad(QFile& file);
void discardCreated(const QString& path, int fd);
bool claim(int fd);
bool owned(int fd);
bool owned(const QString& path);
bool safeTarget(const QString& file);
bool allocate(int fd, std::size_t bytes);
}
