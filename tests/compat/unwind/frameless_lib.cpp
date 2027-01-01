// Compiled with -fomit-frame-pointer by run.sh to produce Apple compact unwind
// STACK_IMMD (0x02) and STACK_IND (0x03) encodings (plus multi-reg permutation).
extern "C" __attribute__((noinline)) void fl_throw_now(int v) { throw v; }
extern "C" volatile long fl_sink = 0;

namespace {
struct FlCleanup {
    int *dtors;
    ~FlCleanup() { ++(*dtors); }
};
} // namespace

extern "C" __attribute__((noinline)) long fl_saved_regs_throw(int a, int *dtors) {
    FlCleanup c{dtors};
    register long v12 asm("r12") = a + 11;
    register long v13 asm("r13") = a + 23;
    register long v14 asm("r14") = a + 37;
    register long v15 asm("r15") = a + 41;
    register long vbx asm("rbx") = a + 53;
    asm volatile("" : "+r"(v12), "+r"(v13), "+r"(v14), "+r"(v15), "+r"(vbx));
    volatile long pad[8];
    pad[0] = a;
    fl_throw_now(a);
    asm volatile("" : "+r"(v12), "+r"(v13), "+r"(v14), "+r"(v15), "+r"(vbx));
    fl_sink = pad[0];
    return v12 + v13 + v14 + v15 + vbx;
}

extern "C" __attribute__((noinline)) long fl_big_stack_throw(int a, int *dtors) {
    FlCleanup c{dtors};
    register long v14 asm("r14") = a * 3 + 17;
    volatile long big[12000];
    big[0] = a;
    big[11999] = a + 7;
    asm volatile("" : "+r"(v14) : "m"(big[0]), "m"(big[11999]));
    fl_throw_now(a + 1);
    asm volatile("" : "+r"(v14));
    fl_sink = big[0] + big[11999];
    return v14 + big[0];
}
