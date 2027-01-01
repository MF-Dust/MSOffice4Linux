#ifndef FOUNDATION_MIN_HEADER
#define FOUNDATION_MIN_HEADER
#include <stddef.h>
typedef signed char BOOL;
#define YES ((BOOL)1)
#define NO ((BOOL)0)
#ifndef nil
#define nil ((id)0)
#endif
typedef unsigned long NSUInteger;
typedef long NSInteger;
typedef unsigned short unichar;
typedef struct _NSRange { NSUInteger location; NSUInteger length; } NSRange;
typedef enum { NSOrderedAscending = -1, NSOrderedSame = 0, NSOrderedDescending = 1 } NSComparisonResult;
enum { NSASCIIStringEncoding = 1, NSISOLatin1StringEncoding = 5, NSUTF8StringEncoding = 4, NSUnicodeStringEncoding = 10, NSMacOSRomanStringEncoding = 30 };

@class NSString, NSArray, NSMutableArray, NSDictionary, NSMutableDictionary, NSNumber, NSData, NSURL, NSAutoreleasePool;

@interface NSObject { Class isa; void *_cf_obj; }
+ (id)alloc;
- (id)init;
- (id)retain;
- (void)release;
- (id)autorelease;
- (void)dealloc;
- (id)copy;
- (BOOL)isEqual:(id)other;
- (unsigned long)hash;
- (Class)class;
- (NSString *)description;
- (void *)cfObject;
@end

@interface NSString : NSObject { void *_utf8_cache; }
- (unsigned long)length;
- (unichar)characterAtIndex:(NSUInteger)index;
- (const char *)UTF8String;
- (const char *)cStringUsingEncoding:(unsigned long)encoding;
- (BOOL)isEqualToString:(NSString *)other;
- (NSComparisonResult)compare:(NSString *)other;
- (NSString *)substringFromIndex:(NSUInteger)from;
- (NSString *)substringToIndex:(NSUInteger)to;
- (NSString *)substringWithRange:(NSRange)range;
- (NSString *)stringByAppendingString:(NSString *)other;
- (id)initWithUTF8String:(const char *)s;
- (id)initWithString:(NSString *)other;
+ (id)stringWithUTF8String:(const char *)s;
+ (id)stringWithCString:(const char *)s encoding:(unsigned long)enc;
+ (id)stringWithString:(NSString *)other;
@end

@interface NSArray : NSObject
- (unsigned long)count;
- (id)objectAtIndex:(NSUInteger)idx;
- (BOOL)containsObject:(id)obj;
+ (id)array;
+ (id)arrayWithObjects:(const id *)objects count:(NSUInteger)count;
+ (id)arrayWithArray:(NSArray *)other;
@end

@interface NSMutableArray : NSArray
- (void)addObject:(id)obj;
- (void)removeLastObject;
@end

@interface NSDictionary : NSObject
- (unsigned long)count;
- (id)objectForKey:(id)key;
+ (id)dictionary;
+ (id)dictionaryWithObjects:(const id *)objects forKeys:(const id *)keys count:(NSUInteger)count;
@end

@interface NSMutableDictionary : NSDictionary
- (void)setObject:(id)object forKey:(id)key;
@end

@interface NSNumber : NSObject
- (int)intValue;
- (long)integerValue;
- (double)doubleValue;
- (float)floatValue;
- (BOOL)boolValue;
- (BOOL)isEqualToNumber:(NSNumber *)other;
+ (id)numberWithInt:(int)v;
+ (id)numberWithInteger:(long)v;
+ (id)numberWithBool:(BOOL)v;
+ (id)numberWithDouble:(double)v;
@end

@interface NSData : NSObject
- (const void *)bytes;
- (unsigned long)length;
- (BOOL)isEqualToData:(NSData *)other;
+ (id)dataWithBytes:(const void *)bytes length:(unsigned long)length;
@end

@interface NSURL : NSObject
- (NSString *)path;
- (NSString *)absoluteString;
+ (id)fileURLWithPath:(NSString *)path;
@end

@interface NSAutoreleasePool : NSObject
- (void)drain;
@end
#endif

// Explicit D17 bridge helpers exported by the Foundation builtin library.
void *guest_foundation_get_cf_object(void *obj);
void *guest_foundation_wrap_cf_object(const void *cf_obj);
unsigned long long guest_objc_alloc_total(void);
unsigned long long guest_objc_free_total(void);
