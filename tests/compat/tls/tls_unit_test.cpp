#include "tls.h"

#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

extern "C" void macho_tls_test_fail_alloc(int enable);

namespace {
int g_passed = 0, g_failed = 0;

void check(bool ok, const char *name) {
    if (ok) {
        ++g_passed;
        std::printf("PASS unit_%s\n", name);
    } else {
        ++g_failed;
        std::printf("FAIL unit_%s\n", name);
        std::fflush(stdout);
    }
}

constexpr uint64_t kPrefBase = 0x100000;
constexpr size_t kMemSize = 0x4000;

struct FakeImage {
    uint8_t *mem = static_cast<uint8_t *>(::mmap(nullptr, kMemSize, PROT_READ | PROT_WRITE,
                                                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    guest_tls::ImageTlsSpec spec;
    uint64_t desc_addr = kPrefBase + 0x800; // section at mem + 0x800

    FakeImage() {
        spec.image_base_mem = mem;
        spec.preferred_base = kPrefBase;
        guest_tls::SectionRange reg;
        reg.addr = kPrefBase + 0x100;
        reg.size = 64;
        reg.offset = 0x100;
        reg.seg_vmaddr = kPrefBase;
        reg.seg_vmsize = 0x2000;
        reg.seg_filesize = 0x1000;
        reg.type = 0x11;
        reg.align = 6;
        reg.initprot = PROT_READ | PROT_WRITE;
        spec.sections.push_back(reg);

        guest_tls::SectionRange vars;
        vars.addr = desc_addr;
        vars.size = 48;
        vars.offset = 0x800;
        vars.seg_vmaddr = kPrefBase;
        vars.seg_vmsize = 0x2000;
        vars.seg_filesize = 0x1000;
        vars.type = 0x13;
        vars.align = 3;
        vars.initprot = PROT_READ | PROT_WRITE;
        spec.sections.push_back(vars);

        // Template pattern: fill 64 bytes and store marker int at offset 16.
        for (int i = 0; i < 64; ++i)
            mem[0x100 + i] = static_cast<uint8_t>(0xA0 + i);
        int32_t marker = 0x12345678;
        std::memcpy(mem + 0x100 + 16, &marker, 4);

        for (int d = 0; d < 2; ++d) {
            uint8_t *desc = mem + 0x800 + d * 24;
            uint64_t bogus_thunk = 0xdeadbeef00000000ULL + d;
            uint64_t disk_off = d == 0 ? 0 : 16;
            std::memcpy(desc, &bogus_thunk, 8);
            std::memcpy(desc + 16, &disk_off, 8);
        }
    }
    ~FakeImage() { ::munmap(mem, kMemSize); }
    uint8_t *desc(int i) const { return mem + 0x800 + i * 24; }

    guest_tls::SectionRange &reg() { return spec.sections[0]; }
    guest_tls::SectionRange &vars() { return spec.sections[1]; }
    void set_desc_offset(int i, uint64_t off) {
        std::memcpy(desc(i) + 16, &off, 8);
    }
};

void snapshot_descs(const FakeImage &f, uint8_t out[48]) {
    std::memcpy(out, f.desc(0), 48);
}

bool descriptors_match(const uint8_t before[48], const FakeImage &f) {
    return std::memcmp(before, f.desc(0), 48) == 0;
}

int run_forked_child(void (*fn)()) {
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        // Quiet stdout in fatal-exit children; stderr is already short and explicit.
        fn();
        _exit(0);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    return -2;
}

FakeImage *g_child_img = nullptr;

void child_unknown_desc() {
    guest_tls::resolve_address(reinterpret_cast<void *>(0x1234));
}

void child_null_desc() { guest_tls::resolve_address(nullptr); }

void child_mid_desc() {
    guest_tls::resolve_address(g_child_img->desc(0) + 8);
}

void child_past_desc() {
    guest_tls::resolve_address(g_child_img->desc(1) + 24);
}

void child_thunk_unknown() {
    guest_tls::guest_tlv_thunk(reinterpret_cast<void *>(0x99999));
}

void child_alloc_fail_inject() {
    macho_tls_test_fail_alloc(1);
    guest_tls::resolve_address(g_child_img->desc(0));
    macho_tls_test_fail_alloc(0);
}

} // namespace

int main() {
    // 1. Valid two-descriptor image + guest_tlv_thunk + per-thread isolation/cleanup.
    {
        guest_tls::reset();
        FakeImage f;
        std::string err;
        bool ok = guest_tls::prepare_images({f.spec}, err);
        check(ok, "prepare_valid");

        uint64_t th0 = 0, key0 = 0, off0 = 0, off1 = 0;
        std::memcpy(&th0, f.desc(0), 8);
        std::memcpy(&key0, f.desc(0) + 8, 8);
        std::memcpy(&off0, f.desc(0) + 16, 8);
        std::memcpy(&off1, f.desc(1) + 16, 8);
        check(th0 == reinterpret_cast<uintptr_t>(&guest_tls::guest_tlv_thunk) && off0 == 0 && off1 == 16,
              "thunk_installed_and_disk_offset_preserved");

        void *p0 = guest_tls::resolve_address(f.desc(0));
        void *p1 = guest_tls::resolve_address(f.desc(1));
        void *p0b = guest_tls::guest_tlv_thunk(f.desc(0)); // direct call through asm trampoline
        check(p0 && p0 == p0b && static_cast<uint8_t *>(p1) - static_cast<uint8_t *>(p0) == 16 &&
                  std::memcmp(p0, f.mem + 0x100, 64) == 0,
              "resolve_offset_and_template_copy");
        auto st1 = guest_tls::stats();
        check(st1.total_thread_allocations == 1 && st1.live_blocks_current_thread == 1 &&
                  st1.descriptor_count == 2 && st1.image_count == 1,
              "stats_same_image_shared_block");

        constexpr int kThreads = 6;
        std::vector<uint64_t> addrs(kThreads, 0);
        std::vector<int> ok_arr(kThreads, 0);
        pthread_barrier_t bar;
        pthread_barrier_init(&bar, nullptr, kThreads);
        std::thread threads[kThreads];
        for (int i = 0; i < kThreads; ++i) {
            threads[i] = std::thread([&, i] {
                uint64_t m = 100 + i;
                void *a = guest_tls::resolve_address(f.desc(0));
                void *b = guest_tls::guest_tlv_thunk(f.desc(1));
                std::memcpy(a, &m, 8);
                addrs[i] = reinterpret_cast<uintptr_t>(a);
                pthread_barrier_wait(&bar); // all threads hold live blocks simultaneously
                uint64_t got = 0;
                std::memcpy(&got, a, 8);
                ok_arr[i] = (got == m && static_cast<uint8_t *>(b) - static_cast<uint8_t *>(a) == 16) ? 1 : 0;
                pthread_barrier_wait(&bar);
            });
        }
        for (auto &t : threads)
            t.join();
        pthread_barrier_destroy(&bar);
        bool distinct = true, vals_ok = true;
        for (int i = 0; i < kThreads; ++i) {
            if (!ok_arr[i])
                vals_ok = false;
            for (int j = i + 1; j < kThreads; ++j)
                if (addrs[i] == addrs[j])
                    distinct = false;
        }
        auto st2 = guest_tls::stats();
        check(distinct && vals_ok, "threads_isolated");
        check(st2.total_thread_frees == kThreads && st2.total_thread_allocations == kThreads + 1 &&
                  st2.live_blocks_current_thread == 1,
              "thread_exit_cleanup_frees_blocks");
        // Main thread block freed by reset.
        guest_tls::reset();
        check(guest_tls::stats().live_blocks_current_thread == 0, "reset_frees_main_blocks");
    }

    // 2. Pure import specs: empty sections or only 0x14 pointers, non-TLS ignored, 0x15 rejected.
    {
        guest_tls::reset();
        FakeImage f;
        guest_tls::ImageTlsSpec empty_spec;
        empty_spec.image_base_mem = f.mem;
        empty_spec.preferred_base = kPrefBase;
        std::string err;
        check(guest_tls::prepare_images({empty_spec}, err), "pure_import_empty_sections");

        guest_tls::reset();
        guest_tls::SectionRange ptrs;
        ptrs.addr = kPrefBase + 0x900;
        ptrs.size = 16;
        ptrs.offset = 0x900;
        ptrs.seg_vmaddr = kPrefBase;
        ptrs.seg_vmsize = 0x2000;
        ptrs.seg_filesize = 0x1000;
        ptrs.type = 0x14;
        ptrs.align = 3;
        ptrs.initprot = PROT_READ | PROT_WRITE;
        guest_tls::ImageTlsSpec ptr_spec = empty_spec;
        ptr_spec.sections = {ptrs};
        check(guest_tls::prepare_images({ptr_spec}, err), "pure_import_only_0x14");

        guest_tls::reset();
        guest_tls::SectionRange non_tls;
        non_tls.addr = 3;
        non_tls.size = 999999;
        non_tls.type = 1; // S_REGULAR, must be ignored
        non_tls.align = 25;
        guest_tls::ImageTlsSpec nt_spec = ptr_spec;
        nt_spec.sections = {non_tls};
        check(guest_tls::prepare_images({nt_spec}, err), "non_tls_sections_ignored");

        guest_tls::reset();
        guest_tls::SectionRange init_cb = ptrs;
        init_cb.type = 0x15;
        guest_tls::ImageTlsSpec cb_spec = ptr_spec;
        cb_spec.sections = {init_cb};
        err.clear();
        bool ok = guest_tls::prepare_images({cb_spec}, err);
        check(!ok && err.find("thread-local initializer callbacks are unsupported") != std::string::npos,
              "reject_0x15_message");
    }

    // 3. Error branches (each checks rejection message and zero descriptor writes on failure).
    auto expect_bad = [](FakeImage &f, const char *substr, const char *name) {
        guest_tls::reset();
        uint8_t before[48];
        snapshot_descs(f, before);
        std::string err;
        bool ok = guest_tls::prepare_images({f.spec}, err);
        bool pass = !ok && std::string::npos != err.find(substr) && descriptors_match(before, f);
        if (!pass)
            std::printf("  detail err='%s' ok=%d\n", err.c_str(), (int)ok);
        check(pass, name);
    };

    {
        FakeImage f; // no template sections at all
        f.spec.sections.erase(f.spec.sections.begin());
        expect_bad(f, "TLS descriptor offset outside template", "zero_length_template_with_desc");
    }
    {
        FakeImage f;
        f.set_desc_offset(1, 64); // == template_size
        expect_bad(f, "TLS descriptor offset outside template", "offset_equal_template_size");
    }
    {
        FakeImage f;
        f.set_desc_offset(0, 0xfffffffffffffff8ULL);
        expect_bad(f, "TLS descriptor offset outside template", "offset_huge_overflow");
    }
    {
        FakeImage f;
        f.vars().size = 25;
        expect_bad(f, "invalid TLS variables descriptor section", "desc_size_not_multiple_24");
    }
    {
        FakeImage f;
        f.vars().size = 0;
        expect_bad(f, "invalid TLS variables descriptor section", "desc_size_zero");
    }
    {
        FakeImage f;
        f.vars().addr += 4;
        expect_bad(f, "invalid TLS variables descriptor section", "desc_addr_not_8_aligned");
    }
    {
        FakeImage f;
        f.reg().size = UINT64_MAX - f.reg().addr + 8; // addr + size overflow
        expect_bad(f, "overflow", "section_addr_plus_size_overflow");
    }
    {
        FakeImage f;
        f.reg().addr = f.reg().seg_vmaddr - 1;
        expect_bad(f, "below segment vmaddr", "section_below_seg_vmaddr");
    }
    {
        FakeImage f;
        f.reg().size = 0x2000;
        expect_bad(f, "outside segment vm range", "section_exceeds_seg_vmsize");
    }
    {
        FakeImage f;
        f.reg().seg_filesize = 0x120; // delta=0x100, size=0x40 -> exceeds filesize
        expect_bad(f, "invalid TLS regular data section", "regular_not_file_backed");
    }
    {
        FakeImage f;
        f.reg().align = 20;
        expect_bad(f, "alignment exponent", "align_exponent_20");
    }
    {
        FakeImage f;
        f.reg().addr += 4; // align=6 (64B) but addr not 64B aligned
        expect_bad(f, "misaligned", "addr_not_aligned_to_align_exp");
    }
    {
        FakeImage f;
        f.reg().initprot |= PROT_EXEC;
        expect_bad(f, "invalid TLS regular data section", "regular_prot_exec_rejected");
    }
    {
        FakeImage f;
        f.reg().initprot = PROT_WRITE;
        expect_bad(f, "invalid TLS regular data section", "regular_without_prot_read_rejected");
    }
    {
        FakeImage f;
        f.reg().size = 0;
        expect_bad(f, "invalid TLS regular data section", "regular_size_zero_rejected");
    }
    {
        FakeImage f;
        guest_tls::SectionRange zf = f.reg();
        zf.type = 0x12;
        zf.size = 0;
        zf.addr = kPrefBase + 0x400;
        f.spec.sections.push_back(zf);
        expect_bad(f, "invalid TLS zerofill section", "zerofill_size_zero_rejected");
    }
    {
        FakeImage f;
        f.vars().initprot = PROT_READ; // no PROT_WRITE
        expect_bad(f, "invalid TLS variables descriptor section", "desc_segment_readonly_rejected");
    }
    {
        FakeImage f;
        guest_tls::SectionRange p = f.vars();
        p.type = 0x14;
        p.size = 12;
        p.initprot = PROT_READ;
        guest_tls::ImageTlsSpec s = f.spec;
        s.sections = {p};
        guest_tls::reset();
        std::string err;
        bool ok = guest_tls::prepare_images({s}, err);
        check(!ok, "var_ptr_size_not_8_rejected");

        s.sections[0].size = 16;
        s.sections[0].initprot = PROT_WRITE;
        guest_tls::reset();
        ok = guest_tls::prepare_images({s}, err);
        check(!ok, "var_ptr_without_prot_read_rejected");
    }

    // Duplicate initialization and batch atomicity (zero partial writes across images).
    {
        guest_tls::reset();
        FakeImage a, b;
        std::string err;
        check(guest_tls::prepare_images({a.spec}, err), "first_prepare_for_dup_test");
        // Second call re-registering a's descriptors fails; a stays functional.
        bool dup = !guest_tls::prepare_images({a.spec}, err) &&
                   err.find("duplicate TLS descriptor") != std::string::npos;
        check(dup, "duplicate_prepare_rejected");

        // Batch with a fresh valid image b followed by a duplicate of a's descriptors:
        // must fail with zero writes to b's descriptors.
        guest_tls::ImageTlsSpec overlap_b = b.spec;
        overlap_b.sections[1].addr = a.spec.sections[1].addr; // force descriptor overlap
        uint8_t b_before[48];
        snapshot_descs(b, b_before);
        err.clear();
        bool batch_dup = !guest_tls::prepare_images({b.spec, overlap_b}, err) &&
                         err.find("duplicate TLS descriptor") != std::string::npos &&
                         descriptors_match(b_before, b);
        check(batch_dup, "batch_duplicate_atomic_no_partial_writes");

        // Batch where first is valid and second fails offset validation: zero writes anywhere.
        FakeImage c, d;
        d.set_desc_offset(0, 99999);
        uint8_t c_before[48], d_before[48];
        snapshot_descs(c, c_before);
        snapshot_descs(d, d_before);
        err.clear();
        bool batch_atomic = !guest_tls::prepare_images({c.spec, d.spec}, err) &&
                            descriptors_match(c_before, c) && descriptors_match(d_before, d);
        check(batch_atomic, "batch_validation_failure_atomic_zero_writes");

        // reset() allows preparing the same descriptors again.
        guest_tls::reset();
        err.clear();
        check(guest_tls::prepare_images({a.spec, b.spec}, err), "prepare_after_reset_succeeds");
    }

    // Unknown / misaligned descriptor pointers and alloc-failure injection (subprocesses).
    {
        guest_tls::reset();
        FakeImage f;
        std::string err;
        guest_tls::prepare_images({f.spec}, err);
        g_child_img = &f; // valid while forked children run (no exec, no deref of parent pointer outside child)
        check(run_forked_child(child_unknown_desc) == 126, "unknown_desc_pointer_exits_126");
        check(run_forked_child(child_null_desc) == 126, "null_desc_pointer_exits_126");
        check(run_forked_child(child_mid_desc) == 126, "mid_desc_unaligned_pointer_exits_126");
        check(run_forked_child(child_past_desc) == 126, "past_end_desc_pointer_exits_126");
        check(run_forked_child(child_thunk_unknown) == 126, "guest_tlv_thunk_unknown_desc_exits_126");
        macho_tls_test_fail_alloc(0);
        check(run_forked_child(child_alloc_fail_inject) == 126, "alloc_fail_injection_exits_126");
        macho_tls_test_fail_alloc(0);
        guest_tls::reset();
    }

    std::printf("TLS unit tests: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
