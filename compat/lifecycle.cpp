// Per-process guest lifecycle: __cxa_atexit / atexit / __cxa_finalize, static
// __mod_term_func tables and exit coordination.
// Semantics follow Apple dyld2 (runAllStaticTerminators registered before
// initializers; static terminators in reverse completion order and reverse slot
// order) and FreeBSD libc atexit.c (LIFO, mark-called-before-call, no lock held
// across callbacks, exact dso match for non-NULL __cxa_finalize, NULL cleans all).
#include "lifecycle.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <unistd.h>

namespace guest_lifecycle {
namespace {

enum class EntryKind { Cxa, Atexit, Sentinel };

struct Entry {
    EntryKind kind = EntryKind::Sentinel;
    void (*cxa_func)(void *) = nullptr;
    void (*std_func)(void) = nullptr;
    void *arg = nullptr;
    const void *dso = nullptr;
    size_t seq = 0;
    bool called = false;
};

struct State {
    std::mutex mu;
    bool initialized = false;

    bool trace_enabled = false;
    std::vector<std::string> trace;
    std::vector<const void *> trace_dsos; // index 0 == NULL, 1..N distinct dsos

    std::vector<std::unique_ptr<Entry>> entries; // bottom [0] is internal sentinel
    size_t next_seq = 1;

    std::function<uintptr_t(uintptr_t)> resolver;
    std::function<bool(uintptr_t)> validator;

    std::unordered_map<const void *, std::vector<uintptr_t>> term_tables;
    std::vector<const void *> init_completed; // mark_image_initialized order
    std::vector<const void *> current_images; // enter_image stack

    bool finalizing = false;
    ExitKind exit_kind = ExitKind::None;
    int exit_status = 0;
};

State &state() {
    static State s;
    return s;
}

void init_locked(State &s) {
    if (s.initialized)
        return;
    auto sentinel = std::make_unique<Entry>();
    sentinel->kind = EntryKind::Sentinel;
    sentinel->seq = 0;
    sentinel->dso = nullptr;
    s.entries.push_back(std::move(sentinel));
    s.initialized = true;
}

size_t dso_trace_id_locked(State &s, const void *dso) {
    if (!dso)
        return 0;
    for (size_t i = 1; i < s.trace_dsos.size(); ++i) {
        if (s.trace_dsos[i] == dso)
            return i;
    }
    s.trace_dsos.push_back(dso);
    return s.trace_dsos.size() - 1;
}

// Trace helpers must never let internal C++ allocation failures escape.
void trace_reg_locked(State &s, EntryKind kind, size_t seq, const void *dso) {
    if (!s.trace_enabled)
        return;
    try {
        size_t id = dso_trace_id_locked(s, dso);
        std::string line = kind == EntryKind::Cxa    ? "reg cxa seq="
                           : kind == EntryKind::Atexit ? "reg atexit seq="
                                                       : "reg sentinel seq=";
        line += std::to_string(seq) + " dso=" + std::to_string(id);
        s.trace.push_back(std::move(line));
    } catch (...) {
    }
}

void trace_call_locked(State &s, const Entry *e) {
    if (!s.trace_enabled)
        return;
    try {
        std::string line = e->kind == EntryKind::Cxa ? "call cxa seq=" : "call atexit seq=";
        line += std::to_string(e->seq);
        s.trace.push_back(std::move(line));
    } catch (...) {
    }
}

void trace_term(size_t dso_id, size_t slot_index) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    if (!s.trace_enabled)
        return;
    try {
        s.trace.push_back("call term dso=" + std::to_string(dso_id) +
                          " slot=" + std::to_string(slot_index));
    } catch (...) {
    }
}

void trace_event_locked(State &s, const char *event, int status) {
    if (!s.trace_enabled)
        return;
    try {
        s.trace.push_back(std::string(event) + " " + std::to_string(status));
    } catch (...) {
    }
}

bool check_func_locked(State &s, const void *func) {
    if (!func)
        return false;
    if (s.validator && !s.validator(reinterpret_cast<uintptr_t>(func)))
        return false;
    return true;
}

// Runs matching uncalled entries in LIFO order. For dso == NULL this also
// reaches the internal sentinel, which runs static terminators once.
// Internal C++ bookkeeping exceptions are caught before reaching any caller;
// exceptions thrown by a directly invoked host callback propagate only after
// the lock is released and after the entry is marked called (never repeated).
void run_finalize(void *dso) {
    State &s = state();
    for (;;) {
        Entry *next = nullptr;
        bool run_static = false;
        std::vector<std::pair<size_t, std::vector<uintptr_t>>> static_batch;

        try {
            std::lock_guard<std::mutex> lock(s.mu);
            init_locked(s);
            for (auto it = s.entries.rbegin(); it != s.entries.rend(); ++it) {
                Entry *e = it->get();
                if (e->called)
                    continue;
                if (dso != nullptr) {
                    if (e->kind == EntryKind::Sentinel || e->dso != dso)
                        continue;
                }
                e->called = true;
                if (e->kind == EntryKind::Sentinel) {
                    run_static = true;
                    trace_event_locked(s, "static begin", 0);
                    for (auto rit = s.init_completed.rbegin(); rit != s.init_completed.rend(); ++rit) {
                        auto tit = s.term_tables.find(*rit);
                        if (tit != s.term_tables.end() && !tit->second.empty()) {
                            size_t id = s.trace_enabled ? dso_trace_id_locked(s, *rit) : 0;
                            static_batch.emplace_back(id, tit->second);
                        }
                    }
                } else {
                    trace_call_locked(s, e);
                    next = e;
                }
                break;
            }
        } catch (...) {
            return;
        }

        if (!next && !run_static)
            return;

        if (run_static) {
            for (const auto &img : static_batch) {
                const std::vector<uintptr_t> &terms = img.second;
                for (size_t i = terms.size(); i > 0; --i) {
                    trace_term(img.first, i - 1);
                    using TermFn = void (*)();
                    TermFn fn = reinterpret_cast<TermFn>(terms[i - 1]);
                    fn();
                }
            }
            std::lock_guard<std::mutex> lock(s.mu);
            trace_event_locked(s, "static end", 0);
            continue;
        }

        if (next->kind == EntryKind::Cxa)
            next->cxa_func(next->arg);
        else
            next->std_func();
    }
}

} // namespace

void reset() {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.entries.clear();
    s.trace.clear();
    s.trace_dsos.clear();
    s.term_tables.clear();
    s.init_completed.clear();
    s.current_images.clear();
    s.next_seq = 1;
    s.finalizing = false;
    s.exit_kind = ExitKind::None;
    s.exit_status = 0;
    s.initialized = false;
    // Preserve validator, resolver and trace_enabled so callers can configure
    // them once; guest paths set validator/resolver again after reset().
    init_locked(s);
}

void set_image_base_resolver(std::function<uintptr_t(uintptr_t)> resolver) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.resolver = std::move(resolver);
}

void set_code_validator(std::function<bool(uintptr_t)> validator) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.validator = std::move(validator);
}

void register_terminators(const void *dso_token, std::vector<uintptr_t> term_addresses) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    init_locked(s);
    s.term_tables[dso_token] = std::move(term_addresses);
}

void enter_image(const void *dso) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    init_locked(s);
    s.current_images.push_back(dso);
}

void leave_image() {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    init_locked(s);
    if (!s.current_images.empty())
        s.current_images.pop_back();
}

void mark_image_initialized(const void *dso) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    init_locked(s);
    if (std::find(s.init_completed.begin(), s.init_completed.end(), dso) == s.init_completed.end())
        s.init_completed.push_back(dso);
}

int cxa_atexit(void (*func)(void *), void *arg, void *dso) {
    try {
        if (!func)
            return -1;
        State &s = state();
        std::lock_guard<std::mutex> lock(s.mu);
        init_locked(s);
        if (!check_func_locked(s, reinterpret_cast<const void *>(func)))
            return -1;
        auto entry = std::make_unique<Entry>();
        entry->kind = EntryKind::Cxa;
        entry->cxa_func = func;
        entry->arg = arg;
        entry->dso = dso;
        entry->seq = s.next_seq++;
        trace_reg_locked(s, entry->kind, entry->seq, entry->dso);
        s.entries.push_back(std::move(entry));
        return 0;
    } catch (...) {
        return -1;
    }
}

int atexit(void (*func)(void)) {
    try {
        if (!func)
            return -1;
        State &s = state();
        std::lock_guard<std::mutex> lock(s.mu);
        init_locked(s);
        if (!check_func_locked(s, reinterpret_cast<const void *>(func)))
            return -1;
        const void *owner = nullptr;
        if (s.resolver) {
            uintptr_t base = s.resolver(reinterpret_cast<uintptr_t>(func));
            if (base)
                owner = reinterpret_cast<void *>(base);
        }
        if (!owner && !s.current_images.empty())
            owner = s.current_images.back();

        auto entry = std::make_unique<Entry>();
        entry->kind = EntryKind::Atexit;
        entry->std_func = func;
        entry->dso = owner;
        entry->seq = s.next_seq++;
        trace_reg_locked(s, entry->kind, entry->seq, entry->dso);
        s.entries.push_back(std::move(entry));
        return 0;
    } catch (...) {
        return -1;
    }
}

void cxa_finalize(void *dso) {
    run_finalize(dso);
}

[[noreturn]] void guest_exit(int status) {
    bool do_finalize = false;
    State &s = state();
    {
        std::lock_guard<std::mutex> lock(s.mu);
        init_locked(s);
        if (!s.finalizing) {
            s.finalizing = true;
            s.exit_kind = ExitKind::ExplicitExit;
            s.exit_status = status;
            do_finalize = true;
            trace_event_locked(s, "exit explicit", status);
        } else {
            trace_event_locked(s, "exit recursive", status);
        }
    }
    if (do_finalize) {
        try {
            run_finalize(nullptr);
        } catch (...) {
        }
    }
    std::fflush(nullptr);
    ::_exit(status);
}

[[noreturn]] void guest_underscore_exit(int status) {
    {
        State &s = state();
        std::lock_guard<std::mutex> lock(s.mu);
        init_locked(s);
        s.exit_kind = ExitKind::UnderscoreExit;
        s.exit_status = status;
        trace_event_locked(s, "exit underscore", status);
    }
    ::_exit(status);
}

int finish_normal_exit(int main_status) {
    bool do_finalize = false;
    State &s = state();
    {
        std::lock_guard<std::mutex> lock(s.mu);
        init_locked(s);
        if (!s.finalizing) {
            s.finalizing = true;
            do_finalize = true;
        }
        if (s.exit_kind != ExitKind::ExplicitExit)
            s.exit_kind = ExitKind::NormalReturn;
        s.exit_status = main_status;
        trace_event_locked(s, "exit normal", main_status);
    }
    if (do_finalize) {
        try {
            run_finalize(nullptr);
        } catch (...) {
        }
    }
    std::fflush(nullptr);
    return main_status;
}

size_t pending_count() {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    size_t n = 0;
    for (const auto &e : s.entries)
        if (!e->called && e->kind != EntryKind::Sentinel)
            ++n;
    return n;
}

ExitKind last_exit_kind() {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.exit_kind;
}

int last_exit_status() {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.exit_status;
}

void enable_trace(bool enabled) {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.trace_enabled = enabled;
}

std::vector<std::string> trace_snapshot() {
    State &s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.trace;
}

} // namespace guest_lifecycle
