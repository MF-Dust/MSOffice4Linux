// Host-driver support bindings and minimal lifecycle/TLS glue for loading our
// own synthetic Mach-O C++ images with LoadedProgram in host_driver / run.sh.
// Not part of compat/ production bindings: links without CF/CoreGraphics objects.
// By default links production compat/lifecycle.cpp (DRIVER_USE_PROD_LIFECYCLE);
// if Agent A's lifecycle is still scaffold, build without that macro to use the
// small test-only lifecycle below.
#include "bindings.h"
#include "lifecycle.h"
#include "tls.h"
#include "cxx_abi.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <unistd.h>

namespace {

[[noreturn]] void unexpected_binder() {
    std::fputs("host-driver: reached unresolved dyld_stub_binder\n", stderr);
    std::abort();
}

void *guest_bzero(void *out, size_t count) {
    if (count)
        std::memset(out, 0, count);
    return nullptr;
}

void *checked_memcpy(void *out, const void *in, size_t count, size_t cap) {
    if (count > cap)
        std::abort();
    return std::memcpy(out, in, count);
}

void *checked_memset(void *out, int value, size_t count, size_t cap) {
    if (count > cap)
        std::abort();
    return std::memset(out, value, count);
}

uintptr_t stack_guard_address() {
    static uintptr_t guard = 0x6a09e667f3bcc909ULL;
    return reinterpret_cast<uintptr_t>(&guard);
}

struct GeneratedBind {
    const char *library;
    const char *symbol;
    uintptr_t address;
};

const GeneratedBind kGeneratedBinds[] = {
#include "driver_bindings_generated.h"
};

uintptr_t resolve_system_symbol(const std::string &sym) {
    if (sym == "dyld_stub_binder") return reinterpret_cast<uintptr_t>(&unexpected_binder);
    if (sym == "___stack_chk_guard") return stack_guard_address();
    if (sym == "___stack_chk_fail") return reinterpret_cast<uintptr_t>(&std::abort);
    if (sym == "___cxa_atexit") return reinterpret_cast<uintptr_t>(&guest_lifecycle::cxa_atexit);
    if (sym == "___cxa_finalize") return reinterpret_cast<uintptr_t>(&guest_lifecycle::cxa_finalize);
    if (sym == "_exit" || sym == "__exit") return reinterpret_cast<uintptr_t>(&guest_lifecycle::guest_underscore_exit);
    if (sym == "___stdoutp") return reinterpret_cast<uintptr_t>(&stdout);
    if (sym == "___stderrp") return reinterpret_cast<uintptr_t>(&stderr);
    if (sym == "_malloc") return reinterpret_cast<uintptr_t>(&std::malloc);
    if (sym == "_calloc") return reinterpret_cast<uintptr_t>(&std::calloc);
    if (sym == "_free") return reinterpret_cast<uintptr_t>(&std::free);
    if (sym == "_memcpy") return reinterpret_cast<uintptr_t>(&std::memcpy);
    if (sym == "_memset") return reinterpret_cast<uintptr_t>(&std::memset);
    if (sym == "_memcmp") return reinterpret_cast<uintptr_t>(&std::memcmp);
    if (sym == "_bzero" || sym == "___bzero") return reinterpret_cast<uintptr_t>(&guest_bzero);
    if (sym == "___memcpy_chk") return reinterpret_cast<uintptr_t>(&checked_memcpy);
    if (sym == "___memset_chk") return reinterpret_cast<uintptr_t>(&checked_memset);
    if (sym == "_strlen") return reinterpret_cast<uintptr_t>(&std::strlen);
    if (sym == "_strcmp") return reinterpret_cast<uintptr_t>(&std::strcmp);
    if (sym == "_printf") return reinterpret_cast<uintptr_t>(&std::printf);
    if (sym == "_puts") return reinterpret_cast<uintptr_t>(&std::puts);
    if (sym == "_fflush") return reinterpret_cast<uintptr_t>(&std::fflush);
    if (sym == "_abort") return reinterpret_cast<uintptr_t>(&std::abort);
    return 0;
}

#ifndef DRIVER_USE_PROD_LIFECYCLE
// Test-only fallback lifecycle used only when compat/lifecycle.cpp is scaffold.
std::mutex lifecycle_mu;
struct AtexitEntry {
    uint64_t seq;
    void (*func)(void *);
    void *arg;
    void *dso;
    bool done;
};
std::vector<AtexitEntry> atexit_entries;
uint64_t next_atexit_seq = 1;
guest_lifecycle::ExitKind last_kind = guest_lifecycle::ExitKind::None;
int last_status = 0;

void run_matching_callbacks(void *dso, bool match_all_dsos) {
    for (;;) {
        void (*fn)(void *) = nullptr;
        void *arg = nullptr;
        {
            std::lock_guard<std::mutex> lock(lifecycle_mu);
            AtexitEntry *chosen = nullptr;
            for (auto &e : atexit_entries) {
                if (e.done || (!match_all_dsos && e.dso != dso))
                    continue;
                if (!chosen || e.seq > chosen->seq)
                    chosen = &e;
            }
            if (!chosen)
                return;
            chosen->done = true; // mark before call, never hold lock across callback
            fn = chosen->func;
            arg = chosen->arg;
        }
        fn(arg);
    }
}
#endif // !DRIVER_USE_PROD_LIFECYCLE

} // namespace

bool provides_library(std::string_view library) {
    return library == "/usr/lib/libSystem.B.dylib";
}

uintptr_t resolve(std::string_view library, std::string_view symbol) {
    for (const auto &b : kGeneratedBinds) {
        if (library == b.library && symbol == b.symbol)
            return b.address;
    }
    if (library == "/usr/lib/libSystem.B.dylib")
        return resolve_system_symbol(std::string(symbol));
    return 0;
}

void list_exports() {}

#ifndef DRIVER_USE_PROD_LIFECYCLE
namespace guest_lifecycle {

void reset() {
    std::lock_guard<std::mutex> lock(lifecycle_mu);
    atexit_entries.clear();
    next_atexit_seq = 1;
    last_kind = ExitKind::None;
    last_status = 0;
}

void set_image_base_resolver(std::function<uintptr_t(uintptr_t)>) {}
void set_code_validator(std::function<bool(uintptr_t)>) {}
void register_terminators(const void *, std::vector<uintptr_t>) {}
void enter_image(const void *) {}
void leave_image() {}
void mark_image_initialized(const void *) {}

int cxa_atexit(void (*func)(void *), void *arg, void *dso) {
    if (!func)
        return -1;
    std::lock_guard<std::mutex> lock(lifecycle_mu);
    atexit_entries.push_back({next_atexit_seq++, func, arg, dso, false});
    return 0;
}

void cxa_finalize(void *dso) {
    run_matching_callbacks(dso, dso == nullptr);
}

struct PlainAtexitHolder {
    void (*fn)(void);
};

int atexit(void (*func)(void)) {
    if (!func)
        return -1;
    auto *holder = new PlainAtexitHolder{func};
    auto thunk = [](void *p) {
        auto *h = static_cast<PlainAtexitHolder *>(p);
        h->fn();
        delete h;
    };
    std::lock_guard<std::mutex> lock(lifecycle_mu);
    atexit_entries.push_back({next_atexit_seq++, thunk, holder, nullptr, false});
    return 0;
}

[[noreturn]] void guest_exit(int status) {
    finish_normal_exit(status);
    std::_Exit(status);
}

[[noreturn]] void guest_underscore_exit(int status) {
    _exit(status);
}

int finish_normal_exit(int main_status) {
    run_matching_callbacks(nullptr, true);
    std::fflush(nullptr);
    last_kind = ExitKind::NormalReturn;
    last_status = main_status;
    return main_status;
}

size_t pending_count() {
    std::lock_guard<std::mutex> lock(lifecycle_mu);
    size_t n = 0;
    for (const auto &e : atexit_entries)
        if (!e.done)
            ++n;
    return n;
}

ExitKind last_exit_kind() { return last_kind; }
int last_exit_status() { return last_status; }
void enable_trace(bool) {}
std::vector<std::string> trace_snapshot() { return {}; }

} // namespace guest_lifecycle
#endif // !DRIVER_USE_PROD_LIFECYCLE

namespace guest_tls {

bool prepare_images(const std::vector<ImageTlsSpec> &, std::string &err) {
    err = "host-driver test does not support guest TLV images";
    return false;
}
void reset() {}
extern "C" void *guest_tlv_thunk(void *) { return nullptr; }
void *resolve_address(void *) { return nullptr; }
Stats stats() { return {}; }

} // namespace guest_tls
