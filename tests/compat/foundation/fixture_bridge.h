#ifndef FOUNDATION_TEST_FIXTURE_BRIDGE_H
#define FOUNDATION_TEST_FIXTURE_BRIDGE_H

#import <Foundation/Foundation.h>

int printf(const char *fmt, ...);
int strcmp(const char *a, const char *b);
unsigned long strlen(const char *s);
void *memcpy(void *dst, const void *src, unsigned long n);

// TrackingString is an NSString subclass compiled into libA.dylib. Its -dealloc
// increments a libA counter before chaining to NSString -dealloc, giving guest
// tests an exact, observable object-destruction signal.
@interface TrackingString : NSString {
    int tag_for_layout;
}
@end

unsigned long fa_tracking_deallocs(void);
void *fa_new_tracking_utf8(const char *s);      // +1 owned TrackingString
void *fa_make_literal_greeting(void);           // borrowed immortal @"..."
void *fa_make_literal_emoji(void);              // borrowed @"😀"
void *fa_new_owned_phrase(void);                // +1 owned NSString from libA
void *fa_make_autoreleased_phrase(void);        // +0 autoreleased NSString from libA
void *fa_make_owned_array(void);                // +1 owned NSMutableArray
void *fa_make_owned_dict(void);                 // +1 owned NSMutableDictionary (nested array)

unsigned long fb_read_len_from_libB(void *s);
void *fb_append_from_libB(void *s);             // +0 autoreleased NSString
long fb_compare_utf8_from_libB(void *s, const char *cstr);
void *fb_array_item_from_libB(void *arr, unsigned long idx);
void *fb_dict_value_utf8_from_libB(void *d, const char *key);
void *fb_create_tracking_from_libB(const char *utf8); // +1 TrackingString via [TrackingString alloc]

// CoreFoundation minimal declarations for explicit D17 bridge verification.
typedef const void *CFStringRef;
typedef const void *CFTypeRef;
CFStringRef CFStringCreateWithCString(const void *allocator, const char *cstr, unsigned long encoding);
long CFStringGetLength(CFStringRef s);
unsigned long CFGetTypeID(CFTypeRef ref);
CFTypeRef CFRetain(CFTypeRef ref);
void CFRelease(CFTypeRef ref);
unsigned long CFStringGetTypeID(void);
const char *class_getName(void *cls);
void *class_getSuperclass(void *cls);
void *object_getClass(void *obj);

#define K_CF_UTF8_ENCODING 0x08000100UL

#endif
