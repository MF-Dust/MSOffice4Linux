#define _GNU_SOURCE 1
/* Host ELF unwinder, dl_iterate_phdr coverage, and normal C++ catch probe. */
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <elf.h>

extern "C" int _Unwind_Backtrace(int (*trace)(void *, void *), void *arg);

struct HostTracker {
    static int destroyed;
    ~HostTracker() { destroyed++; }
};
int HostTracker::destroyed = 0;

struct HostEx { int v; };

__attribute__((noinline)) static int thrower_fn(int x) {
    if (x == 5) throw HostEx{0x55};
    return x;
}

__attribute__((noinline)) static int middle_fn(int x) {
    HostTracker t;
    return thrower_fn(x) + 1;
}

struct PhdrStats {
    int objects_total;
    int objects_with_pt_gnu_eh_frame;
    int gnu_eh_frame_phdr_segments_total;
};

static int phdr_cb(struct dl_phdr_info *info, size_t, void *data) {
    auto *st = static_cast<PhdrStats *>(data);
    st->objects_total++;
    int has = 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        if (info->dlpi_phdr[i].p_type == PT_GNU_EH_FRAME) {
            has = 1;
            st->gnu_eh_frame_phdr_segments_total++;
        }
    }
    if (has) st->objects_with_pt_gnu_eh_frame++;
    return 0;
}

static int contains_in_pt_load(uintptr_t addr) {
    struct Match { uintptr_t a; int found; } m{addr, 0};
    auto cb = [](struct dl_phdr_info *info, size_t, void *data) -> int {
        auto *mm = static_cast<Match *>(data);
        for (int i = 0; i < info->dlpi_phnum; i++) {
            const auto &p = info->dlpi_phdr[i];
            if (p.p_type == PT_LOAD) {
                uintptr_t lo = info->dlpi_addr + p.p_vaddr;
                uintptr_t hi = lo + p.p_memsz;
                if (mm->a >= lo && mm->a < hi) { mm->found = 1; return 1; }
            }
        }
        return 0;
    };
    dl_iterate_phdr(cb, &m);
    return m.found;
}

static int bt_cb(void *, void *arg) {
    int *count = static_cast<int *>(arg);
    (*count)++;
    return (*count >= 12) ? 1 : 0; /* non-zero _Unwind_Reason_Code stops backtrace cleanly */
}

int main() {
    try {
        int r = middle_fn(5);
        (void)r;
        printf("unexpected_no_throw=1\n");
        return 1;
    } catch (const HostEx &e) {
        printf("host_normal_catch_caught=%d\n", e.v == 0x55);
        printf("host_normal_catch_destroyed=%d\n", HostTracker::destroyed);
        fflush(stdout);
    }

    PhdrStats st{0, 0, 0};
    dl_iterate_phdr(phdr_cb, &st);
    void *anon = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    uintptr_t fn_addr = reinterpret_cast<uintptr_t>(&thrower_fn);
    int mmap_in_phdr = anon != MAP_FAILED ? contains_in_pt_load(reinterpret_cast<uintptr_t>(anon)) : -1;
    int fn_in_phdr = contains_in_pt_load(fn_addr);
    int bt_count = 0;
    int bt_rc = _Unwind_Backtrace(bt_cb, &bt_count);
    printf("phdr_objects_total=%d\n", st.objects_total);
    printf("phdr_with_PT_GNU_EH_FRAME=%d\n", st.objects_with_pt_gnu_eh_frame);
    printf("phdr_PT_GNU_EH_FRAME_segments_total=%d\n", st.gnu_eh_frame_phdr_segments_total);
    printf("anon_mmap_not_in_any_PT_LOAD=%d\n", mmap_in_phdr == 0);
    printf("host_func_in_PT_LOAD=%d\n", fn_in_phdr);
    printf("unwind_backtrace_frames=%d\n", bt_count);
    printf("unwind_backtrace_stop_rc=%d\n", bt_rc);
    fflush(stdout);

    int ok = (HostTracker::destroyed == 1 && st.objects_with_pt_gnu_eh_frame > 0 &&
              mmap_in_phdr == 0 && fn_in_phdr == 1 && bt_count >= 2);
    printf("RESULT=%s\n", ok ? "PASS" : "FAIL");
    fflush(stdout);
    return ok ? 0 : 1;
}
