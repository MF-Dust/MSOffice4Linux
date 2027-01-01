#include "bindings.h"
#include "lifecycle.h"
#include "loader.h"
#include "libsystem_extra.h"
#include "unwind_macho.h"
#include "threading.h"
#include "blocks_runtime/Block.h"
#include "blocks_runtime/Block_private.h"
#include "tls.h"
#include "include/Accelerate/Accelerate.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace {
// Darwin x86_64 and Linux x86_64 use the same protection bits but different
// anonymous mapping flags. Only accept private anonymous mappings for now.
void *guest_mmap(void *addr, size_t len, int prot, int flags, int fd, int64_t offset) {
    constexpr int darwin_private_anon = 0x0002 | 0x1000;
    if (flags != darwin_private_anon || fd != -1 || offset != 0 ||
        (prot & ~(PROT_READ | PROT_WRITE))) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    return mmap(addr, len, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

int guest_madvise(void *addr, size_t len, int advice) {
    // Darwin's DONTNEED is a hint. Linux MADV_DONTNEED discards page contents.
    constexpr int darwin_dontneed = 4;
    auto page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
    auto start = reinterpret_cast<uintptr_t>(addr);
    if (advice != darwin_dontneed || len > UINTPTR_MAX - start) {
        errno = EINVAL;
        return -1;
    }
    if (!len)
        return 0;
    auto offset = start % page;
    return madvise(reinterpret_cast<void *>(start - offset), len + offset, MADV_COLD);
}

void *checked_copy(void *out, const void *in, size_t count, size_t capacity) {
    if (count > capacity)
        std::abort();
    return std::memcpy(out, in, count);
}

void *checked_fill(void *out, int value, size_t count, size_t capacity) {
    if (count > capacity)
        std::abort();
    return std::memset(out, value, count);
}

// Darwin Clang lowers large zero initializers to __bzero at -O2.
void guest_bzero(void *out, size_t count) {
    if (count)
        std::memset(out, 0, count);
}

[[noreturn]] void unexpected_lazy_bind() {
    std::fputs("macho-run: reached an unresolved lazy stub\n", stderr);
    std::abort();
}

uintptr_t guest_stack_guard() {
    static uintptr_t guard;
    if (getentropy(&guard, sizeof(guard)) != 0) {
        std::perror("macho-run: initializing stack guard");
        std::exit(126);
    }
    return reinterpret_cast<uintptr_t>(&guard);
}

// Resolve by install name AND exact Mach-O symbol. Never forward an arbitrary
// guest name to the host dynamic linker.
constexpr auto system_lib = "/usr/lib/libSystem.B.dylib";
constexpr auto accelerate = "/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate";
constexpr auto core_foundation = "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation";
constexpr auto graphics = "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics";
struct Binding {
    const char *library;
    const char *symbol;
    uintptr_t address;
};

#define BIND(lib, name, addr) {lib, name, reinterpret_cast<uintptr_t>(addr)}
#define SYSTEM(fn) BIND(system_lib, "_" #fn, &fn)
#define VIMAGE(fn) BIND(accelerate, "_" #fn, &fn)
#define CORE_FOUNDATION(fn) BIND(core_foundation, "_" #fn, &fn)
#define GRAPHICS(fn) BIND(graphics, "_" #fn, &fn)
const Binding bindings[] = {
BIND("/usr/lib/libc++.1.dylib", "___cxa_allocate_exception", &guest_unwind::abi::cxa_allocate_exception),
BIND("/usr/lib/libc++.1.dylib", "___cxa_free_exception", &guest_unwind::abi::cxa_free_exception),
BIND("/usr/lib/libc++.1.dylib", "___cxa_throw", &guest_unwind::abi::cxa_throw),
BIND("/usr/lib/libc++.1.dylib", "___cxa_rethrow", &guest_unwind::abi::cxa_rethrow),
BIND("/usr/lib/libc++.1.dylib", "___cxa_begin_catch", &guest_unwind::abi::cxa_begin_catch),
BIND("/usr/lib/libc++.1.dylib", "___cxa_end_catch", &guest_unwind::abi::cxa_end_catch),
BIND("/usr/lib/libc++.1.dylib", "___gxx_personality_v0", &guest_unwind::abi::gxx_personality_v0),
BIND("/usr/lib/libc++.1.dylib", "__ZSt9terminatev", &guest_unwind::abi::std_terminate),
BIND(system_lib, "__Unwind_Resume", &guest_unwind::abi::unwind_resume),
BIND("/usr/lib/libc++.1.dylib", "__ZTIi", guest_unwind::abi_data_address("__ZTIi")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIj", guest_unwind::abi_data_address("__ZTIj")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIs", guest_unwind::abi_data_address("__ZTIs")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIt", guest_unwind::abi_data_address("__ZTIt")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIl", guest_unwind::abi_data_address("__ZTIl")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIm", guest_unwind::abi_data_address("__ZTIm")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIx", guest_unwind::abi_data_address("__ZTIx")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIy", guest_unwind::abi_data_address("__ZTIy")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIc", guest_unwind::abi_data_address("__ZTIc")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIa", guest_unwind::abi_data_address("__ZTIa")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIh", guest_unwind::abi_data_address("__ZTIh")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIb", guest_unwind::abi_data_address("__ZTIb")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIw", guest_unwind::abi_data_address("__ZTIw")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIf", guest_unwind::abi_data_address("__ZTIf")),
BIND("/usr/lib/libc++.1.dylib", "__ZTId", guest_unwind::abi_data_address("__ZTId")),
BIND("/usr/lib/libc++.1.dylib", "__ZTIe", guest_unwind::abi_data_address("__ZTIe")),
BIND("/usr/lib/libc++.1.dylib", "__ZTVN10__cxxabiv117__class_type_infoE", guest_unwind::abi_data_address("__ZTVN10__cxxabiv117__class_type_infoE")),
BIND("/usr/lib/libc++.1.dylib", "__ZTVN10__cxxabiv120__si_class_type_infoE", guest_unwind::abi_data_address("__ZTVN10__cxxabiv120__si_class_type_infoE")),
BIND("/usr/lib/libc++.1.dylib", "__ZTVN10__cxxabiv121__vmi_class_type_infoE", guest_unwind::abi_data_address("__ZTVN10__cxxabiv121__vmi_class_type_infoE")),
    BIND(system_lib, "dyld_stub_binder", &unexpected_lazy_bind),
    {system_lib, "___stack_chk_guard", guest_stack_guard()},
    BIND(system_lib, "___stack_chk_fail", &std::abort),
    BIND(system_lib, "___memcpy_chk", &checked_copy),
    BIND(system_lib, "___memset_chk", &checked_fill),
    BIND(system_lib, "___bzero", &guest_bzero),
    BIND(system_lib, "_bzero", &guest_bzero),
    // Guest code must treat FILE as opaque and use the bound stdio calls.
    BIND(system_lib, "___stdoutp", &stdout),
    BIND(system_lib, "___stderrp", &stderr),
    BIND(system_lib, "_mmap", &guest_mmap),
    BIND(system_lib, "_madvise", &guest_madvise),
    BIND(system_lib, "__tlv_bootstrap", &guest_tls::guest_tlv_thunk),
    BIND(system_lib, "___cxa_atexit", &guest_lifecycle::cxa_atexit),
    BIND(system_lib, "___cxa_finalize", &guest_lifecycle::cxa_finalize),
    BIND(system_lib, "_atexit", &guest_lifecycle::atexit),
    BIND(system_lib, "_exit", &guest_lifecycle::guest_exit),
    BIND(system_lib, "__exit", &guest_lifecycle::guest_underscore_exit),
    SYSTEM(abort),
    SYSTEM(munmap), SYSTEM(malloc), SYSTEM(calloc), SYSTEM(free),
    SYSTEM(memcmp), SYSTEM(memcpy), SYSTEM(memset), SYSTEM(strcmp),
    SYSTEM(printf), SYSTEM(fprintf), SYSTEM(puts), SYSTEM(setvbuf),
    // libsystem_extra: OSAtomic/OSSpinLock, sincos_stret, crt_externs, _dyld_*
    BIND(system_lib, "_OSAtomicAdd32", &guest_libextra::atomic_add32),
    BIND(system_lib, "_OSAtomicAdd32Barrier", &guest_libextra::atomic_add32_barrier),
    BIND(system_lib, "_OSAtomicIncrement32", &guest_libextra::atomic_inc32),
    BIND(system_lib, "_OSAtomicIncrement32Barrier", &guest_libextra::atomic_inc32b),
    BIND(system_lib, "_OSAtomicDecrement32", &guest_libextra::atomic_dec32),
    BIND(system_lib, "_OSAtomicDecrement32Barrier", &guest_libextra::atomic_dec32b),
    BIND(system_lib, "_OSAtomicAdd64", &guest_libextra::atomic_add64),
    BIND(system_lib, "_OSAtomicAdd64Barrier", &guest_libextra::atomic_add64b),
    BIND(system_lib, "_OSAtomicIncrement64", &guest_libextra::atomic_inc64),
    BIND(system_lib, "_OSAtomicIncrement64Barrier", &guest_libextra::atomic_inc64b),
    BIND(system_lib, "_OSAtomicDecrement64", &guest_libextra::atomic_dec64),
    BIND(system_lib, "_OSAtomicDecrement64Barrier", &guest_libextra::atomic_dec64b),
    BIND(system_lib, "_OSAtomicCompareAndSwap32", &guest_libextra::cas32),
    BIND(system_lib, "_OSAtomicCompareAndSwap32Barrier", &guest_libextra::cas32b),
    BIND(system_lib, "_OSAtomicCompareAndSwap64", &guest_libextra::cas64),
    BIND(system_lib, "_OSAtomicCompareAndSwap64Barrier", &guest_libextra::cas64b),
    BIND(system_lib, "_OSAtomicCompareAndSwapPtr", &guest_libextra::casptr),
    BIND(system_lib, "_OSAtomicCompareAndSwapPtrBarrier", &guest_libextra::casptrb),
    BIND(system_lib, "_OSMemoryBarrier", &guest_libextra::memory_barrier),
    BIND(system_lib, "_OSSpinLockLock", &guest_libextra::spin_lock),
    BIND(system_lib, "_OSSpinLockTry", &guest_libextra::spin_try),
    BIND(system_lib, "_OSSpinLockUnlock", &guest_libextra::spin_unlock),
    BIND(system_lib, "_OSAtomicEnqueue", &guest_libextra::atomic_enqueue),
    BIND(system_lib, "_OSAtomicDequeue", &guest_libextra::atomic_dequeue),
    BIND(system_lib, "___sincos_stret", &guest_libextra::sincos_ret),
    BIND(system_lib, "___sincosf_stret", &guest_libextra::sincosf_ret),
    BIND(system_lib, "__NSGetEnviron", &guest_libextra::ns_get_environ),
    BIND(system_lib, "__NSGetArgc", &guest_libextra::ns_get_argc),
    BIND(system_lib, "__NSGetArgv", &guest_libextra::ns_get_argv),
    BIND(system_lib, "__NSGetProgname", &guest_libextra::ns_get_progname),
    BIND(system_lib, "__NSGetMachExecuteHeader", &guest_libextra::ns_mach_header),
    BIND(system_lib, "_NXArgc", guest_libextra::nx_argc_symbol_address()),
    BIND(system_lib, "_NXArgv", guest_libextra::nx_argv_symbol_address()),
    BIND(system_lib, "__Exit", &guest_lifecycle::guest_underscore_exit),
    BIND(system_lib, "__dyld_image_count", &guest_macho::loaded_dyld_image_count),
    BIND(system_lib, "__dyld_get_image_header", &guest_macho::loaded_dyld_image_header),
    BIND(system_lib, "__dyld_get_image_vmaddr_slide", &guest_macho::loaded_dyld_image_slide),
    BIND(system_lib, "__dyld_get_image_name", &guest_macho::loaded_dyld_image_name),
    BIND(system_lib, "__dyld_register_func_for_add_image", &guest_macho::register_dyld_add_callback),
    BIND(system_lib, "__dyld_register_func_for_remove_image", &guest_macho::register_dyld_remove_callback),
    BIND(system_lib, "__dyld_get_image_header_containing_address", &guest_macho::loaded_dyld_header_containing),
    // D10 posix_abi bindings (Agent F)
    // D13 common_libs bindings (Agent G)
    // D12 cxx_abi subset bindings (Agent I)
    // D11 threading / Blocks / minimal dispatch queues (Agent H)
    BIND(system_lib, "_pthread_create", &guest_threading::wrap_pthread_create),
    BIND(system_lib, "_pthread_join", &guest_threading::wrap_pthread_join),
    BIND(system_lib, "_pthread_detach", &guest_threading::wrap_pthread_detach),
    BIND(system_lib, "_pthread_exit", &guest_threading::wrap_pthread_exit),
    BIND(system_lib, "_pthread_self", &guest_threading::wrap_pthread_self),
    BIND(system_lib, "_pthread_equal", &guest_threading::wrap_pthread_equal),
    BIND(system_lib, "_pthread_main_np", &guest_threading::wrap_pthread_main_np),
    BIND(system_lib, "_pthread_is_threaded_np", &guest_threading::wrap_pthread_is_threaded_np),
    BIND(system_lib, "_pthread_attr_init", &guest_threading::wrap_pthread_attr_init),
    BIND(system_lib, "_pthread_attr_destroy", &guest_threading::wrap_pthread_attr_destroy),
    BIND(system_lib, "_pthread_attr_setdetachstate", &guest_threading::wrap_pthread_attr_setdetachstate),
    BIND(system_lib, "_pthread_attr_getdetachstate", &guest_threading::wrap_pthread_attr_getdetachstate),
    BIND(system_lib, "_pthread_attr_setstacksize", &guest_threading::wrap_pthread_attr_setstacksize),
    BIND(system_lib, "_pthread_attr_getstacksize", &guest_threading::wrap_pthread_attr_getstacksize),
    BIND(system_lib, "_pthread_mutexattr_init", &guest_threading::wrap_pthread_mutexattr_init),
    BIND(system_lib, "_pthread_mutexattr_destroy", &guest_threading::wrap_pthread_mutexattr_destroy),
    BIND(system_lib, "_pthread_mutexattr_settype", &guest_threading::wrap_pthread_mutexattr_settype),
    BIND(system_lib, "_pthread_mutexattr_gettype", &guest_threading::wrap_pthread_mutexattr_gettype),
    BIND(system_lib, "_pthread_condattr_init", &guest_threading::wrap_pthread_condattr_init),
    BIND(system_lib, "_pthread_condattr_destroy", &guest_threading::wrap_pthread_condattr_destroy),
    BIND(system_lib, "_pthread_condattr_setclock", &guest_threading::wrap_pthread_condattr_setclock),
    BIND(system_lib, "_pthread_condattr_getclock", &guest_threading::wrap_pthread_condattr_getclock),
    BIND(system_lib, "_pthread_mutex_init", &guest_threading::wrap_pthread_mutex_init),
    BIND(system_lib, "_pthread_mutex_destroy", &guest_threading::wrap_pthread_mutex_destroy),
    BIND(system_lib, "_pthread_mutex_lock", &guest_threading::wrap_pthread_mutex_lock),
    BIND(system_lib, "_pthread_mutex_trylock", &guest_threading::wrap_pthread_mutex_trylock),
    BIND(system_lib, "_pthread_mutex_unlock", &guest_threading::wrap_pthread_mutex_unlock),
    BIND(system_lib, "_pthread_cond_init", &guest_threading::wrap_pthread_cond_init),
    BIND(system_lib, "_pthread_cond_destroy", &guest_threading::wrap_pthread_cond_destroy),
    BIND(system_lib, "_pthread_cond_wait", &guest_threading::wrap_pthread_cond_wait),
    BIND(system_lib, "_pthread_cond_timedwait", &guest_threading::wrap_pthread_cond_timedwait),
    BIND(system_lib, "_pthread_cond_signal", &guest_threading::wrap_pthread_cond_signal),
    BIND(system_lib, "_pthread_cond_broadcast", &guest_threading::wrap_pthread_cond_broadcast),
    BIND(system_lib, "_pthread_once", &guest_threading::wrap_pthread_once),
    BIND(system_lib, "_pthread_rwlock_init", &guest_threading::wrap_pthread_rwlock_init),
    BIND(system_lib, "_pthread_rwlock_destroy", &guest_threading::wrap_pthread_rwlock_destroy),
    BIND(system_lib, "_pthread_rwlock_rdlock", &guest_threading::wrap_pthread_rwlock_rdlock),
    BIND(system_lib, "_pthread_rwlock_wrlock", &guest_threading::wrap_pthread_rwlock_wrlock),
    BIND(system_lib, "_pthread_rwlock_tryrdlock", &guest_threading::wrap_pthread_rwlock_tryrdlock),
    BIND(system_lib, "_pthread_rwlock_trywrlock", &guest_threading::wrap_pthread_rwlock_trywrlock),
    BIND(system_lib, "_pthread_rwlock_unlock", &guest_threading::wrap_pthread_rwlock_unlock),
    BIND(system_lib, "_pthread_key_create", &guest_threading::wrap_pthread_key_create),
    BIND(system_lib, "_pthread_key_delete", &guest_threading::wrap_pthread_key_delete),
    BIND(system_lib, "_pthread_getspecific", &guest_threading::wrap_pthread_getspecific),
    BIND(system_lib, "_pthread_setspecific", &guest_threading::wrap_pthread_setspecific),
    BIND(system_lib, "___cxa_thread_atexit", &guest_threading::wrap_cxa_thread_atexit),
    BIND(system_lib, "__tlv_atexit", &guest_threading::wrap_tlv_atexit),
    BIND(system_lib, "__NSConcreteStackBlock", _NSConcreteStackBlock),
    BIND(system_lib, "__NSConcreteGlobalBlock", _NSConcreteGlobalBlock),
    BIND(system_lib, "__NSConcreteMallocBlock", _NSConcreteMallocBlock),
    BIND(system_lib, "__Block_copy", &_Block_copy),
    BIND(system_lib, "__Block_release", &_Block_release),
    BIND(system_lib, "__Block_object_assign", &_Block_object_assign),
    BIND(system_lib, "__Block_object_dispose", &_Block_object_dispose),
    BIND(system_lib, "_dispatch_queue_create", &guest_threading::wrap_dispatch_queue_create),
    BIND(system_lib, "_dispatch_get_global_queue", &guest_threading::wrap_dispatch_get_global_queue),
    BIND(system_lib, "_dispatch_get_main_queue", &guest_threading::wrap_dispatch_get_main_queue),
    BIND(system_lib, "_dispatch_async", &guest_threading::wrap_dispatch_async),
    BIND(system_lib, "_dispatch_sync", &guest_threading::wrap_dispatch_sync),
    BIND(system_lib, "_dispatch_async_f", &guest_threading::wrap_dispatch_async_f),
    BIND(system_lib, "_dispatch_sync_f", &guest_threading::wrap_dispatch_sync_f),
    BIND(system_lib, "_dispatch_suspend", &guest_threading::wrap_dispatch_suspend),
    BIND(system_lib, "_dispatch_resume", &guest_threading::wrap_dispatch_resume),
    BIND(system_lib, "_dispatch_retain", &guest_threading::wrap_dispatch_retain),
    BIND(system_lib, "_dispatch_release", &guest_threading::wrap_dispatch_release),
    BIND(system_lib, "_dispatch_main", &guest_threading::wrap_dispatch_main),
    BIND(system_lib, "_dispatch_semaphore_create", &guest_threading::wrap_dispatch_semaphore_create),
    BIND(system_lib, "_dispatch_semaphore_wait", &guest_threading::wrap_dispatch_semaphore_wait),
    BIND(system_lib, "_dispatch_semaphore_signal", &guest_threading::wrap_dispatch_semaphore_signal),
    BIND(system_lib, "_dispatch_semaphore_release", &guest_threading::wrap_dispatch_semaphore_release),
    // D19 cg_extra bindings (Agent K)
    // D14 objc_rt prototype bindings (Agent J)
    // D20 coretext_min prototype bindings (Agent L)
    // CF extras (Q) and CFRunLoop/notification center (R)
    // Foundation minimal bridge (Agent N)
    // NSObject class object has a single shared identity across libobjc and Foundation ordinals
    // CommonCrypto / libresolv offline adapters (Agent O)
    // RFC 1319 self-contained MD2 (not provided by OpenSSL 4)
    CORE_FOUNDATION(CFRetain), CORE_FOUNDATION(CFRelease),
    CORE_FOUNDATION(CFGetRetainCount), CORE_FOUNDATION(CFGetTypeID),
    CORE_FOUNDATION(CFEqual), CORE_FOUNDATION(CFCopyDescription),
    CORE_FOUNDATION(kCFBooleanTrue), CORE_FOUNDATION(kCFBooleanFalse),
    CORE_FOUNDATION(CFBooleanGetTypeID), CORE_FOUNDATION(CFBooleanGetValue),
    CORE_FOUNDATION(kCFNumberNaN), CORE_FOUNDATION(kCFNumberPositiveInfinity), CORE_FOUNDATION(kCFNumberNegativeInfinity),
    CORE_FOUNDATION(CFNumberGetTypeID), CORE_FOUNDATION(CFNumberCreate), CORE_FOUNDATION(CFNumberGetType),
    CORE_FOUNDATION(CFNumberGetByteSize), CORE_FOUNDATION(CFNumberIsFloatType), CORE_FOUNDATION(CFNumberGetValue),
    CORE_FOUNDATION(CFNumberCompare),
    CORE_FOUNDATION(CFUUIDGetTypeID), CORE_FOUNDATION(CFUUIDCreate), CORE_FOUNDATION(CFUUIDCreateFromUUIDBytes),
    CORE_FOUNDATION(CFUUIDGetConstantUUIDWithBytes), CORE_FOUNDATION(CFUUIDGetUUIDBytes),
    CORE_FOUNDATION(CFUUIDCreateFromString), CORE_FOUNDATION(CFUUIDCreateString),
    CORE_FOUNDATION(kCFAbsoluteTimeIntervalSince1970), CORE_FOUNDATION(kCFAbsoluteTimeIntervalSince1904),
    CORE_FOUNDATION(CFAbsoluteTimeGetCurrent), CORE_FOUNDATION(CFDateGetTypeID), CORE_FOUNDATION(CFDateCreate),
    CORE_FOUNDATION(CFDateGetAbsoluteTime), CORE_FOUNDATION(CFDateGetTimeIntervalSinceDate), CORE_FOUNDATION(CFDateCompare),
    CORE_FOUNDATION(CFTimeZoneGetTypeID), CORE_FOUNDATION(CFTimeZoneCopySystem),
    CORE_FOUNDATION(CFTimeZoneCopyDefault), CORE_FOUNDATION(CFTimeZoneCreateWithTimeIntervalFromGMT),
    CORE_FOUNDATION(CFTimeZoneCreateWithName), CORE_FOUNDATION(CFTimeZoneGetName),
    CORE_FOUNDATION(CFTimeZoneGetSecondsFromGMT), CORE_FOUNDATION(CFTimeZoneIsDaylightSavingTime),
    CORE_FOUNDATION(CFTimeZoneGetDaylightSavingTimeOffset), CORE_FOUNDATION(CFTimeZoneGetNextDaylightSavingTimeTransition),
    CORE_FOUNDATION(kCFTypeArrayCallBacks),
    CORE_FOUNDATION(CFArrayGetTypeID), CORE_FOUNDATION(CFArrayCreate), CORE_FOUNDATION(CFArrayCreateCopy),
    CORE_FOUNDATION(CFArrayCreateMutable), CORE_FOUNDATION(CFArrayCreateMutableCopy),
    CORE_FOUNDATION(CFArrayGetCount), CORE_FOUNDATION(CFArrayGetValueAtIndex), CORE_FOUNDATION(CFArrayGetValues),
    CORE_FOUNDATION(CFArrayGetFirstIndexOfValue), CORE_FOUNDATION(CFArrayContainsValue),
    CORE_FOUNDATION(CFArrayApplyFunction), CORE_FOUNDATION(CFArrayBSearchValues),
    CORE_FOUNDATION(CFArrayAppendValue), CORE_FOUNDATION(CFArrayAppendArray),
    CORE_FOUNDATION(CFArrayInsertValueAtIndex), CORE_FOUNDATION(CFArraySetValueAtIndex),
    CORE_FOUNDATION(CFArrayRemoveValueAtIndex), CORE_FOUNDATION(CFArrayRemoveAllValues),
    CORE_FOUNDATION(CFArraySortValues),
    CORE_FOUNDATION(CFHash), CORE_FOUNDATION(kCFTypeDictionaryKeyCallBacks),
    CORE_FOUNDATION(kCFTypeDictionaryValueCallBacks), CORE_FOUNDATION(kCFCopyStringDictionaryKeyCallBacks),
    CORE_FOUNDATION(CFDictionaryGetTypeID), CORE_FOUNDATION(CFDictionaryCreate),
    CORE_FOUNDATION(CFDictionaryCreateCopy), CORE_FOUNDATION(CFDictionaryCreateMutable),
    CORE_FOUNDATION(CFDictionaryCreateMutableCopy), CORE_FOUNDATION(CFDictionaryGetCount),
    CORE_FOUNDATION(CFDictionaryGetCountOfKey), CORE_FOUNDATION(CFDictionaryGetCountOfValue),
    CORE_FOUNDATION(CFDictionaryContainsKey), CORE_FOUNDATION(CFDictionaryContainsValue),
    CORE_FOUNDATION(CFDictionaryGetValue), CORE_FOUNDATION(CFDictionaryGetValueIfPresent),
    CORE_FOUNDATION(CFDictionaryGetKeysAndValues), CORE_FOUNDATION(CFDictionaryApplyFunction),
    CORE_FOUNDATION(CFDictionaryAddValue), CORE_FOUNDATION(CFDictionaryReplaceValue),
    CORE_FOUNDATION(CFDictionarySetValue), CORE_FOUNDATION(CFDictionaryRemoveValue),
    CORE_FOUNDATION(CFDictionaryRemoveAllValues),
    CORE_FOUNDATION(kCFAllocatorDefault), CORE_FOUNDATION(kCFAllocatorSystemDefault),
    CORE_FOUNDATION(kCFAllocatorMalloc), CORE_FOUNDATION(kCFAllocatorNull),
    CORE_FOUNDATION(CFAllocatorGetDefault), CORE_FOUNDATION(CFAllocatorAllocate),
    CORE_FOUNDATION(CFAllocatorDeallocate), CORE_FOUNDATION(CFDataGetTypeID),
    CORE_FOUNDATION(CFDataCreate), CORE_FOUNDATION(CFDataCreateCopy),
    CORE_FOUNDATION(CFDataCreateWithBytesNoCopy), CORE_FOUNDATION(CFDataGetLength),
    CORE_FOUNDATION(CFDataGetBytePtr), CORE_FOUNDATION(CFDataGetBytes),
    CORE_FOUNDATION(CFDataCreateMutable), CORE_FOUNDATION(CFDataCreateMutableCopy),
    CORE_FOUNDATION(CFDataGetMutableBytePtr), CORE_FOUNDATION(CFDataSetLength),
    CORE_FOUNDATION(CFDataIncreaseLength), CORE_FOUNDATION(CFDataAppendBytes),
    CORE_FOUNDATION(CFDataReplaceBytes), CORE_FOUNDATION(CFDataDeleteBytes),
    CORE_FOUNDATION(CFStringGetTypeID), CORE_FOUNDATION(CFStringCreateWithCharacters),
    CORE_FOUNDATION(CFStringGetSystemEncoding), CORE_FOUNDATION(CFStringCreateWithPascalString),
    CORE_FOUNDATION(CFStringCreateCopy), CORE_FOUNDATION(CFStringCreateWithSubstring),
    CORE_FOUNDATION(CFStringCreateWithBytes), CORE_FOUNDATION(CFStringCreateWithCString),
    CORE_FOUNDATION(CFStringCreateExternalRepresentation),
    CORE_FOUNDATION(CFStringCreateFromExternalRepresentation),
    CORE_FOUNDATION(CFStringCreateWithFileSystemRepresentation), CORE_FOUNDATION(CFStringGetLength),
    CORE_FOUNDATION(CFStringGetCharacterAtIndex), CORE_FOUNDATION(CFStringGetCharacters),
    CORE_FOUNDATION(CFStringGetCharactersPtr), CORE_FOUNDATION(CFStringGetBytes),
    CORE_FOUNDATION(CFStringGetIntValue), CORE_FOUNDATION(CFStringGetDoubleValue),
    CORE_FOUNDATION(CFStringCompare), CORE_FOUNDATION(CFStringCompareWithOptions),
    CORE_FOUNDATION(CFStringHasPrefix), CORE_FOUNDATION(CFStringHasSuffix),
    CORE_FOUNDATION(CFStringFindWithOptions), CORE_FOUNDATION(CFStringFind),
    CORE_FOUNDATION(CFStringCreateArrayWithFindResults),
    CORE_FOUNDATION(CFStringCreateArrayBySeparatingStrings), CORE_FOUNDATION(CFStringCreateByCombiningStrings),
    CORE_FOUNDATION(CFStringGetMaximumSizeForEncoding),
    CORE_FOUNDATION(CFStringGetPascalString),
    CORE_FOUNDATION(CFStringGetCStringPtr), CORE_FOUNDATION(CFStringGetCString),
    CORE_FOUNDATION(CFStringGetMaximumSizeOfFileSystemRepresentation),
    CORE_FOUNDATION(CFStringGetFileSystemRepresentation),
    CORE_FOUNDATION(CFURLGetTypeID), CORE_FOUNDATION(CFURLCreateFromFileSystemRepresentation),
    CORE_FOUNDATION(CFURLCreateFromFileSystemRepresentationRelativeToBase),
    CORE_FOUNDATION(CFURLCreateWithFileSystemPath), CORE_FOUNDATION(CFURLCreateWithFileSystemPathRelativeToBase),
    CORE_FOUNDATION(CFURLCreateWithString), CORE_FOUNDATION(CFURLCreateAbsoluteURLWithBytes),
    CORE_FOUNDATION(CFURLGetBaseURL), CORE_FOUNDATION(CFURLGetString), CORE_FOUNDATION(CFURLCopyScheme),
    CORE_FOUNDATION(CFURLCopyPath), CORE_FOUNDATION(CFURLHasDirectoryPath),
    CORE_FOUNDATION(CFURLCopyLastPathComponent), CORE_FOUNDATION(CFURLCopyPathExtension),
    CORE_FOUNDATION(CFURLCreateCopyAppendingPathComponent), CORE_FOUNDATION(CFURLCreateCopyDeletingLastPathComponent),
    CORE_FOUNDATION(CFURLCreateCopyAppendingPathExtension), CORE_FOUNDATION(CFURLCreateCopyDeletingPathExtension),
    CORE_FOUNDATION(CFURLCopyAbsoluteURL), CORE_FOUNDATION(CFURLCopyFileSystemPath),
    CORE_FOUNDATION(CFURLGetFileSystemRepresentation),
    GRAPHICS(kCGColorSpaceSRGB), GRAPHICS(kCGColorSpaceGenericRGB), GRAPHICS(kCGColorSpaceGenericGray),
    GRAPHICS(CGColorSpaceCreateDeviceGray), GRAPHICS(CGColorSpaceGetTypeID),
    GRAPHICS(CGColorSpaceCreateDeviceRGB), GRAPHICS(CGColorSpaceCreateWithName),
    GRAPHICS(CGColorSpaceRetain), GRAPHICS(CGColorSpaceRelease),
    GRAPHICS(CGColorSpaceGetModel), GRAPHICS(CGColorSpaceGetNumberOfComponents),
    GRAPHICS(kCGColorBlack), GRAPHICS(kCGColorWhite), GRAPHICS(kCGColorClear),
    GRAPHICS(CGColorGetConstantColor), GRAPHICS(CGColorCreate), GRAPHICS(CGColorCreateGenericGray),
    GRAPHICS(CGColorCreateGenericRGB), GRAPHICS(CGColorCreateSRGB),
    GRAPHICS(CGColorCreateCopy), GRAPHICS(CGColorCreateCopyWithAlpha),
    GRAPHICS(CGColorRetain), GRAPHICS(CGColorRelease), GRAPHICS(CGColorGetTypeID),
    GRAPHICS(CGColorGetColorSpace), GRAPHICS(CGColorGetNumberOfComponents),
    GRAPHICS(CGColorGetComponents), GRAPHICS(CGColorGetAlpha), GRAPHICS(CGColorEqualToColor),
    GRAPHICS(CGGradientCreateWithColorComponents), GRAPHICS(CGGradientRetain),
    GRAPHICS(CGGradientRelease), GRAPHICS(CGGradientGetTypeID),
    GRAPHICS(CGContextDrawLinearGradient), GRAPHICS(CGContextDrawRadialGradient),
    GRAPHICS(CGDataProviderCreateWithData), GRAPHICS(CGDataProviderRetain), GRAPHICS(CGDataProviderRelease),
    GRAPHICS(CGDataProviderCreateWithCFData), GRAPHICS(CGDataProviderCreateWithFilename),
    GRAPHICS(CGDataProviderCreateWithURL),
    GRAPHICS(CGDataProviderCreateSequential), GRAPHICS(CGDataProviderCopyData),
    GRAPHICS(CGDataConsumerCreate), GRAPHICS(CGDataConsumerCreateWithCFData),
    GRAPHICS(CGDataConsumerRetain), GRAPHICS(CGDataConsumerRelease), GRAPHICS(CGDataConsumerGetTypeID),
    GRAPHICS(CGBitmapContextCreate), GRAPHICS(CGBitmapContextCreateWithData),
    GRAPHICS(CGBitmapContextCreateImage), GRAPHICS(CGBitmapContextGetData),
    GRAPHICS(CGBitmapContextGetWidth), GRAPHICS(CGBitmapContextGetHeight),
    GRAPHICS(CGBitmapContextGetBitsPerComponent), GRAPHICS(CGBitmapContextGetBitsPerPixel),
    GRAPHICS(CGBitmapContextGetBytesPerRow), GRAPHICS(CGBitmapContextGetColorSpace),
    GRAPHICS(CGBitmapContextGetBitmapInfo), GRAPHICS(CGBitmapContextGetAlphaInfo),
    GRAPHICS(CGContextClearRect), GRAPHICS(CGContextDrawImage),
    GRAPHICS(CGContextFlush), GRAPHICS(CGContextSynchronize),
    GRAPHICS(CGPDFContextCreate), GRAPHICS(CGPDFContextBeginPage), GRAPHICS(CGPDFContextEndPage),
    GRAPHICS(CGPDFContextClose), GRAPHICS(CGContextRetain), GRAPHICS(CGContextRelease),
    GRAPHICS(CGContextGetTypeID), GRAPHICS(CGContextBeginPage), GRAPHICS(CGContextEndPage),
    GRAPHICS(CGContextSaveGState), GRAPHICS(CGContextRestoreGState), GRAPHICS(CGContextGetCTM),
    GRAPHICS(CGContextConcatCTM), GRAPHICS(CGContextTranslateCTM), GRAPHICS(CGContextScaleCTM),
    GRAPHICS(CGContextRotateCTM), GRAPHICS(CGContextSetAlpha),
    GRAPHICS(CGContextGetInterpolationQuality), GRAPHICS(CGContextSetInterpolationQuality),
    GRAPHICS(CGContextSetGrayFillColor),
    GRAPHICS(CGContextSetFillColorSpace), GRAPHICS(CGContextSetStrokeColorSpace),
    GRAPHICS(CGContextSetFillColor), GRAPHICS(CGContextSetStrokeColor),
    GRAPHICS(CGContextSetFillColorWithColor), GRAPHICS(CGContextSetStrokeColorWithColor),
    GRAPHICS(CGContextSetRGBFillColor), GRAPHICS(CGContextFillRect),
    GRAPHICS(CGContextSetGrayStrokeColor), GRAPHICS(CGContextSetRGBStrokeColor),
    GRAPHICS(CGContextSetLineWidth), GRAPHICS(CGContextSetLineCap), GRAPHICS(CGContextSetLineJoin),
    GRAPHICS(CGContextSetMiterLimit), GRAPHICS(CGContextSetLineDash),
    GRAPHICS(CGContextSetShouldAntialias), GRAPHICS(CGContextSetAllowsAntialiasing),
    GRAPHICS(CGContextBeginPath), GRAPHICS(CGContextIsPathEmpty), GRAPHICS(CGContextMoveToPoint),
    GRAPHICS(CGContextAddLineToPoint), GRAPHICS(CGContextAddLines), GRAPHICS(CGContextAddRect),
    GRAPHICS(CGContextAddPath),
    GRAPHICS(CGContextAddCurveToPoint), GRAPHICS(CGContextAddQuadCurveToPoint),
    GRAPHICS(CGContextAddArc), GRAPHICS(CGContextAddArcToPoint), GRAPHICS(CGContextAddEllipseInRect),
    GRAPHICS(CGContextFillEllipseInRect), GRAPHICS(CGContextStrokeEllipseInRect),
    GRAPHICS(CGContextClosePath), GRAPHICS(CGContextDrawPath), GRAPHICS(CGContextFillPath),
    GRAPHICS(CGContextEOFillPath), GRAPHICS(CGContextStrokePath), GRAPHICS(CGContextStrokeRect),
    GRAPHICS(CGContextStrokeRectWithWidth), GRAPHICS(CGContextStrokeLineSegments),
    GRAPHICS(CGContextClip), GRAPHICS(CGContextEOClip), GRAPHICS(CGContextClipToRect),
    GRAPHICS(CGContextClipToRects), GRAPHICS(CGContextGetClipBoundingBox),
    GRAPHICS(CGPathCreateMutable), GRAPHICS(CGPathCreateMutableCopy), GRAPHICS(CGPathCreateCopy),
    GRAPHICS(CGPathCreateCopyByTransformingPath), GRAPHICS(CGPathCreateMutableCopyByTransformingPath),
    GRAPHICS(CGPathCreateCopyByDashingPath), GRAPHICS(CGPathCreateCopyByStrokingPath),
    GRAPHICS(CGPathCreateWithRect), GRAPHICS(CGPathCreateWithEllipseInRect),
    GRAPHICS(CGPathCreateWithRoundedRect), GRAPHICS(CGPathRetain), GRAPHICS(CGPathRelease),
    GRAPHICS(CGPathGetTypeID), GRAPHICS(CGPathEqualToPath), GRAPHICS(CGPathGetBoundingBox),
    GRAPHICS(CGPathGetPathBoundingBox), GRAPHICS(CGPathGetCurrentPoint), GRAPHICS(CGPathIsEmpty),
    GRAPHICS(CGPathIsRect), GRAPHICS(CGPathApply), GRAPHICS(CGPathContainsPoint),
    GRAPHICS(CGPathMoveToPoint), GRAPHICS(CGPathAddLineToPoint), GRAPHICS(CGPathAddQuadCurveToPoint),
    GRAPHICS(CGPathAddCurveToPoint), GRAPHICS(CGPathCloseSubpath), GRAPHICS(CGPathAddLines),
    GRAPHICS(CGPathAddRect), GRAPHICS(CGPathAddRects), GRAPHICS(CGPathAddRoundedRect),
    GRAPHICS(CGPathAddArc), GRAPHICS(CGPathAddRelativeArc), GRAPHICS(CGPathAddArcToPoint),
    GRAPHICS(CGPathAddEllipseInRect), GRAPHICS(CGPathAddPath),
    GRAPHICS(CGPathGetNumberOfElements), GRAPHICS(CGPathGetNumberOfPoints),
    GRAPHICS(CGAffineTransformIdentity), GRAPHICS(CGAffineTransformMakeTranslation),
    GRAPHICS(CGAffineTransformMakeScale), GRAPHICS(CGAffineTransformMakeRotation),
    GRAPHICS(CGAffineTransformTranslate), GRAPHICS(CGAffineTransformScale),
    GRAPHICS(CGAffineTransformRotate), GRAPHICS(CGAffineTransformConcat),
    GRAPHICS(CGAffineTransformInvert), GRAPHICS(CGAffineTransformEqualToTransform),
    GRAPHICS(CGRectApplyAffineTransform), GRAPHICS(CGPointZero), GRAPHICS(CGSizeZero),
    GRAPHICS(CGRectZero), GRAPHICS(CGRectNull), GRAPHICS(CGRectInfinite),
    GRAPHICS(CGRectCreateDictionaryRepresentation), GRAPHICS(CGRectMakeWithDictionaryRepresentation),
    GRAPHICS(CGRectGetMinX), GRAPHICS(CGRectGetMidX), GRAPHICS(CGRectGetMaxX),
    GRAPHICS(CGRectGetMinY), GRAPHICS(CGRectGetMidY), GRAPHICS(CGRectGetMaxY),
    GRAPHICS(CGRectGetWidth), GRAPHICS(CGRectGetHeight),
    GRAPHICS(CGRectIsNull), GRAPHICS(CGRectIsEmpty), GRAPHICS(CGRectIsInfinite),
    GRAPHICS(CGRectEqualToRect), GRAPHICS(CGRectContainsPoint), GRAPHICS(CGRectContainsRect),
    GRAPHICS(CGRectIntersectsRect), GRAPHICS(CGRectStandardize), GRAPHICS(CGRectInset),
    GRAPHICS(CGRectOffset), GRAPHICS(CGRectIntegral), GRAPHICS(CGRectIntersection), GRAPHICS(CGRectUnion),
    GRAPHICS(CGImageCreate), GRAPHICS(CGImageCreateCopy), GRAPHICS(CGImageCreateWithImageInRect),
    GRAPHICS(CGImageCreateWithPNGDataProvider),
    GRAPHICS(CGImageRetain), GRAPHICS(CGImageRelease),
    GRAPHICS(CGImageGetWidth), GRAPHICS(CGImageGetHeight), GRAPHICS(CGImageGetBytesPerRow),
    GRAPHICS(CGImageGetBitsPerComponent), GRAPHICS(CGImageGetBitsPerPixel),
    GRAPHICS(CGImageGetColorSpace), GRAPHICS(CGImageGetDataProvider), GRAPHICS(CGImageGetBitmapInfo),
    GRAPHICS(CGImageGetAlphaInfo), GRAPHICS(CGImageGetDecode), GRAPHICS(CGImageIsMask),
    GRAPHICS(CGImageGetShouldInterpolate), GRAPHICS(CGImageGetRenderingIntent),
    VIMAGE(vImagePremultiplyData_RGBA8888),
    VIMAGE(vImageUnpremultiplyData_RGBA8888),
    VIMAGE(vImageVerticalReflect_ARGB8888),
    VIMAGE(vImagePermuteChannels_ARGB8888),
    VIMAGE(vImageHistogramCalculation_ARGB8888),
    VIMAGE(vImageBoxConvolve_ARGB8888),
    VIMAGE(vImageScale_ARGB8888),
    VIMAGE(vImageDilate_ARGBFFFF),
    VIMAGE(vImageConverter_CreateWithCGImageFormat),
    VIMAGE(vImageConvert_AnyToAny),
    VIMAGE(vImageConverter_Release),
    VIMAGE(vImageBuffer_InitWithCGImage),
    BIND(system_lib, "_fflush", &fflush),
    BIND(system_lib, "_perror", &perror),
};
} // namespace

bool provides_library(std::string_view library) {
    for (const auto &entry : bindings)
        if (library == entry.library)
            return true;
    return false;
}

uintptr_t resolve(std::string_view library, std::string_view symbol) {
    for (const auto &entry : bindings)
        if (library == entry.library && symbol == entry.symbol)
            return entry.address;
    return 0;
}

void list_exports() {
    for (const auto &entry : bindings)
        std::printf("%s\t%s\n", entry.library, entry.symbol);
}
