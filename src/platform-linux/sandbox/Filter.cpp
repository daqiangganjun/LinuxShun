#include "Filter.h"
#include <cerrno>
#include <cstddef>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/netlink.h>
#include <linux/seccomp.h>
#include <netinet/in.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <utility>
#include <vector>

namespace ws::plugin::sandbox {
namespace {
#if defined(__x86_64__)
constexpr unsigned kArch = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
constexpr unsigned kArch = AUDIT_ARCH_AARCH64;
#else
constexpr unsigned kArch = 0;
#endif

// 沙箱里用不到、又能扩大内核攻击面或绕过命名空间的调用。
constexpr long kDenied[] = {
    SYS_ptrace, SYS_process_vm_readv, SYS_process_vm_writev, SYS_kcmp, SYS_pidfd_getfd,
    SYS_keyctl, SYS_add_key, SYS_request_key, SYS_bpf, SYS_perf_event_open, SYS_userfaultfd,
    SYS_io_uring_setup, SYS_io_uring_enter, SYS_io_uring_register,
    SYS_mount, SYS_umount2, SYS_pivot_root, SYS_chroot, SYS_move_mount, SYS_open_tree, SYS_fsopen,
    SYS_fsconfig, SYS_fsmount, SYS_fspick, SYS_mount_setattr, SYS_unshare, SYS_setns,
    SYS_open_by_handle_at, SYS_name_to_handle_at, SYS_quotactl, SYS_acct, SYS_syslog,
    SYS_kexec_load, SYS_init_module, SYS_finit_module, SYS_delete_module, SYS_reboot, SYS_swapon, SYS_swapoff,
#ifdef SYS_kexec_file_load
    SYS_kexec_file_load,
#endif
#ifdef SYS_modify_ldt
    SYS_modify_ldt, SYS_iopl, SYS_ioperm,
#endif
};
constexpr unsigned kNamespaces = CLONE_NEWNS | CLONE_NEWCGROUP | CLONE_NEWUTS | CLONE_NEWIPC | CLONE_NEWUSER
    | CLONE_NEWPID | CLONE_NEWNET;
constexpr unsigned kAllow = SECCOMP_RET_ALLOW;
constexpr unsigned refuse(int error) { return SECCOMP_RET_ERRNO | (unsigned(error) & SECCOMP_RET_DATA); }
}

QByteArray syscallFilter(const Calls& calls)
{
    if (!kArch) return {};
    std::vector<sock_filter> code;
    const auto load = [&](std::size_t offset) { code.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, unsigned(offset))); };
    const auto argument = [&](int n) { load(offsetof(seccomp_data, args) + std::size_t(n) * 8); };
    const auto answer = [&](unsigned value) { code.push_back(BPF_STMT(BPF_RET | BPF_K, value)); };
    // 相等时执行紧随其后的一条返回，否则跳过它。
    const auto equal = [&](long value, unsigned value2) {
        code.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, unsigned(value), 0, 1));
        answer(value2);
    };
    load(offsetof(seccomp_data, arch));
    code.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kArch, 1, 0));
    answer(SECCOMP_RET_KILL_PROCESS);
    load(offsetof(seccomp_data, nr));
#ifdef __x86_64__
    code.push_back(BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000u, 0, 1)); // x32 ABI
    answer(refuse(ENOSYS));
#endif
    for (const long call : kDenied) equal(call, refuse(EPERM));
    equal(SYS_clone3, refuse(ENOSYS)); // 参数在用户内存里，无法检查；libc 会退回 clone
#ifdef SYS_fork
    if (!calls.processes) {
        equal(SYS_fork, refuse(EPERM));
        equal(SYS_vfork, refuse(EPERM));
    }
#endif
    const auto group = [&](long call, auto body) {
        const auto at = code.size();
        code.push_back({});
        body();
        answer(kAllow);
        code[at] = BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, unsigned(call), 0, static_cast<unsigned char>(code.size() - at - 1));
    };
    group(SYS_clone, [&] {
        argument(0);
        code.push_back(BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, kNamespaces, 0, 1));
        answer(refuse(EPERM));
        if (!calls.processes) {
            code.push_back(BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, CLONE_THREAD, 1, 0));
            answer(refuse(EPERM));
        }
    });
    group(SYS_ioctl, [&] {
        argument(1);
        equal(TIOCSTI, refuse(EPERM));
        equal(TIOCLINUX, refuse(EPERM));
    });
    // Landlock 只管 TCP 的连接和端口。MPTCP、SCTP 等会绕过它，所以只留 TCP、UDP 和 ping。
    group(SYS_socket, [&] {
        argument(0);
        equal(AF_UNIX, kAllow);
        const auto only = [&](long value, auto body) { // 相等时执行 body，它必须以返回结束
            const auto at = code.size();
            code.push_back({});
            body();
            code[at] = BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, unsigned(value), 0, static_cast<unsigned char>(code.size() - at - 1));
        };
        only(AF_NETLINK, [&] {
            argument(2);
            equal(NETLINK_ROUTE, kAllow);
            answer(refuse(EPROTONOSUPPORT));
        });
        code.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 2, 0));
        code.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 1, 0));
        answer(refuse(EAFNOSUPPORT));
        argument(1);
        code.push_back(BPF_STMT(BPF_ALU | BPF_AND | BPF_K, 0xf)); // 去掉 SOCK_NONBLOCK 和 SOCK_CLOEXEC
        only(SOCK_STREAM, [&] {
            argument(2);
            equal(0, kAllow);
            equal(IPPROTO_TCP, kAllow);
            answer(refuse(EPROTONOSUPPORT));
        });
        if (calls.udp) {
            only(SOCK_DGRAM, [&] {
                argument(2);
                for (const int protocol : {0, int(IPPROTO_UDP), int(IPPROTO_ICMP), int(IPPROTO_ICMPV6)}) equal(protocol, kAllow);
                answer(refuse(EPROTONOSUPPORT));
            });
        }
        answer(refuse(EACCES));
    });
    if (!calls.outgoing) { // 有的内核上 TCP Fast Open 发数据时不经过 Landlock 的连接检查
        for (const auto& [call, flags] : {std::pair {long(SYS_sendto), 3}, {long(SYS_sendmsg), 2}, {long(SYS_sendmmsg), 3}}) {
            group(call, [&, flags] {
                argument(flags);
                code.push_back(BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, MSG_FASTOPEN, 0, 1));
                answer(refuse(EACCES));
            });
        }
    }
    answer(kAllow);
    return QByteArray(reinterpret_cast<const char*>(code.data()), qsizetype(code.size() * sizeof(sock_filter)));
}
}
