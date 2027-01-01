// Multi-threaded host driver for guest Darwin TLV (D9.2).
// Usage: host_driver <path-to-tls-test-executable>
#include "lifecycle.h"
#include "loader.h"
#include "tls.h"

#include <pthread.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const char *msg) {
    if (ok) {
        std::printf("PASS host_%s\n", msg);
    } else {
        ++g_failures;
        std::printf("FAIL host_%s\n", msg);
        std::fflush(stdout);
    }
}

uintptr_t find_export(guest_macho::LoadedProgram &prog, const char *name) {
    const auto &defs = prog.root()->exports.definitions;
    std::string underscored = std::string("_") + name;
    auto it = defs.find(underscored);
    if (it != defs.end())
        return prog.root()->address_of(it->second);
    it = defs.find(name);
    if (it != defs.end())
        return prog.root()->address_of(it->second);
    std::fprintf(stderr, "host_driver: missing export %s\n", name);
    std::exit(2);
}

using ProbeInitial = int (*)(uint64_t);
using ProbeCollect = int (*)(uint64_t, uint64_t *, uint64_t *);

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s GUEST_EXE\n", argv[0]);
        return 2;
    }
    const char *exe_path = argv[1];
    char *gargv[] = {const_cast<char *>(exe_path), nullptr};
    char *envp[] = {nullptr};
    char *apple[] = {const_cast<char *>(exe_path), nullptr};

    int final_rc = 1;
    {
        guest_macho::LoadedProgram prog(exe_path);
        prog.discover();
        prog.map_rebase_bind(true);
        guest_lifecycle::reset();
        guest_tls::reset();
        prog.validate_tables_and_tls(true);

        auto probe_init = reinterpret_cast<ProbeInitial>(find_export(prog, "tls_probe_initial"));
        auto probe_collect = reinterpret_cast<ProbeCollect>(find_export(prog, "tls_probe_verify_and_collect"));

        int gargc = 1;
        prog.run_initializers(gargc, gargv, envp, apple);
        int main_rc = prog.call_main(gargc, gargv, envp, apple);
        check(main_rc == 0, "call_main_initial_values_and_alignment");

        auto st_after_main = guest_tls::stats();
        check(st_after_main.image_count >= 3 && st_after_main.descriptor_count >= 8 &&
                  st_after_main.total_thread_allocations >= 2,
              "stats_registered_images_and_descriptors");

        // Verify main thread keeps stable addresses across another main-thread call.
        // Main already has state from call_main (local_init=4242, tls_a_value=4243), so do not
        // call tls_probe_initial on main again; check raw address stability via a fresh seed probe
        // on a brand-new host thread below.

        constexpr int kWorkers = 8;
        for (int round = 0; round < 4; ++round) {
            pthread_barrier_t enter_bar, verify_bar;
            pthread_barrier_init(&enter_bar, nullptr, kWorkers);
            pthread_barrier_init(&verify_bar, nullptr, kWorkers);

            std::vector<uint64_t> addrs(kWorkers * 6, 0);
            std::vector<uint64_t> vals(kWorkers * 6, 0);
            std::vector<int> rc_init(kWorkers, -999), rc_coll(kWorkers, -999);

            std::vector<std::thread> threads;
            for (int i = 0; i < kWorkers; ++i) {
                threads.emplace_back([&, i] {
                    uint64_t seed = 0x1000ULL * (round + 1) + static_cast<uint64_t>(i + 1);
                    rc_init[i] = probe_init(seed);
                    pthread_barrier_wait(&enter_bar);
                    // Two calls to collect & compare addresses on same thread.
                    rc_coll[i] = probe_collect(seed, &addrs[i * 6], &vals[i * 6]);
                    uint64_t tmp_a[6], tmp_v[6];
                    for (int iter = 0; iter < 200; ++iter) {
                        int rc2 = probe_collect(seed, tmp_a, tmp_v);
                        if (rc2 != 0 || std::memcmp(tmp_a, &addrs[i * 6], sizeof(tmp_a)) != 0) {
                            rc_coll[i] = -777;
                            break;
                        }
                    }
                    pthread_barrier_wait(&verify_bar);
                });
            }
            for (auto &t : threads)
                t.join();
            pthread_barrier_destroy(&enter_bar);
            pthread_barrier_destroy(&verify_bar);

            bool init_ok = true, coll_ok = true, ptrs_distinct = true, shared_delta_ok = true;
            for (int i = 0; i < kWorkers; ++i) {
                if (rc_init[i] != 0)
                    init_ok = false;
                if (rc_coll[i] != 0)
                    coll_ok = false;
                if (vals[i * 6 + 2] != 0) {
                    // vals[2] holds resolved address from thunk; cross-check equals out_addrs[2].
                    if (vals[i * 6 + 2] != addrs[i * 6 + 2])
                        coll_ok = false;
                }
                for (int j = i + 1; j < kWorkers; ++j) {
                    for (int k = 0; k < 6; ++k) {
                        if (addrs[i * 6 + k] == addrs[j * 6 + k])
                            ptrs_distinct = false;
                    }
                }
            }
            // Intra-image offset delta between &local_init and &local_zero must be identical across threads.
            for (int i = 1; i < kWorkers; ++i)
                if (vals[i * 6] != vals[0])
                    shared_delta_ok = false;

            if (round == 0) {
                check(init_ok, "workers_barrier_initial_values_types_and_ptr_init");
                check(coll_ok, "workers_cross_lib_rw_and_same_thread_addr_stability");
                check(ptrs_distinct, "workers_all_tls_addresses_distinct_across_threads");
                check(shared_delta_ok, "workers_intra_image_layout_delta_consistent");
            } else if (!init_ok || !coll_ok || !ptrs_distinct || !shared_delta_ok) {
                ++g_failures;
            }

            // Fresh threads created after worker wave exit must see restored initial values.
            uint64_t frees_before = guest_tls::stats().total_thread_frees;
            uint64_t fresh_seed = 0xABCD0000ULL + round;
            int fresh_ok = 0;
            {
                std::thread fresh([&] {
                    fresh_ok = (probe_init(fresh_seed) == 0) ? 1 : 0;
                });
                fresh.join();
            }
            uint64_t frees_after = guest_tls::stats().total_thread_frees;
            if (round == 0) {
                check(fresh_ok == 1, "new_thread_after_exit_sees_restored_initial_values");
                check(frees_after > frees_before &&
                          guest_tls::stats().total_thread_allocations >= guest_tls::stats().total_thread_frees,
                      "stats_frees_grow_on_thread_exit");
            }
        }

        guest_tls::reset(); // release main thread blocks before unmapping images
        final_rc = g_failures ? 1 : 0;
    }
    if (final_rc == 0)
        std::printf("HOST_DRIVER_ALL_OK\n");
    else
        std::printf("HOST_DRIVER_FAILURES=%d\n", g_failures);
    return final_rc;
}
