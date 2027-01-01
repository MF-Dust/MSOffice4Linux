// Host multi-thread driver: loads a Mach-O C++ executable with LoadedProgram and
// invokes its exported C wrappers from multiple host std::threads.
// Usage: host_driver <guest-exe> <static|dtor|main>
#include "lifecycle.h"
#include "loader.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>

extern "C" char **environ;

namespace {

using WorkerFn = int (*)(int);
using IntFn = int (*)();
using StrFn = const char *(*)();

template <typename T>
T lookup_guest(guest_macho::LoadedProgram &prog, const char *name) {
    auto *img = prog.root();
    auto it = img->exports.definitions.find(name);
    if (it == img->exports.definitions.end()) {
        std::fprintf(stderr, "host-driver: missing guest export %s\n", name);
        std::abort();
    }
    return reinterpret_cast<T>(img->address_of(it->second));
}

void load_and_init(guest_macho::LoadedProgram &prog, int argc, char **argv) {
    prog.discover();
    prog.map_rebase_bind(true);
    guest_lifecycle::reset();
    prog.validate_tables_and_tls(true);
    char *apple[] = {argv[0], nullptr};
    prog.run_initializers(argc, argv, environ, apple);
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: host_driver <exe> <static|dtor>\n");
        return 2;
    }
    const std::string exe = argv[1];
    const std::string mode = argv[2];

    try {
        guest_macho::LoadedProgram prog(exe);
        load_and_init(prog, 1, argv + 1);

        if (mode == "static") {
            auto worker = lookup_guest<WorkerFn>(prog, "_cxx_guest_static_worker");
            auto expected_fn = lookup_guest<IntFn>(prog, "_cxx_guest_static_expected");
            auto init_count = lookup_guest<IntFn>(prog, "_cxx_guest_static_init_count");
            auto dtor_count = lookup_guest<IntFn>(prog, "_cxx_guest_static_dtor_count");

            const int expected = expected_fn();
            constexpr int kThreads = 8;
            std::atomic<int> ready{0};
            std::atomic<bool> go{false};
            std::atomic<int> bad{0};
            std::vector<std::thread> threads;
            for (int t = 0; t < kThreads; ++t) {
                threads.emplace_back([&, t]() {
                    ready.fetch_add(1, std::memory_order_release);
                    while (!go.load(std::memory_order_acquire))
                        ;
                    for (int it = 0; it < 200; ++it) {
                        int arg = t * 10000 + it;
                        int got = worker(arg);
                        if (got != expected + arg)
                            bad.fetch_add(1, std::memory_order_relaxed);
                    }
                });
            }
            while (ready.load(std::memory_order_acquire) < kThreads)
                ;
            go.store(true, std::memory_order_release);
            for (auto &th : threads)
                th.join();

            int inits = init_count();
            int dtors = dtor_count();
            if (bad.load() != 0 || inits != 3 || dtors != 0) {
                std::fprintf(stderr, "host-driver static FAIL bad=%d inits=%d dtors=%d expected=%d\n",
                             bad.load(), inits, dtors, expected);
                return 1;
            }
            std::printf("DRIVER_STATIC_OK inits=%d threads=%d\n", inits, kThreads);
            return 0;
        }

        if (mode == "dtor") {
            auto worker = lookup_guest<WorkerFn>(prog, "_cxx_guest_static_worker");
            auto init_count = lookup_guest<IntFn>(prog, "_cxx_guest_static_init_count");
            auto dtor_count = lookup_guest<IntFn>(prog, "_cxx_guest_static_dtor_count");
            // cxx_a_static_dtor_log lives in libCxxA; look it up in that image.
            guest_macho::Image *image_a = nullptr;
            for (auto *img : prog.graph().images) {
                if (img->install_name.find("libCxxA.dylib") != std::string::npos)
                    image_a = img;
            }
            if (!image_a) {
                std::fprintf(stderr, "host-driver: libCxxA image not found\n");
                return 1;
            }
            auto it_log = image_a->exports.definitions.find("_cxx_a_static_dtor_log");
            if (it_log == image_a->exports.definitions.end()) {
                std::fprintf(stderr, "host-driver: dtor log export missing in libCxxA\n");
                return 1;
            }
            auto log_fn = reinterpret_cast<StrFn>(image_a->address_of(it_log->second));

            int v1 = worker(0);
            int v2 = worker(0);
            if (v1 != v2 || init_count() != 3 || dtor_count() != 0) {
                std::fprintf(stderr, "host-driver dtor pre-finalize check failed\n");
                return 1;
            }
            const size_t pending_before = guest_lifecycle::pending_count();
            guest_lifecycle::finish_normal_exit(0);
            std::string first_log = log_fn();
            int after_first = dtor_count();

            // Repeat normal exit and cxa_finalize: no destructor may run twice.
            guest_lifecycle::finish_normal_exit(0);
            guest_lifecycle::cxa_finalize(nullptr);
            std::string second_log = log_fn();
            int after_repeat = dtor_count();

            // Selective DSO finalize test on a second set? Verify dso-scoped behavior via pending=0 now.
            if (pending_before != 3 || first_log != "MBA" || after_first != 3 ||
                second_log != "MBA" || after_repeat != 3 || guest_lifecycle::pending_count() != 0) {
                std::fprintf(stderr,
                             "host-driver dtor FAIL pending_before=%zu log1=%s n1=%d log2=%s n2=%d pending_end=%zu\n",
                             pending_before, first_log.c_str(), after_first, second_log.c_str(),
                             after_repeat, guest_lifecycle::pending_count());
                return 1;
            }
            std::printf("DRIVER_DTOR_OK log=%s dtors=%d once=1\n", first_log.c_str(), after_repeat);
            return 0;
        }

        std::fprintf(stderr, "host-driver: unknown mode %s\n", mode.c_str());
        return 2;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "host-driver exception: %s\n", e.what());
        return 1;
    }
}
