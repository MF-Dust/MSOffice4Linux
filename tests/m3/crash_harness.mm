/*
 * M3 guest crash collector for Darling / Microsoft Office.
 *
 * Injected with DYLD_INSERT_LIBRARIES into the guest process.  It installs
 * async-signal-safe handlers for SIGSEGV/SIGBUS/SIGABRT/SIGILL, an Objective-C
 * uncaught-exception handler and a C++ terminate handler, and writes a raw,
 * machine-readable crash report to M3_CRASH_OUT (or /tmp/m3_crash.log).
 *
 * The report contains:
 *   - signal/exception header, si_code, si_addr, x86_64 registers (RIP/RSP/RBP...)
 *   - raw backtrace addresses
 *   - loaded image list from _dyld_image_count()/name/header/slide
 *
 * The host-side symbolizer (tools/m3_symbolize.py) resolves addresses against
 * RelWithDebInfo binaries and Office images.
 */

#include <Foundation/Foundation.h>
#include <cxxabi.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <typeinfo>

#include <errno.h>
#include <fcntl.h>
#include <execinfo.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <ucontext.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

static char g_out_path[PATH_MAX] = "/tmp/m3_crash.log";
static char g_buffer[512 * 1024];
static size_t g_buffer_len = 0;
static volatile sig_atomic_t g_in_handler = 0;
static volatile sig_atomic_t g_crash_written = 0;
static unsigned char g_alt_stack[128 * 1024] __attribute__((aligned(16)));
static char g_image_snapshot[128 * 1024];
static size_t g_image_snapshot_len = 0;
static int g_harness_loaded = 0;

/* ---- async-signal-safe buffer helpers ---------------------------------- */

static void buf_reset(void) { g_buffer_len = 0; }

static void buf_putc(char c)
{
    if (g_buffer_len + 1 < sizeof(g_buffer))
        g_buffer[g_buffer_len++] = c;
}

static void buf_puts(const char *s)
{
    if (s == NULL)
        s = "(null)";
    while (*s != '\0' && g_buffer_len + 1 < sizeof(g_buffer))
        g_buffer[g_buffer_len++] = *s++;
}

static void buf_put_hex_u64(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    buf_puts("0x");
    if (value == 0) {
        buf_putc('0');
        return;
    }
    while (value != 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = digits[value & 0xf];
        value >>= 4;
    }
    while (n > 0)
        buf_putc(tmp[--n]);
}

static void buf_put_dec_i64(int64_t value)
{
    char tmp[24];
    int n = 0;
    uint64_t magnitude;
    if (value < 0) {
        buf_putc('-');
        magnitude = (uint64_t)(-(value + 1)) + 1;
    } else {
        magnitude = (uint64_t)value;
    }
    if (magnitude == 0) {
        buf_putc('0');
        return;
    }
    while (magnitude != 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (magnitude % 10));
        magnitude /= 10;
    }
    while (n > 0)
        buf_putc(tmp[--n]);
}

static void buf_printf_hex(const char *prefix, uint64_t value)
{
    buf_puts(prefix);
    buf_put_hex_u64(value);
    buf_putc('\n');
}

static void write_all(int fd, const char *data, size_t length)
{
    while (length > 0) {
        ssize_t n = write(fd, data, length);
        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            break;
        }
        data += n;
        length -= (size_t)n;
    }
}

static void write_report_file(const char *text, size_t length, int append)
{
    int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
    int fd = open(g_out_path, flags, 0644);
    if (fd < 0)
        return;
    write_all(fd, text, length);
    close(fd);
}

/* ---- image list --------------------------------------------------------- */

static void append_image_list(char *dst, size_t dst_size, size_t *used)
{
    uint32_t count = _dyld_image_count();
    char line[768];
    for (uint32_t i = 0; i < count; i++) {
        const char *name = _dyld_get_image_name(i);
        const struct mach_header *header = _dyld_get_image_header(i);
        intptr_t slide = _dyld_get_image_vmaddr_slide(i);
        int n = snprintf(line, sizeof(line), "IMAGE %u base=0x%llx slide=0x%llx path=%s\n",
                         i,
                         (unsigned long long)(uintptr_t)header,
                         (unsigned long long)(uintptr_t)slide,
                         name != NULL ? name : "(null)");
        if (n <= 0)
            continue;
        if ((size_t)n >= sizeof(line))
            n = (int)sizeof(line) - 1;
        if (*used + (size_t)n >= dst_size)
            break;
        memcpy(dst + *used, line, (size_t)n);
        *used += (size_t)n;
        dst[*used] = '\0';
    }
}

static void snapshot_images(void)
{
    g_image_snapshot_len = 0;
    g_image_snapshot[0] = '\0';
    append_image_list(g_image_snapshot, sizeof(g_image_snapshot), &g_image_snapshot_len);
}

/* ---- backtrace ---------------------------------------------------------- */

#define M3_MAX_FRAMES 128

static int collect_frames(void **frames, int max_frames, ucontext_t *uc)
{
    int count = 0;
    if (uc != NULL) {
#if defined(__x86_64__)
        uintptr_t rip = (uintptr_t)uc->uc_mcontext->__ss.__rip;
        uintptr_t rbp = (uintptr_t)uc->uc_mcontext->__ss.__rbp;
        uintptr_t rsp = (uintptr_t)uc->uc_mcontext->__ss.__rsp;
        if (rip != 0 && count < max_frames)
            frames[count++] = (void *)rip;
        /* Walk frame pointers, but only inside the faulting thread's own stack: the
           captured RBP belongs to the crashed code, and that code may have crashed
           precisely because it is not a valid frame chain (Office passes a small
           integer, 0x8, in RBP).  Reading fp[0]/fp[1] from such a value faults
           inside the handler and loses the real report, so every candidate frame
           must lie in [stack_low, stack_high) first.  The stack bounds come from
           pthread_get_stackaddr_np/pthread_get_stacksize_np for the current thread,
           and the walk never goes above the interrupted RSP. */
        uintptr_t stack_high = (uintptr_t) pthread_get_stackaddr_np(pthread_self());
        uintptr_t stack_low = stack_high - (uintptr_t) pthread_get_stacksize_np(pthread_self());
        if (rsp != 0) {
            /* The handler runs on the alternate stack; the interrupted stack is the
               thread's own stack, which the bounds above describe. */
            if (rsp < stack_low || rsp > stack_high) {
                /* Not the thread's stack (a signal taken on the altstack already, or a
                   different stack): skip the walk rather than guess. */
                rbp = 0;
            }
        }
        for (int i = 0; i < max_frames - 1 && rbp != 0; i++) {
            if ((rbp & 7u) != 0)
                break;
            /* Both words the walk reads must be inside the stack. */
            if (rbp < stack_low || rbp + 16 > stack_high)
                break;
            uintptr_t *fp = (uintptr_t *)rbp;
            uintptr_t next_rbp = fp[0];
            uintptr_t ret = fp[1];
            if (ret < 0x1000 || next_rbp <= rbp || next_rbp > stack_high)
                break;
            frames[count++] = (void *)ret;
            rbp = next_rbp;
        }
#endif
    }
    if (count < 2) {
        void *bt[64];
        int n = backtrace(bt, 64);
        if (n > 0) {
            /* Skip the backtrace()/signal trampoline frames only if we have
               nothing better; keep raw addresses as required. */
            for (int i = 0; i < n && count < max_frames; i++)
                frames[count++] = bt[i];
        }
    }
    return count;
}

static void append_frames(void **frames, int frame_count)
{
    for (int i = 0; i < frame_count; i++)
        buf_printf_hex("FRAME ", (uint64_t)(uintptr_t)frames[i]);
}

/* ---- dump entry points -------------------------------------------------- */

static void append_signal_registers(int sig, siginfo_t *info, ucontext_t *uc)
{
    buf_puts("=== CRASH_SIGNAL ===\n");
    buf_puts("SIGNAL ");
    buf_put_dec_i64(sig);
    buf_putc('\n');
    if (info != NULL) {
        buf_puts("SI_CODE ");
        buf_put_dec_i64(info->si_code);
        buf_putc('\n');
        buf_printf_hex("SI_ADDR ", (uint64_t)(uintptr_t)info->si_addr);
    }
#if defined(__x86_64__)
    if (uc != NULL) {
        buf_printf_hex("RIP ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rip);
        buf_printf_hex("RSP ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rsp);
        buf_printf_hex("RBP ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rbp);
        buf_printf_hex("RAX ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rax);
        buf_printf_hex("RBX ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rbx);
        buf_printf_hex("RCX ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rcx);
        buf_printf_hex("RDX ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rdx);
        buf_printf_hex("RSI ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rsi);
        buf_printf_hex("RDI ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rdi);
        buf_printf_hex("R8 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r8);
        buf_printf_hex("R9 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r9);
        buf_printf_hex("R10 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r10);
        buf_printf_hex("R11 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r11);
        buf_printf_hex("R12 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r12);
        buf_printf_hex("R13 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r13);
        buf_printf_hex("R14 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r14);
        buf_printf_hex("R15 ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__r15);
        buf_printf_hex("RFLAGS ", (uint64_t)(uintptr_t)uc->uc_mcontext->__ss.__rflags);
    }
#endif
}

static void append_images_section(void)
{
    if (g_image_snapshot_len == 0)
        snapshot_images();
    buf_puts("=== IMAGES ===\n");
    buf_puts(g_image_snapshot);
    buf_puts("=== END_IMAGES ===\n");
}

static void write_crash_from_signal(int sig, siginfo_t *info, void *ctx)
{
    ucontext_t *uc = (ucontext_t *)ctx;
    void *frames[M3_MAX_FRAMES];
    int frame_count;

    buf_reset();
    buf_puts("M3_CRASH_HARNESS_REPORT v1\n");
    buf_puts("PID ");
    buf_put_dec_i64((int64_t)getpid());
    buf_putc('\n');
    append_signal_registers(sig, info, uc);
    frame_count = collect_frames(frames, M3_MAX_FRAMES, uc);
    buf_puts("=== FRAMES ===\n");
    append_frames(frames, frame_count);
    buf_puts("=== END_FRAMES ===\n");
    append_images_section();
    buf_puts("=== END_REPORT ===\n");
    write_report_file(g_buffer, g_buffer_len, 1);
}

static void signal_handler(int sig, siginfo_t *info, void *ctx)
{
    if (g_in_handler) {
        _exit(128 + sig);
    }
    g_in_handler = 1;
    g_crash_written = 1;
    write_crash_from_signal(sig, info, ctx);
    _exit(128 + sig);
}

/* ---- Objective-C uncaught exception ------------------------------------ */

static void append_exception_frames_from_array(NSArray *array)
{
    if (array == nil)
        return;
    NSUInteger count = [array count];
    for (NSUInteger i = 0; i < count; i++) {
        id item = [array objectAtIndex:i];
        if ([item isKindOfClass:[NSNumber class]]) {
            unsigned long long value = [(NSNumber *)item unsignedLongLongValue];
            buf_printf_hex("FRAME ", (uint64_t)value);
        }
    }
}

static void objc_uncaught_exception_handler(NSException *exception)
{
    if (g_crash_written) {
        _exit(134);
    }
    g_crash_written = 1;
    buf_reset();
    buf_puts("M3_CRASH_HARNESS_REPORT v1\n");
    buf_puts("PID ");
    buf_put_dec_i64((int64_t)getpid());
    buf_putc('\n');
    buf_puts("=== UNCAUGHT_OBJECTIVE_C_EXCEPTION ===\n");
    @try {
        NSString *name = [exception name];
        NSString *reason = [exception reason];
        const char *nameC = [name isKindOfClass:[NSString class]] ? [name UTF8String] : "(null)";
        const char *reasonC = [reason isKindOfClass:[NSString class]] ? [reason UTF8String] : "(null)";
        buf_puts("EXCEPTION_NAME ");
        buf_puts(nameC != NULL ? nameC : "(null)");
        buf_putc('\n');
        buf_puts("EXCEPTION_REASON ");
        buf_puts(reasonC != NULL ? reasonC : "(null)");
        buf_putc('\n');
        NSArray *symbols = [exception callStackSymbols];
        if (symbols != nil) {
            for (NSUInteger i = 0; i < [symbols count]; i++) {
                id line = [symbols objectAtIndex:i];
                if ([line isKindOfClass:[NSString class]]) {
                    buf_puts("OBJC_CALLSTACK ");
                    buf_puts([(NSString *)line UTF8String]);
                    buf_putc('\n');
                }
            }
        }
        append_exception_frames_from_array([exception callStackReturnAddresses]);
    } @catch (id ignored) {
        (void)ignored;
        buf_puts("EXCEPTION_HANDLER_FAILED\n");
    }
    buf_puts("=== FRAMES ===\n");
    {
        void *bt[64];
        int n = backtrace(bt, 64);
        for (int i = 0; i < n; i++)
            buf_printf_hex("FRAME ", (uint64_t)(uintptr_t)bt[i]);
    }
    buf_puts("=== END_FRAMES ===\n");
    append_images_section();
    buf_puts("=== END_REPORT ===\n");
    write_report_file(g_buffer, g_buffer_len, 1);
    _exit(134);
}

/* ---- C++ terminate handler --------------------------------------------- */

static void cpp_terminate_handler(void)
{
    if (g_crash_written) {
        _exit(134);
    }
    /* An Objective-C exception is implemented as a C++ exception on Darwin.
       Rethrow it here so catch(id) recovers the NSException and routes it to
       the Objective-C uncaught handler instead of misreporting it as a C++
       termination.  (This is the same dispatch libobjc's _objc_terminate
       performs; replacing std::set_terminate shadows it.) */
    @try {
        throw;
    } @catch (id exc) {
        objc_uncaught_exception_handler((NSException *)exc);
    } @catch (...) {
        /* fall through to the C++ terminate report below */
    }
    if (g_crash_written)
        _exit(134);
    g_crash_written = 1;
    buf_reset();
    buf_puts("M3_CRASH_HARNESS_REPORT v1\n");
    buf_puts("PID ");
    buf_put_dec_i64((int64_t)getpid());
    buf_putc('\n');
    buf_puts("=== CXX_TERMINATE ===\n");
    const std::type_info *type = abi::__cxa_current_exception_type();
    if (type != NULL) {
        buf_puts("CXX_EXCEPTION_TYPE ");
        buf_puts(type->name() != NULL ? type->name() : "(null)");
        buf_putc('\n');
    } else {
        buf_puts("CXX_EXCEPTION_TYPE (none)\n");
    }
    buf_puts("=== FRAMES ===\n");
    {
        void *bt[64];
        int n = backtrace(bt, 64);
        for (int i = 0; i < n; i++)
            buf_printf_hex("FRAME ", (uint64_t)(uintptr_t)bt[i]);
    }
    buf_puts("=== END_FRAMES ===\n");
    append_images_section();
    buf_puts("=== END_REPORT ===\n");
    write_report_file(g_buffer, g_buffer_len, 1);
    _exit(134);
}

/* ---- constructor -------------------------------------------------------- */

__attribute__((constructor)) static void m3_crash_harness_init(void)
{
    const char *path = getenv("M3_CRASH_OUT");
    if (path != NULL && path[0] != '\0') {
        size_t len = strlen(path);
        if (len >= sizeof(g_out_path))
            len = sizeof(g_out_path) - 1;
        memcpy(g_out_path, path, len);
        g_out_path[len] = '\0';
    }

    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp = g_alt_stack;
    ss.ss_size = sizeof(g_alt_stack);
    ss.ss_flags = 0;
    sigaltstack(&ss, NULL);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    /* SIGTRAP is only reported on request: AppKit and Office use int3 as their own
       abort path (NSUnimplementedFunction, Merp's exception handler), and taking it
       over changes how those processes die.  M3_CATCH_TRAP=1 enables it for the
       debugging sessions that need the trap's backtrace. */
    const char *catchTrap = getenv("M3_CATCH_TRAP");
    if (catchTrap != NULL && catchTrap[0] == '1')
        sigaction(SIGTRAP, &sa, NULL);

    NSSetUncaughtExceptionHandler(objc_uncaught_exception_handler);
    std::set_terminate(cpp_terminate_handler);
    g_harness_loaded = 1;

    snapshot_images();
    buf_reset();
    buf_puts("M3_CRASH_HARNESS_LOADED pid=");
    buf_put_dec_i64((int64_t)getpid());
    buf_putc('\n');
    write_report_file(g_buffer, g_buffer_len, 0);
}
