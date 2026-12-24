// 仅供隔离宿主测试模拟休眠，其他时钟保持原样。
#include <cstdlib>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
extern "C" int clock_gettime(clockid_t clock, timespec* time) noexcept
{
    const int rc=syscall(SYS_clock_gettime,clock,time);
    if (rc==0 && clock==CLOCK_BOOTTIME) {
        if (const char* path=getenv("TEST_SLEEP_SECONDS")) {
            int fd=open(path,O_RDONLY|O_CLOEXEC);
            if (fd>=0) {
                char buf[16]{};
                if (read(fd,buf,sizeof(buf)-1)>0) time->tv_sec+=atoi(buf);
                close(fd);
            }
        }
    }
    return rc;
}
