#pragma once
#include <stdbool.h>

// Freestanding Apple ObjC 2 ABI declarations for D14 fixtures (no Apple SDK).
typedef struct objc_class *Class;
typedef struct objc_object *id;
struct objc_object { struct objc_class *isa; };
typedef void *SEL;

void *calloc(unsigned long n, unsigned long size);
void *malloc(unsigned long size);
void free(void *p);
void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);
int memcmp(const void *a, const void *b, unsigned long n);
int strcmp(const char *a, const char *b);
int printf(const char *fmt, ...);
int puts(const char *s);
void abort(void) __attribute__((noreturn));

// Runtime C entry points exported by our libobjc implementation.
void *sel_registerName(const char *name);
void *sel_getUid(const char *name);
const char *sel_getName(void *sel);
bool sel_isEqual(void *a, void *b);
void *objc_getClass(const char *name);
void *objc_lookUpClass(const char *name);
void *objc_getRequiredClass(const char *name);
void *objc_getMetaClass(const char *name);
const char *class_getName(void *cls);
void *class_getSuperclass(void *cls);
bool class_isMetaClass(void *cls);
void *object_getClass(void *obj);
const char *object_getClassName(void *obj);
unsigned long class_getInstanceSize(void *cls);
bool class_respondsToSelector(void *obj, void *sel);
void *class_getInstanceMethod(void *cls, void *sel);
void *class_getClassMethod(void *cls, void *sel);
void *class_getMethodImplementation(void *cls, void *sel);
void **class_copyMethodList(void *cls, unsigned int *outCount);
void *method_getImplementation(void *method);
void *method_getName(void *method);
const char *method_getTypeEncoding(void *method);
void *class_getInstanceVariable(void *cls, const char *name);
long ivar_getOffset(void *ivar);
const char *ivar_getName(void *ivar);
void *object_getIvar(void *obj, void *ivar);
void object_setIvar(void *obj, void *ivar, void *value);
void *objc_alloc(void *cls);
void *objc_retain(void *obj);
void objc_release(void *obj);
void *objc_autorelease(void *obj);
void *objc_autoreleaseReturnValue(void *obj);
void *objc_autoreleasePoolPush(void *ctx);
void objc_autoreleasePoolPop(void *token);
void *guest_objc_alloc_instance(void *cls);
void guest_objc_free_instance(void *obj);
unsigned long long guest_objc_alloc_total(void);
unsigned long long guest_objc_free_total(void);

// Message entry points (also callable through typed function pointers in tests).
void objc_msgSend();
void objc_msgSend_stret();
void objc_msgSend_fpret();
void objc_msgSendSuper_stret();
void objc_msgSendSuper();
void objc_msgSendSuper2();
