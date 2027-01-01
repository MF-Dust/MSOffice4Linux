#include <stdint.h>

extern int puts(const char *s);
extern __thread int tls_a_value;
__thread int reg_local_init = 31415;

void *g_probe_desc = 0;
uint64_t g_probe_out[32];
uint64_t g_xmm_magic[16] __attribute__((aligned(16))) = {
    0x0706050403020100ULL, 0x0f0e0d0c0b0a0908ULL,
    0x1716151413121110ULL, 0x1f1e1d1c1b1a1918ULL,
    0x2726252423222120ULL, 0x2f2e2d2c2b2a2928ULL,
    0x3736353433323130ULL, 0x3f3e3d3c3b3a3938ULL,
    0x4746454443424140ULL, 0x4f4e4d4c4b4a4948ULL,
    0x5756555453525150ULL, 0x5f5e5d5c5b5a5958ULL,
    0x6766656463626160ULL, 0x6f6e6d6c6b6a6968ULL,
    0x7776757473727170ULL, 0x7f7e7d7c7b7a7978ULL,
};

// Naked-style probe written in module-level assembly so stack alignment and
// register values are exact regardless of the surrounding C compiler's codegen.
__asm__(
    ".text\n"
    ".globl _guest_tlv_reg_probe\n"
    ".p2align 4\n"
    "_guest_tlv_reg_probe:\n"
    "subq $8, %rsp\n"
    "movdqu _g_xmm_magic(%rip), %xmm0\n"
    "movdqu _g_xmm_magic+16(%rip), %xmm1\n"
    "movdqu _g_xmm_magic+32(%rip), %xmm2\n"
    "movdqu _g_xmm_magic+48(%rip), %xmm3\n"
    "movdqu _g_xmm_magic+64(%rip), %xmm4\n"
    "movdqu _g_xmm_magic+80(%rip), %xmm5\n"
    "movdqu _g_xmm_magic+96(%rip), %xmm6\n"
    "movdqu _g_xmm_magic+112(%rip), %xmm7\n"
    "movabsq $0x0102030405060708, %rsi\n"
    "movabsq $0x1112131415161718, %rdx\n"
    "movabsq $0x2122232425262728, %rcx\n"
    "movabsq $0x3132333435363738, %r8\n"
    "movabsq $0x4142434445464748, %r9\n"
    "movabsq $0x5152535455565758, %r10\n"
    "movabsq $0x6162636465666768, %r11\n"
    "movq _g_probe_desc(%rip), %rdi\n"
    "callq *(%rdi)\n"
    "movq %rax, _g_probe_out(%rip)\n"
    "movq %rdi, _g_probe_out+8(%rip)\n"
    "movq %rsi, _g_probe_out+16(%rip)\n"
    "movq %rdx, _g_probe_out+24(%rip)\n"
    "movq %rcx, _g_probe_out+32(%rip)\n"
    "movq %r8, _g_probe_out+40(%rip)\n"
    "movq %r9, _g_probe_out+48(%rip)\n"
    "movq %r10, _g_probe_out+56(%rip)\n"
    "movq %r11, _g_probe_out+64(%rip)\n"
    "movdqu %xmm0, _g_probe_out+72(%rip)\n"
    "movdqu %xmm1, _g_probe_out+88(%rip)\n"
    "movdqu %xmm2, _g_probe_out+104(%rip)\n"
    "movdqu %xmm3, _g_probe_out+120(%rip)\n"
    "movdqu %xmm4, _g_probe_out+136(%rip)\n"
    "movdqu %xmm5, _g_probe_out+152(%rip)\n"
    "movdqu %xmm6, _g_probe_out+168(%rip)\n"
    "movdqu %xmm7, _g_probe_out+184(%rip)\n"
    "addq $8, %rsp\n"
    "retq\n"
);

void guest_tlv_reg_probe(void);

static void *desc_of_reg_local(void) {
    void *p;
    __asm__("movq _reg_local_init@TLVP(%%rip), %0" : "=r"(p));
    return p;
}

static void *desc_of_extern_tls_a(void) {
    void *p;
    __asm__("movq _tls_a_value@TLVP(%%rip), %0" : "=r"(p));
    return p;
}

static int probe_one(void *desc, int expected_val) {
    static const uint64_t want_gpr[8] = {
        0, // rdi checked separately against desc
        0x0102030405060708ULL,
        0x1112131415161718ULL,
        0x2122232425262728ULL,
        0x3132333435363738ULL,
        0x4142434445464748ULL,
        0x5152535455565758ULL,
        0x6162636465666768ULL,
    };
    g_probe_desc = desc;
    guest_tlv_reg_probe();
    if (g_probe_out[0] == 0 || ((int *)g_probe_out[0] != 0 && *(int *)g_probe_out[0] != expected_val))
        return 1;
    if (g_probe_out[1] != (uint64_t)(uintptr_t)desc) return 2; // rdi preserved!
    for (int i = 1; i < 8; ++i)
        if (g_probe_out[i + 1] != want_gpr[i]) return 10 + i;
    for (int i = 0; i < 16; ++i) {
        uint64_t got = ((uint64_t *)&g_probe_out[9])[i];
        if (got != g_xmm_magic[i]) return 30 + i;
    }
    return 0;
}

int tls_reg_check_all(void) {
    int r = probe_one(desc_of_reg_local(), reg_local_init);
    if (r) return 100 + r;
    if (reg_local_init != 31415) return 199;
    reg_local_init = 2718;
    int *p = (int *)g_probe_out[0];
    if (*p != 2718) return 200;

    int ext_val = tls_a_value;
    r = probe_one(desc_of_extern_tls_a(), ext_val);
    if (r) return 300 + r;
    return 0;
}

int main(void) {
    int r = tls_reg_check_all();
    if (r != 0) {
        puts("TLS_REG_FAIL");
        return r;
    }
    puts("TLS_REG_OK");
    return 0;
}
