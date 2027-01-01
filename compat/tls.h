#pragma once
// Darwin x86_64 thread-local variables (TLV descriptors + template layout).
// Reference: dyld threadLocalVariables.c / threadLocalHelpers.S.
// Guest code computes address as: desc = <symbol address>; call *(desc)
// with %rdi = desc. Therefore the thunk in desc->thunk must return the
// variable's address in %rax and preserve ALL other registers (including rdi,
// rsi, rdx, rcx, r8-r11, and xmm0-xmm7 used by callers).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace guest_tls {

struct SectionRange {
    uint64_t addr = 0;        // preferred vmaddr (unslid)
    uint64_t size = 0;        // bytes
    uint64_t offset = 0;      // file offset of section (0 for zerofill)
    uint64_t seg_vmaddr = 0;  // owning segment preferred vmaddr
    uint64_t seg_vmsize = 0;
    uint64_t seg_filesize = 0;
    uint32_t type = 0;        // section flags & SECTION_TYPE
    uint32_t align = 0;       // alignment exponent (2^align bytes)
    int initprot = 0;         // segment initial protection bits
};

struct ImageTlsSpec {
    uint8_t *image_base_mem = nullptr; // mapped base address (preferred base vmaddr 0 offset 0 maps here)
    uint64_t preferred_base = 0;       // Image::base (subtract to get offset into mapped memory)
    std::vector<SectionRange> sections; // all S_THREAD_LOCAL_* sections of this image
};

// Validate TLS sections/descriptors and install guest_tlv_thunk + per-image key
// into every descriptor. Must be called BEFORE seal() (while pages are
// writable) and before any guest code runs. On failure returns false and sets
// error_message (never partially leaves unusable descriptors on failure).
// Explicitly rejects S_THREAD_LOCAL_INIT_FUNCTION_POINTERS (0x15).
bool prepare_images(const std::vector<ImageTlsSpec> &images, std::string &error_message);

// Reset registry and current thread state (host tests / new LoadedProgram before run).
void reset();

// Entry installed in descriptors and bound to libSystem "__tlv_bootstrap".
// Preserves all registers except %rax.
extern "C" void *guest_tlv_thunk(void *descriptor);

// C resolver used by guest_tlv_thunk and host unit tests (descriptor pointer).
void *resolve_address(void *descriptor);

struct Stats {
    uint64_t total_thread_allocations = 0; // cumulative per-image blocks allocated across all threads
    uint64_t total_thread_frees = 0;       // cumulative per-image blocks freed on thread exit
    uint64_t live_blocks_current_thread = 0;
    size_t image_count = 0;                // images with TLS registered (or all specs)
    uint64_t descriptor_count = 0;
};
Stats stats();

} // namespace guest_tls
