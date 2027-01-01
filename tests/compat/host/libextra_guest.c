// Mach-O guest exercising OSAtomic, OSSpinLock, sincos_stret, crt_externs, _dyld_*.
extern int printf(const char *, ...);
extern int strcmp(const char *, const char *);
typedef struct { void *opaque1; long opaque2; } QHead;
extern int OSAtomicIncrement32(volatile int *);
extern int OSAtomicAdd32(int, volatile int *);
extern int OSAtomicAdd32Barrier(int, volatile int *);
extern long long OSAtomicIncrement64Barrier(volatile long long *);
extern int OSAtomicCompareAndSwap32(int, int, volatile int *);
extern void OSMemoryBarrier(void);
extern void OSSpinLockLock(volatile int *);
extern int OSSpinLockTry(volatile int *);
extern void OSSpinLockUnlock(volatile int *);
extern void OSAtomicEnqueue(volatile QHead *, void *, unsigned long);
extern void *OSAtomicDequeue(volatile QHead *, unsigned long);
struct Double2 { double s, c; };
struct Float2 { float s, c; };
extern struct Double2 __sincos_stret(double);
extern struct Float2 __sincosf_stret(float);
extern char ***_NSGetEnviron(void);
extern int *_NSGetArgc(void);
extern char ***_NSGetArgv(void);
extern char *_NSGetProgname(void);
extern void *_NSGetMachExecuteHeader(void);
extern int NXArgc;
extern char **NXArgv;
extern unsigned int _dyld_image_count(void);
extern const void *_dyld_get_image_header(unsigned int);
extern long _dyld_get_image_vmaddr_slide(unsigned int);
extern const char *_dyld_get_image_name(unsigned int);
extern void _dyld_register_func_for_add_image(void (*)(const void *, long));

static int added_cb_count = 0;
static void on_add(const void *mh, long slide) {
    (void)slide;
    if (mh) added_cb_count++;
}

struct Node { struct Node *next; int val; };

int main(int argc, char **argv) {
    volatile int a32 = 0;
    for (int i = 0; i < 1000; ++i) OSAtomicIncrement32(&a32);
    if (a32 != 1000) return 1;
    if (OSAtomicAdd32(-500, &a32) != 500 || a32 != 500) return 2;
    if (OSAtomicCompareAndSwap32(500, 700, &a32) != 1 || a32 != 700) return 3;
    if (OSAtomicCompareAndSwap32(500, 1, &a32) != 0 || a32 != 700) return 4;

    volatile long long a64 = 0;
    for (int i = 0; i < 500; ++i) OSAtomicIncrement64Barrier(&a64);
    if (a64 != 500) return 5;

    volatile int lock = 0;
    OSSpinLockLock(&lock);
    if (OSSpinLockTry(&lock) != 0) return 6;
    OSSpinLockUnlock(&lock);
    if (OSSpinLockTry(&lock) != 1) return 7;
    OSSpinLockUnlock(&lock);
    OSMemoryBarrier();

    volatile QHead qh = {0, 0};
    struct Node nodes[5];
    for (int i = 0; i < 5; ++i) { nodes[i].val = 10 + i; nodes[i].next = 0; OSAtomicEnqueue(&qh, &nodes[i], __builtin_offsetof(struct Node, next)); }
    int sum = 0;
    for (int i = 0; i < 5; ++i) {
        struct Node *n = (struct Node *)OSAtomicDequeue(&qh, __builtin_offsetof(struct Node, next));
        if (!n) return 8;
        sum += n->val;
    }
    if (sum != 60 || OSAtomicDequeue(&qh, 0) != 0) return 9;

    struct Double2 d = __sincos_stret(0.5);
    if (d.s < 0.4794 || d.s > 0.4795 || d.c < 0.8775 || d.c > 0.8776) return 10;
    struct Float2 f = __sincosf_stret(0.5f);
    if (f.s < 0.479f || f.s > 0.480f || f.c < 0.877f || f.c > 0.878f) return 11;

    if (*_NSGetArgc() != argc || NXArgc != argc || *_NSGetArgv() != argv || NXArgv != argv) return 12;
    if (_NSGetEnviron() == 0 || _NSGetProgname() == 0) return 13;
    if (_NSGetMachExecuteHeader() == 0) return 14;
    if (_dyld_image_count() < 1 || _dyld_get_image_header(0) == 0 || _dyld_get_image_name(0) == 0) return 15;
    _dyld_register_func_for_add_image(on_add);
    if (added_cb_count != (int)_dyld_image_count()) return 16;

    printf("LIBEXTRA_GUEST_OK images=%u\n", _dyld_image_count());
    return 0;
}
