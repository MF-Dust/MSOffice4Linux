#pragma once
// Guest C++ ABI subset for D12: Itanium function-local static guards,
// operator new/delete backed by the host C heap, and pure/deleted virtual traps.
// Cross-boundary exception throwing/unwinding is intentionally NOT provided.
#include <cstddef>
#include <cstdint>

namespace guest_cxx {

// Itanium __cxa_guard_* (Mach-O ___cxa_guard_*). Returns 1 to the single thread
// responsible for initializing, 0 once initialization has completed.
int wrap_cxa_guard_acquire(uint64_t *guard);
void wrap_cxa_guard_release(uint64_t *guard);
void wrap_cxa_guard_abort(uint64_t *guard);

// operator new (Mach-O __Znwm, __Znam and aligned/nothrow variants).
void *wrap_operator_new(std::size_t size);
void *wrap_operator_new_nothrow(std::size_t size, void *tag);
void *wrap_operator_new_aligned(std::size_t size, std::size_t alignment);
void *wrap_operator_new_aligned_nothrow(std::size_t size, std::size_t alignment, void *tag);

// operator delete (Mach-O __ZdlPv, __ZdaPv and sized/aligned/nothrow variants).
void wrap_operator_delete(void *ptr);
void wrap_operator_delete_sized(void *ptr, std::size_t size);
void wrap_operator_delete_nothrow(void *ptr, void *tag);
void wrap_operator_delete_aligned(void *ptr, std::size_t alignment);
void wrap_operator_delete_aligned_sized(void *ptr, std::size_t size, std::size_t alignment);
void wrap_operator_delete_aligned_nothrow(void *ptr, std::size_t alignment, void *tag);

[[noreturn]] void wrap_cxa_pure_virtual();
[[noreturn]] void wrap_cxa_deleted_virtual();

} // namespace guest_cxx
