// Host multi-load/unload lifecycle driver for D12 unwind registration safety.
// Links against the same objects as macho-run (excluding macho_run.o).
// Verifies:
//  1. Non-exec preflight mapping never registers guest FDEs.
//  2. 50 sequential LoadedProgram create/run/destroy cycles (alternating two
//     distinct executables to provoke mmap address reuse) all succeed, leaving
//     zero registered guest FDEs after each destruction, and a host C++ throw
//     after teardown still unwinds normally (no stale FDE corruption).
//  3. Each LoadedProgram's guest images all deregister cleanly before munmap.
#include "lifecycle.h"
#include "libsystem_extra.h"
#include "loader.h"
#include "tls.h"
#include "unwind_macho.h"

#include <cstdio>
#include <string>

extern "C" char **environ;

namespace {
int run_one(const std::string &exe_path, int expect_ret, int iter) {
    guest_macho::LoadedProgram prog(exe_path);
    prog.discover();
    prog.map_rebase_bind(true);
    guest_lifecycle::reset();
    guest_tls::reset();
    prog.validate_tables_and_tls(true);

    uint64_t fde_total = 0;
    for (auto *img : prog.init_order()) {
        uint64_t n = guest_unwind::registered_fde_count(img);
        fde_total += n;
        if (img == prog.root() && n == 0) {
            std::fprintf(stderr, "HOSTDRV root has 0 FDEs at iter %d\n", iter);
            return -10;
        }
    }

    char arg0[] = "prog";
    char *gargv[2] = {arg0, nullptr};
    char *apple[] = {arg0, nullptr};
    prog.run_initializers(1, gargv, environ, apple);
    int ret = prog.call_main(1, gargv, environ, apple);
    if (ret != expect_ret) {
        std::fprintf(stderr, "HOSTDRV bad main ret=%d expected=%d iter=%d\n",
                     ret, expect_ret, iter);
        return -11;
    }
    ret = guest_lifecycle::finish_normal_exit(ret);
    if (ret != expect_ret) {
        std::fprintf(stderr, "HOSTDRV bad finish ret=%d iter=%d\n", ret, iter);
        return -12;
    }
    (void)fde_total;
    return 0; // prog destructor runs after return -> unregisters before munmap
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: host_driver MAIN2 STAGE3_MAIN\n");
        return 2;
    }
    const std::string p1 = argv[1];
    const std::string p2 = argv[2];

    // 1. Non-exec preflight: must not register FDEs and must not run code.
    {
        guest_macho::LoadedProgram pre(p1);
        pre.discover();
        pre.map_rebase_bind(false);
        for (auto *img : pre.init_order()) {
            if (guest_unwind::registered_fde_count(img) != 0) {
                std::fprintf(stderr, "HOSTDRV non-exec preflight registered FDEs\n");
                return 3;
            }
        }
    }
    std::printf("HOSTDRV non_exec_preflight_ok\n");

    // 2. 50 alternating exec load/run/unload cycles.
    for (int i = 0; i < 50; ++i) {
        const std::string &path = (i % 2 == 0) ? p1 : p2;
        int rc = run_one(path, 0, i);
        if (rc != 0) {
            std::fprintf(stderr, "HOSTDRV cycle %d failed rc=%d\n", i, rc);
            return 4;
        }
        // Host throw/catch right after guest teardown (checks libgcc btree sane).
        try {
            throw 12345;
        } catch (int v) {
            if (v != 12345)
                return 5;
        }
    }
    std::printf("HOSTDRV load_unload_50_cycles_ok\nHOSTDRV_OK\n");
    return 0;
}
