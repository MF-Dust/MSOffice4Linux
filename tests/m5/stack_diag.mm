/*
 * M5 diagnostic dylib: on SIGSEGV/SIGBUS/SIGILL, dump RIP, RBP, RSP,
 * dladdr(RIP), raw return-address candidates from RSP[0..256], and loaded images.
 */
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

static int g_fd = -1;

static void w(const char *s) {
    size_t n = strlen(s);
    while (n > 0) {
        ssize_t r = write(g_fd, s, n);
        if (r <= 0) break;
        s += r;
        n -= r;
    }
}

static void on_sig(int sig, siginfo_t *info, void *uctx) {
    if (g_fd < 0 || !uctx) _exit(128 + sig);
    ucontext_t *uc = (ucontext_t *)uctx;
    uint64_t rip = uc->uc_mcontext->__ss.__rip;
    uint64_t rsp = uc->uc_mcontext->__ss.__rsp;
    uint64_t rbp = uc->uc_mcontext->__ss.__rbp;
    uint64_t rdi = uc->uc_mcontext->__ss.__rdi;
    uint64_t rsi = uc->uc_mcontext->__ss.__rsi;
    uint64_t rdx = uc->uc_mcontext->__ss.__rdx;
    uint64_t rcx = uc->uc_mcontext->__ss.__rcx;
    uint64_t r8  = uc->uc_mcontext->__ss.__r8;
    uint64_t r9  = uc->uc_mcontext->__ss.__r9;
    uint64_t rbx = uc->uc_mcontext->__ss.__rbx;
    uint64_t rax = uc->uc_mcontext->__ss.__rax;

    char buf[1024];
    snprintf(buf, sizeof(buf),
             "=== SIG %d si_addr=%p ===\n"
             "RIP=0x%llx RSP=0x%llx RBP=0x%llx RAX=0x%llx RBX=0x%llx\n"
             "RCX=0x%llx RDX=0x%llx RSI=0x%llx RDI=0x%llx R8=0x%llx R9=0x%llx\n",
             sig, info ? info->si_addr : nullptr,
             (unsigned long long)rip, (unsigned long long)rsp, (unsigned long long)rbp,
             (unsigned long long)rax, (unsigned long long)rbx,
             (unsigned long long)rcx, (unsigned long long)rdx, (unsigned long long)rsi,
             (unsigned long long)rdi, (unsigned long long)r8, (unsigned long long)r9);
    w(buf);

    Dl_info di = {};
    if (dladdr((void *)rip, &di)) {
        snprintf(buf, sizeof(buf), "DLADDR RIP: fname=%s fbase=%p sname=%s saddr=%p off=0x%llx\n",
                 di.dli_fname ? di.dli_fname : "?", di.dli_fbase,
                 di.dli_sname ? di.dli_sname : "?", di.dli_saddr,
                 (unsigned long long)(rip - (uintptr_t)di.dli_fbase));
        w(buf);
    }

    w("=== STACK_SCAN ===\n");
    uint64_t *sp = (uint64_t *)rsp;
    for (int i = 0; i < 128; i++) {
        uint64_t v = sp[i];
        if (v < 0x100000000ULL || v > 0x7fffffffffffULL) continue;
        Dl_info d = {};
        if (dladdr((void *)v, &d) && d.dli_fname) {
            snprintf(buf, sizeof(buf), "  [rsp+0x%03x] 0x%llx  %s+0x%llx  %s+0x%llx\n",
                     i * 8, (unsigned long long)v,
                     d.dli_fname, (unsigned long long)(v - (uintptr_t)d.dli_fbase),
                     d.dli_sname ? d.dli_sname : "?",
                     d.dli_saddr ? (unsigned long long)(v - (uintptr_t)d.dli_saddr) : 0ULL);
            w(buf);
        }
    }

    w("=== PROC_MAPS ===\n");
    int mfd = open("/proc/self/maps", O_RDONLY);
    if (mfd >= 0) {
        char mbuf[4096];
        ssize_t r;
        while ((r = read(mfd, mbuf, sizeof(mbuf))) > 0) {
            (void)write(g_fd, mbuf, (size_t)r);
        }
        close(mfd);
    }
    fsync(g_fd);
    _exit(128 + sig);
}

__attribute__((constructor))
static void init() {
    const char *out = getenv("STACK_DIAG_OUT");
    if (!out || !*out) out = "/tmp/stack_diag.log";
    g_fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    struct sigaction sa = {};
    sa.sa_sigaction = on_sig;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    sigaction(SIGILL, &sa, nullptr);
}
