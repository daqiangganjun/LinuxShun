#pragma once
#include "BoundedIo.h"
#include "PosixPath.h"
#include <sys/stat.h>
#include <windows.h>

namespace ws::posix {
// 文件描述符与返回缓冲区由任务独立持有，取消等待不会使内核写入已释放的内存。
class Input {
public:
    using Cancel = std::function<bool()>;
    explicit Input(std::wstring_view path, const Cancel& cancelled = {});
    bool stat(struct stat& info, const Cancel& cancelled = {}) const;
    ssize_t read(char* bytes, std::size_t count, const Cancel& cancelled) const;
    HANDLE get() const { return reinterpret_cast<HANDLE>(intptr_t(fd)); }
    int fd = -1;
private:
    std::shared_ptr<Fd> m_owner;
    std::wstring m_lane;
};
}
