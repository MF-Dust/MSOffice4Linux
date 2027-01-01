#pragma once
// Mach-O x86_64 cross-module C++ exception bridge.
// Converts Mach-O __TEXT,__unwind_info (Apple compact unwind) entries into
// in-memory DWARF .eh_frame CIE/FDE records and registers them with the host
// libgcc_s DWARF unwinder (__register_frame / __deregister_frame). The Itanium
// C++ ABI provider is exclusively host libstdc++.so.6 (unwinder: libgcc_s.so.1).
// No libc++abi symbols are used.
#include <cstdint>
#include <string>
#include <vector>

namespace guest_macho {
struct Image;
}

namespace guest_unwind {

// Register unwind rules for one mapped, rebound Mach-O image.
// Must be called after relocation and binding are complete and before any
// guest code in the image runs. Idempotent for an already registered Image*.
// Returns false and fills err (single-line diagnostic) without registering
// partial state when __unwind_info is malformed or uses unsupported modes.
bool register_image(guest_macho::Image *image, std::string &err);

// Batch registration hook target: registers every image in order and stops on
// first failure with a single-line diagnostic in err.
bool register_images_for_program(const std::vector<guest_macho::Image *> &images,
                                 std::string &err);

// Hook pointer storage defined in loader.cpp (default nullptr so host drivers
// that link loader.o without unwind_macho.o still link and run non-throwing
// guests unchanged). Installed automatically when unwind_macho.o is linked.
using RegisterImagesHookFn = bool (*)(const std::vector<guest_macho::Image *> &, std::string &);
using UnregisterImageHookFn = void (*)(guest_macho::Image *);
extern RegisterImagesHookFn register_images_hook;
extern UnregisterImageHookFn unregister_image_hook;

// Deregister all frame tables registered for image and free backing memory.
// Safe (no-op) if image was never registered. Must be called before image
// memory is unmapped.
void unregister_image(guest_macho::Image *image);

// Number of guest FDEs currently registered for image (0 if unregistered).
// Exposed for host-side diagnostics and tests.
uint64_t registered_fde_count(const guest_macho::Image *image);

namespace abi {
void *cxa_allocate_exception(std::size_t size);
void cxa_free_exception(void *ptr);
[[noreturn]] void cxa_throw(void *ex, void *tinfo, void (*dest)(void *));
[[noreturn]] void cxa_rethrow();
void *cxa_begin_catch(void *ex);
void cxa_end_catch();
[[noreturn]] void unwind_resume(void *ex);
int gxx_personality_v0(int version, int actions, std::uint64_t exception_class,
                       void *exception_object, void *context);
[[noreturn]] void std_terminate();
} // namespace abi

// Resolve Itanium RTTI data imports (__ZTI*, __ZTVN10__cxxabiv1* on Mach-O) from
// host libstdc++.so.6 by stripping the single Mach-O underscore prefix.
// Returns 0 when the symbol is absent so the loader reports missing_import
// instead of binding a null/invalid pointer. Memoized and thread-safe.
std::uintptr_t abi_data_address(const char *macho_symbol);

} // namespace guest_unwind
