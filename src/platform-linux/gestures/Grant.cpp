#include "Grant.h"
#include <openssl/sha.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <pwd.h>
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <set>

namespace mouse::grant {
namespace {
std::string hex(const unsigned char* data)
{
    std::string out;
    for (int i=0;i<SHA256_DIGEST_LENGTH;++i) {
        out+="0123456789abcdef"[data[i]>>4];
        out+="0123456789abcdef"[data[i]&15];
    }
    return out;
}
std::string sha(const std::string& data)
{
    unsigned char out[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(data.data()),data.size(),out);
    return hex(out);
}
std::optional<std::string> readAll(int fd,size_t limit)
{
    std::string data;
    char part[4096];
    while (true) {
        const auto n=::read(fd,part,sizeof part);
        if (n<0 && errno==EINTR) continue;
        if (n<0) return {};
        if (!n) return data;
        data.append(part,size_t(n));
        if (data.size()>limit) return {};
    }
}
// 只认属主正确、0644、单链接的普通文件。链接、别人写得动或被改过权限的都当作不存在。
std::optional<std::string> trusted(const std::string& path,uid_t owner)
{
    const int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return {};
    struct stat st{};
    std::optional<std::string> data;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==owner && (st.st_mode&07777)==0644 && st.st_nlink==1)
        data=readAll(fd,4096);
    close(fd);
    return data;
}
bool syncDir(const std::string& dir)
{
    const int fd=open(dir.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (fd<0) return false;
    const bool ok=!fsync(fd);
    close(fd);
    return ok;
}
// 同目录临时文件加改名。临时名不以 .rules 结尾，polkitd 不会读到半截内容。
bool replace(const std::string& dir,const std::string& path,const std::string& data)
{
    std::string temp=dir+"/.linuxshun-XXXXXX";
    const int fd=mkostemp(temp.data(),O_CLOEXEC);
    if (fd<0) return false;
    size_t done=0;
    while (done<data.size()) {
        const auto n=::write(fd,data.data()+done,data.size()-done);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) break;
        done+=size_t(n);
    }
    bool ok=done==data.size() && !fchmod(fd,0644) && !fsync(fd);
    ok=!close(fd) && ok;
    ok=ok && !rename(temp.c_str(),path.c_str());
    if (!ok) unlink(temp.c_str());
    return ok && syncDir(dir);
}
std::string statePath(const Store& store,uid_t uid){return store.state+"/"+std::to_string(uid);}
constexpr std::string_view rulePrefix="49-linuxshun-mouse-",ruleSuffix=".rules";
bool validDevice(const std::string& value)
{
    return !value.empty() && value.size()<=deviceLimit && std::ranges::none_of(value,[](unsigned char c){return c<0x20 || c==0x7f;});
}
void collect(const std::string& dir,std::string_view prefix,std::string_view suffix,std::set<uid_t>& out)
{
    std::error_code error;
    for (std::filesystem::directory_iterator it(dir,error),end;!error && it!=end;it.increment(error)) {
        const auto name=it->path().filename().string();
        if (name.size()<=prefix.size()+suffix.size() || !name.starts_with(prefix) || !name.ends_with(suffix)) continue;
        const auto digits=std::string_view(name).substr(prefix.size(),name.size()-prefix.size()-suffix.size());
        uid_t uid=0;
        const auto parsed=std::from_chars(digits.data(),digits.data()+digits.size(),uid);
        if (parsed.ec==std::errc() && parsed.ptr==digits.data()+digits.size()) out.insert(uid);
    }
}
}

std::string fileDigest(const char* path)
{
    const int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return {};
    const auto data=readAll(fd,64<<20);
    close(fd);
    return data && !data->empty()?sha(*data):std::string{};
}
std::string token(uid_t uid,const std::string& helperDigest,const std::string& device)
{
    if (!validToken(helperDigest) || device.empty()) return {};
    return sha("linuxshun-mouse-1\n"+std::to_string(uid)+"\n"+helperDigest+"\n"+device);
}
bool validToken(const std::string& value)
{
    return value.size()==64 && std::ranges::all_of(value,[](char c){return (c>='0' && c<='9') || (c>='a' && c<='f');});
}
// 名字会写进规则的字符串字面量，只放行这一小组字符。
bool validUser(const std::string& name)
{
    auto letter=[](char c){return (c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_';};
    return !name.empty() && name.size()<=64 && letter(name.front()) && std::ranges::all_of(name,[&](char c){
        return letter(c) || (c>='0' && c<='9') || c=='.' || c=='-' || c=='@';
    });
}
std::string userName(uid_t uid)
{
    const auto entry=getpwuid(uid);
    return entry && validUser(entry->pw_name)?entry->pw_name:std::string{};
}
std::string rulePath(const Store& store,uid_t uid)
{
    return store.rules+"/"+std::string(rulePrefix)+std::to_string(uid)+std::string(ruleSuffix);
}
std::string ruleText(const std::string& user,const std::string& token)
{
    if (!validUser(user) || !validToken(token)) return {};
    return std::string("// Written by LinuxShunMouse. Turn off \"remember authorization\" in the gesture settings to remove it.\n"
        "polkit.addRule(function(action, subject) {\n"
        "    var program = \"")+helperPath+"\";\n"
        "    if (action.id !== \"org.freedesktop.policykit.exec\" || action.lookup(\"program\") !== program ||\n"
        "        action.lookup(\"user\") !== \"root\" || subject.user !== \""+user+"\" ||\n"
        "        subject.local !== true || subject.active !== true)\n"
        "        return;\n"
        "    var line = action.lookup(\"command_line\");\n"
        "    if (line === program + \" --remembered "+token+"\" || line === program + \" --forget\")\n"
        "        return polkit.Result.YES;\n"
        "});\n";
}
bool write(const Store& store,uid_t uid,const std::string& user,const Record& record)
{
    if (!validDevice(record.device)) return false;
    const auto rule=ruleText(user,token(uid,record.helper,record.device));
    if (rule.empty()) return false;
    // 状态目录由本包独占，父目录按需创建。
    const auto parent=store.state.substr(0,store.state.rfind('/'));
    for (const auto& dir:{parent,store.state}) {
        if (!mkdir(dir.c_str(),0755)) {if (chmod(dir.c_str(),0755)) return false;}
        else if (errno!=EEXIST) return false;
    }
    struct stat st{};
    for (const auto& dir:{store.state,store.rules})
        if (lstat(dir.c_str(),&st) || !S_ISDIR(st.st_mode) || st.st_uid!=store.owner || (st.st_mode&022)) return false;
    return replace(store.state,statePath(store,uid),record.helper+"\n"+record.device+"\n") && replace(store.rules,rulePath(store,uid),rule);
}
bool forget(const Store& store,uid_t uid)
{
    // 先撤规则，状态文件删不掉也不会留下仍然生效的授权。
    const bool rule=!unlink(rulePath(store,uid).c_str()) || errno==ENOENT;
    if (rule) syncDir(store.rules);
    const bool state=!unlink(statePath(store,uid).c_str()) || errno==ENOENT;
    return rule && state;
}
bool granted(const Store& store,uid_t uid,const std::string& user,const std::string& token)
{
    const auto text=ruleText(user,token);
    return !text.empty() && trusted(rulePath(store,uid),store.owner)==text;
}
std::optional<Record> recorded(const Store& store,uid_t uid)
{
    const auto data=trusted(statePath(store,uid),store.owner);
    // 恰好两行：64 位摘要、设备标识。
    if (!data || data->size()<67 || (*data)[64]!='\n' || data->back()!='\n') return {};
    Record record{data->substr(0,64),data->substr(65,data->size()-66)};
    if (!validToken(record.helper) || !validDevice(record.device)) return {};
    return record;
}
std::vector<uid_t> refresh(const Store& store,const std::string& helperDigest,const std::function<std::string(uid_t)>& user)
{
    std::vector<uid_t> dropped;
    if (!validToken(helperDigest)) return dropped;
    std::set<uid_t> users;
    collect(store.state,"","",users);
    collect(store.rules,rulePrefix,ruleSuffix,users);
    for (const auto uid:users) {
        const auto record=recorded(store,uid);
        const auto name=user(uid);
        if (record && granted(store,uid,name,token(uid,record->helper,record->device))
            && write(store,uid,name,{helperDigest,record->device})) continue;
        forget(store,uid);
        dropped.push_back(uid);
    }
    return dropped;
}
bool refreshAllowed(uid_t effective,bool viaPkexec,uid_t parentOwner)
{
    return !effective && !viaPkexec && !parentOwner;
}
bool transient(int status,bool crashed)
{
    // 2–13 是转发进程的运行期失败，20–23 是监督进程的（23 为看门狗超时）。
    return crashed || (status>=2 && status<=13 && status!=9) || (status>=20 && status<=23);
}
int reconnectDelay(std::deque<int64_t>& attempts,int64_t now)
{
    constexpr int delays[]={1000,3000,10000};
    while (!attempts.empty() && now-attempts.front()>=600000) attempts.pop_front();
    if (attempts.size()>=std::size(delays)) return -1;
    const int delay=delays[attempts.size()];
    attempts.push_back(now);
    return delay;
}
}
