#pragma once

#include <cerrno>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cstddef>

// Install before starting threads or helpers. The filter is inherited across exec.
inline bool restrict_to_local_sockets() {
#if defined(__x86_64__) && !defined(__ILP32__)
    constexpr auto architecture=AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
    constexpr auto architecture=AUDIT_ARCH_AARCH64;
#else
#error chinAMP requires a reviewed socket filter for this Linux architecture
#endif
    constexpr auto deny=SECCOMP_RET_ERRNO|EAFNOSUPPORT;
    sock_filter rules[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,architecture,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,nr)),
#if defined(__x86_64__)
        // The x32 ABI shares the architecture identifier and uses a syscall flag.
        BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,0x40000000U,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
#endif
        // Socket creation through io_uring does not pass the socket syscall filter.
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_io_uring_setup,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|ENOSYS),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_socket,1,0),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_socketpair,0,3),
        // Both supported build targets are little-endian.
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,args[0])),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AF_UNIX,1,0),
        BPF_STMT(BPF_RET|BPF_K,deny),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW),
    };
    sock_fprog program{static_cast<unsigned short>(sizeof(rules)/sizeof(rules[0])),rules};
    return prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)==0 &&
           syscall(SYS_seccomp,SECCOMP_SET_MODE_FILTER,SECCOMP_FILTER_FLAG_TSYNC,&program)==0;
}
