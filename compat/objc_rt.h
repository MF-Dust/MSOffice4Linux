#pragma once

// Minimal Apple ABI (x86_64 macOS, ObjC 2 non-fragile ABI) runtime prototype.
// Links into macho-run (host ELF); Mach-O guests import symbols from
// /usr/lib/libobjc.A.dylib via bindings.cpp BIND("/usr/lib/libobjc.A.dylib", ...).

#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
#include <string>
#include <vector>

extern "C" {
#endif

// Message dispatcher entry points implemented in assembly in objc_rt.cpp.
// Mach-O bindings: _objc_msgSend, _objc_msgSend_stret, _objc_msgSend_fpret,
// _objc_msgSendSuper, _objc_msgSendSuper2 (and *_stret super variants).
void objc_msgSend();
void objc_msgSend_stret();
void objc_msgSend_fpret();
void objc_msgSendSuper();
void objc_msgSendSuper2();
void objc_msgSendSuper_stret();
void objc_msgSendSuper2_stret();

// Storage address bound to Mach-O "__objc_empty_cache" for class_t cache slots.
// Our dispatcher never reads class_t cache fields; slots are writable placeholders.
extern unsigned char guest_objc_empty_cache[32];

// Selector registration / inspection. SEL values are canonical interned C-string
// pointers (pointer equality iff same selector for interned values).
void *sel_registerName(const char *name);
void *sel_getUid(const char *name);
const char *sel_getName(void *sel);
bool sel_isEqual(void *a, void *b);

// Class registry lookup.
void *objc_getClass(const char *name);
void *objc_lookUpClass(const char *name);
void *objc_getRequiredClass(const char *name);
void *objc_getMetaClass(const char *name);

const char *class_getName(void *cls);
void *class_getSuperclass(void *cls);
bool class_isMetaClass(void *cls);
void *object_getClass(void *obj);
const char *object_getClassName(void *obj);
size_t class_getInstanceSize(void *cls);
bool class_respondsToSelector(void *obj, void *sel);

// Method handles are pointers to heap-persistent MethodEntry objects owned by the
// runtime registry. Opaque to callers.
void *class_getInstanceMethod(void *cls, void *sel);
void *class_getClassMethod(void *cls, void *sel);
void *class_getMethodImplementation(void *cls, void *sel);
void **class_copyMethodList(void *cls, unsigned int *outCount);
void *method_getImplementation(void *method);
void *method_getName(void *method);
const char *method_getTypeEncoding(void *method);

// Ivar handles are pointers to heap-persistent IvarEntry objects.
void *class_getInstanceVariable(void *cls, const char *name);
ptrdiff_t ivar_getOffset(void *ivar);
const char *ivar_getName(void *ivar);
void *object_getIvar(void *obj, void *ivar);
void object_setIvar(void *obj, void *ivar, void *value);

// Allocation / MRC helpers (also callable from guest root classes).
void *objc_alloc(void *cls);
void *objc_alloc_init(void *cls);
void *objc_retain(void *obj);
void objc_release(void *obj);
void *objc_autorelease(void *obj);
void *objc_autoreleaseReturnValue(void *obj);
void *objc_autoreleasePoolPush(void *ctx);
void objc_autoreleasePoolPop(void *token);
void *guest_objc_alloc_instance(void *cls);
void guest_objc_free_instance(void *obj);
uint64_t guest_objc_alloc_total(void);
uint64_t guest_objc_free_total(void);

// Lookup helpers invoked by the assembly trampolines. They never return NULL:
// unknown classes/selectors print a diagnostic and abort().
void *guest_objc_lookup_normal(void *self_obj, void *sel);
void *guest_objc_lookup_super(void *super_ptr, void *sel, int is_super2);

#ifdef __cplusplus
} // extern "C"

namespace guest_objc {

// Per-image ObjC metadata sections supplied by the loader hook (addresses already
// rebased and bound to runtime addresses). All sizes are element counts.
struct ImageSections {
    const void *image_key = nullptr; // unique per loaded image (e.g. image->memory)
    uintptr_t image_begin = 0;       // mapped address range [begin, end) for sanity checks
    uintptr_t image_end = 0;
    const void *classlist = nullptr;
    size_t class_count = 0;
    const void *catlist = nullptr;
    size_t cat_count = 0;
    const void *nlcatlist = nullptr;
    size_t nlcat_count = 0;
    const void *selrefs = nullptr;   // interned in place when selrefs_writable is true
    size_t selref_count = 0;
    bool selrefs_writable = false;
};

// Register classes/metaclasses and apply categories from images in dependency order.
// No guest code is executed and no lock is held while calling anything outside host C++.
// Duplicate Class* re-registration and same-name conflicts are diagnosed to stderr,
// counted in duplicate_registration_count(), and never silently overwrite name bindings.
bool register_images(const std::vector<ImageSections> &images, std::string &err) __attribute__((weak));

// Call pending +load methods for one image (class +loads superclass-first including
// cross-image superclasses, then category +loads). Each class/category +load runs at most once.
void run_load_methods_for_image(const void *image_key) __attribute__((weak));
void run_all_load_methods();

size_t duplicate_registration_count();
size_t name_conflict_count();
uint64_t instance_alloc_count();
uint64_t instance_free_count();

// Only for isolated host unit tests: clears registries, +load/+initialize state and
// object side-tables (caller must have released all allocated instances first).
void reset_for_testing();

} // namespace guest_objc
#endif
