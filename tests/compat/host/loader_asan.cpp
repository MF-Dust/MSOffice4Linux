// Host-side ASan/UBSan verification of non-executing preflight and mapping perms.
#include "loader.h"
#include "preflight.h"
#include "lifecycle.h"
#include "tls.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>

using namespace guest_macho;

static bool range_non_exec_in_proc_maps(uintptr_t lo, uintptr_t hi) {
    std::ifstream in("/proc/self/maps");
    if (!in)
        return false;
    std::string line;
    while (std::getline(in, line)) {
        unsigned long long a = 0, b = 0;
        char perms[8] = {0};
        if (std::sscanf(line.c_str(), "%llx-%llx %7s", &a, &b, perms) != 3)
            continue;
        uintptr_t la = static_cast<uintptr_t>(a), lb = static_cast<uintptr_t>(b);
        if (lb > lo && la < hi) { // overlaps guest image mapping
            if (perms[2] == 'x') {
                std::fprintf(stderr, "executable mapping overlapped guest image: %s\n", line.c_str());
                return false;
            }
        }
    }
    return true;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s preflight|exec EXE [expected_exit]\n", argv[0]);
        return 2;
    }
    std::string mode = argv[1];
    std::string exe = argv[2];
    try {
        if (mode == "preflight") {
            bool ok1 = false, ok2 = false;
            std::string j1 = run_preflight_json(exe, ok1);
            std::string j2 = run_preflight_json(exe, ok2);
            if (!ok1 || !ok2 || j1 != j2) {
                std::fprintf(stderr, "preflight not ok or not deterministic (ok1=%d ok2=%d)\n--- j2 ---\n%s\n", ok1, ok2, j2.c_str());
                return 1;
            }
            LoadedProgram prog(exe);
            prog.discover();
            prog.map_rebase_bind(false);
            prog.validate_tables_and_tls(false);
            for (auto *img : prog.init_order()) {
                uintptr_t lo = reinterpret_cast<uintptr_t>(img->memory);
                uintptr_t hi = lo + (img->end - img->base);
                if (!range_non_exec_in_proc_maps(lo, hi))
                    return 1;
            }
            // If root exports a uint32_t named _g_init_ran, verify constructors never ran.
            const auto &defs = prog.root()->exports.definitions;
            auto it = defs.find("_g_init_ran");
            if (it != defs.end()) {
                uint32_t v = 0;
                std::memcpy(&v, reinterpret_cast<const void *>(prog.root()->address_of(it->second)), 4);
                if (v != 0) {
                    std::fprintf(stderr, "constructor side effect observed in preflight: %u\n", v);
                    return 1;
                }
            }
            std::puts("HOST_PREFLIGHT_ASAN_OK");
            return 0;
        } else if (mode == "exec") {
            int expected = argc >= 4 ? std::atoi(argv[3]) : 0;
            for (int round = 0; round < 3; ++round) {
                int ret = 0;
                {
                    LoadedProgram prog(exe);
                    prog.discover();
                    prog.map_rebase_bind(true);
                    prog.validate_tables_and_tls(true);
                    int gargc = 1;
                    char arg0[] = "guest";
                    char *gargv[] = {arg0, nullptr};
                    char *envp[] = {nullptr};
                    char *apple[] = {arg0, nullptr};
                    prog.run_initializers(gargc, gargv, envp, apple);
                    ret = prog.call_main(gargc, gargv, envp, apple);
                    ret = guest_lifecycle::finish_normal_exit(ret);
                    std::fflush(nullptr);
                    guest_tls::reset();
                }
                if ((ret & 0xff) != (expected & 0xff)) {
                    std::fprintf(stderr, "round %d exec returned %d expected %d\n", round, ret, expected);
                    return 1;
                }
                try {
                    throw 12345;
                } catch (int v) {
                    if (v != 12345) return 1;
                }
            }
            std::puts("HOST_EXEC_ASAN_OK");
            std::puts("POST_UNLOAD_HOST_THROW_OK");
            return 0;
        }
    } catch (const LoadFailure &e) {
        std::fprintf(stderr, "LoadFailure: %s (stage=%s code=%s)\n", e.message.c_str(), stage_name(e.stage), e.code.c_str());
        return 126;
    }
    return 2;
}
