#pragma once
#include "IndexSignature.h"
#include <QByteArray>
#include <QString>
#include <QStringList>

// 用户目录里的官方插件（编号带官方前缀）只有与签名列表逐文件一致时才免沙箱，编号本身不授予任何权限。
// 安装时把签名列表和签名写进插件目录，之后每次扫描和启动都对照它核对。
namespace ws::plugin::official {

// 自己编译的开发构建：认测试公钥、未签名的本地列表和本机 HTTP 的包地址。安装包一律不认。
#ifdef LINUXSHUN_DEV_PLUGINS
inline constexpr bool kDevelopment = true;
#else
inline constexpr bool kDevelopment = false;
#endif

inline constexpr QStringView kList = u".signed-list.json";
inline constexpr QStringView kSignature = u".signed-list.sig";

// 记下签名对得上的列表，供随后安装下载到临时文件的包。
void remember(const QByteArray& list, const QByteArray& signature);
// dir 是解压出的包：从记下的列表或包旁边的 index.json(.sig) 找出与它一致的，写成记录。
bool attach(const QString& dir, const QString& id, const QString& package);
// 编号、版本、每个文件的哈希都与记录一致，没有多出的文件和链接。
bool verified(const QString& dir, const QString& id, QString* why = nullptr);

// 写出这些插件目录自带的用户级 .desktop 和 MIME 定义，清掉 userDir 里已经不在的插件留下的。
void syncDesktop(const QString& userDir, const QStringList& pluginDirs);

} // namespace ws::plugin::official
