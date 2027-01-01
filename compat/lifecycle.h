#pragma once
// Per-process lifecycle state for guest images: __mod_term_func tables and
// __cxa_atexit / atexit / __cxa_finalize / exit / _exit coordination.
// Reference semantics: Apple dyld2 (runAllStaticTerminators registered via
// __cxa_atexit before initializers; per-image __mod_term_func in reverse slot
// order; images in reverse initialization/completion order) and FreeBSD/Darwin
// libc atexit.c (LIFO, mark-EMPTY-before-call, no lock held across callback,
// restart on recursive registration, exact dso pointer match for non-NULL
// __cxa_finalize(dso) with dso == NULL finalizing everything remaining).
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace guest_lifecycle {

enum class ExitKind { None, NormalReturn, ExplicitExit, UnderscoreExit, LoadFailure, Abnormal };

// Clear registry and per-run counters for a fresh LoadedProgram in host tests.
// Must only be called before guest code starts (never to clean up after running).
void reset();

// Map any guest address (function or data pointer) to its owning image's load
// base (dli_fbase / mach_header address). Return 0 if not in a guest image.
void set_image_base_resolver(std::function<uintptr_t(uintptr_t)> resolver);
// Return true if an address lies in a mapped executable range of a guest image.
void set_code_validator(std::function<bool(uintptr_t)> validator);

// Pre-execution snapshot (before any constructor runs), in table order.
// dso_token is the image's load base address (image->memory).
void register_terminators(const void *dso_token, std::vector<uintptr_t> term_addresses);

// Called by loader around each image's initializer sequence.
void enter_image(const void *dso);
void leave_image();
// Called immediately after an image's initializers finish (also for images with
// zero initializers that reach the initialized state).
void mark_image_initialized(const void *dso);

// Bound libSystem entry points (exact Mach-O symbols bound in bindings.cpp):
int cxa_atexit(void (*func)(void *), void *arg, void *dso);
void cxa_finalize(void *dso);
int atexit(void (*func)(void));
[[noreturn]] void guest_exit(int status);             // finalize once + fflush(NULL) + _exit(status)
[[noreturn]] void guest_underscore_exit(int status);  // immediate _exit(status), no finalizers

// Normal main() return path: runs exit callbacks once, flushes stdio, returns
// main_status unchanged. Records ExitKind::NormalReturn (or ExplicitExit if an
// exit callback already triggered exit).
int finish_normal_exit(int main_status);

// Introspection for host tests / evidence:
size_t pending_count(); // not-yet-executed __cxa_atexit / atexit callbacks (excludes internal sentinel)
ExitKind last_exit_kind();
int last_exit_status();
void enable_trace(bool enabled);
std::vector<std::string> trace_snapshot();

} // namespace guest_lifecycle
