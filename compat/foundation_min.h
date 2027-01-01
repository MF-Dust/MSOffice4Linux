#pragma once

// Minimal Foundation NS object wrappers over the standalone CoreFoundation
// implementation, bridged to J's Objective-C runtime (compat/objc_rt.h).
// Host ELF module linked into macho-run. No unconditional NS<->CF pointer casts:
// wrappers store a +1 owned CF object reference at instance offset +8 and use
// explicit bridge functions below for CF<->NS crossings.

#include <stddef.h>
#include <stdint.h>

typedef struct NSRange { unsigned long location; unsigned long length; } NSRange;

#ifdef __cplusplus
extern "C" {
#endif

// Storage for class_t (40 bytes each, x86_64 ObjC 2 ABI). A class symbol's
// address is the Class pointer itself (matching Mach-O _OBJC_CLASS_$_<Name>).
// Populated once by the default-priority constructor (runs after objc_rt.cpp global constructors) before main().
#define FD_DECLARE_CLASS_SLOTS(Name) \
    extern unsigned char guest_fd_cls_##Name[40]; \
    extern unsigned char guest_fd_meta_##Name[40]

FD_DECLARE_CLASS_SLOTS(NSObject);
FD_DECLARE_CLASS_SLOTS(NSString);
FD_DECLARE_CLASS_SLOTS(NSArray);
FD_DECLARE_CLASS_SLOTS(NSMutableArray);
FD_DECLARE_CLASS_SLOTS(NSDictionary);
FD_DECLARE_CLASS_SLOTS(NSMutableDictionary);
FD_DECLARE_CLASS_SLOTS(NSNumber);
FD_DECLARE_CLASS_SLOTS(NSData);
FD_DECLARE_CLASS_SLOTS(NSURL);
FD_DECLARE_CLASS_SLOTS(NSAutoreleasePool);
FD_DECLARE_CLASS_SLOTS(NSConstantString); // ObjC name "__NSCFConstantString" (internal, for @"...")

#undef FD_DECLARE_CLASS_SLOTS

// Register all synthetic Foundation classes into guest_objc (idempotent within
// this process). Returns 1 on success (or already registered), 0 on failure.
int guest_foundation_register_classes(void);

// Explicit CF <-> NS bridge API (D17 rules):
// - guest_foundation_get_cf_object(obj): returns a +1 retained CFTypeRef for an
//   NSString/NSArray/NSDictionary/NSNumber/NSData/NSURL wrapper (or a CFStringRef
//   materialized from a @"..." constant string). Caller must CFRelease. Returns
//   NULL for NULL, NSAutoreleasePool, or unsupported/uninitialized objects.
//   Underlying CF pointer identity is preserved for non-constant CF-backed wrappers.
// - guest_foundation_wrap_cf_object(cf): returns a new +1 owned ObjC wrapper
//   (caller must release/autorelease it) holding a retained CF reference to cf,
//   dispatched by CFGetTypeID (CFString/CFArray/CFDictionary/CFNumber/CFBoolean/
//   CFData/CFURL). Returns NULL for NULL or unsupported CF types. Never treats
//   the NS wrapper address itself as a CF object address.
void *guest_foundation_get_cf_object(void *obj);
void *guest_foundation_wrap_cf_object(const void *cf_obj);

// Look up one of this module's registered Class pointers by ObjC class name
// (returns NULL for unknown or not-yet-registered names).
void *guest_foundation_class_pointer(const char *name);

#ifdef __cplusplus
}
#endif
