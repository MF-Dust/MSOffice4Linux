#include <CoreServices/CoreServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
        CHECK(AEObjectInit() == noErr, "AEObjectInit returns noErr");
        CHECK(AEObjectInit() == noErr, "AEObjectInit is idempotent");

        TextEncoding utf8 = CreateTextEncoding(kTextEncodingUnicodeDefault, kUnicodeNoSubset, kUnicodeUTF8Format);
        Str255 name;
        OSStatus err = TECGetTextEncodingInternetName(utf8, name);
        CHECK(err == noErr, "TECGetTextEncodingInternetName UTF-8 status");
        CHECK(name[0] == 5 && memcmp(name + 1, "utf-8", 5) == 0, "TECGetTextEncodingInternetName UTF-8 name");
        err = TECGetTextEncodingInternetName(kTextEncodingUS_ASCII, name);
        CHECK(err == noErr && name[0] == 8 && memcmp(name + 1, "us-ascii", 8) == 0, "TECGetTextEncodingInternetName US-ASCII name");
        err = TECGetTextEncodingInternetName((TextEncoding) 0xdeadbeef, name);
        CHECK(err == kTextUnsupportedEncodingErr, "TECGetTextEncodingInternetName unknown encoding error");
        ItemCount count = 99;
        CHECK(TECCountAvailableSniffers(&count) == kTECMissingTableErr && count == 0, "TECCountAvailableSniffers reports missing tables");
        ItemCount actual = 99;
        CHECK(TECGetAvailableSniffers(NULL, 0, &actual) == kTECMissingTableErr && actual == 0, "TECGetAvailableSniffers reports missing tables");

        CSIdentityQueryRef query = CSIdentityQueryCreateForCurrentUser(kCFAllocatorDefault);
        CHECK(query != NULL && CFGetTypeID(query) == CSIdentityQueryGetTypeID(), "CSIdentityQueryCreateForCurrentUser returns CSIdentityQuery");
        CFErrorRef queryError = NULL;
        CHECK(CSIdentityQueryExecute(query, 0, &queryError), "CSIdentityQueryExecute succeeds");
        CHECK(queryError == NULL, "CSIdentityQueryExecute leaves error NULL on success");
        CFArrayRef results = CSIdentityQueryCopyResults(query);
        CHECK(results != NULL && CFArrayGetCount(results) == 1, "CSIdentityQueryCopyResults returns one identity");
        if (results != NULL && CFArrayGetCount(results) > 0) {
            CSIdentityRef identity = (CSIdentityRef) CFArrayGetValueAtIndex(results, 0);
            CHECK(CFGetTypeID(identity) == CSIdentityGetTypeID(), "result is a CSIdentity");
            CFUUIDRef uuid = CSIdentityGetUUID(identity);
            CHECK(uuid != NULL && CFGetTypeID(uuid) == CFUUIDGetTypeID(), "CSIdentityGetUUID returns a CFUUID");
            CFStringRef posix = CSIdentityGetPosixName(identity);
            struct passwd *pw = getpwuid(getuid());
            CHECK(posix != NULL && pw != NULL && pw->pw_name != NULL &&
                  CFStringCompare(posix, CFStringCreateWithCString(kCFAllocatorDefault, pw->pw_name, kCFStringEncodingUTF8), 0) == kCFCompareEqualTo,
                  "CSIdentityGetPosixName matches getpwuid");
            CHECK(CSIdentityGetFullName(identity) != NULL, "CSIdentityGetFullName is non-NULL");
            CHECK(CSIdentityGetClass(identity) == kCSIdentityClassUser, "CSIdentityGetClass is user");
            if (uuid != NULL) {
                CFStringRef uuidString = CFUUIDCreateString(kCFAllocatorDefault, uuid);
                char buf[64];
                CFStringGetCString(uuidString, buf, sizeof(buf), kCFStringEncodingUTF8);
                printf("INFO current user UUID=%s\n", buf);
                CFRelease(uuidString);
            }
        }
        if (results != NULL) CFRelease(results);
        CSIdentityQueryRef second = CSIdentityQueryCreateForCurrentUser(kCFAllocatorDefault);
        CHECK(CSIdentityQueryExecute(second, 0, NULL), "second current-user query executes");
        CFArrayRef results2 = CSIdentityQueryCopyResults(second);
        if (results != NULL && results2 != NULL && CFArrayGetCount(results2) > 0) {
            CFUUIDRef u1 = CSIdentityGetUUID((CSIdentityRef) CFArrayGetValueAtIndex(results, 0));
            CFUUIDRef u2 = CSIdentityGetUUID((CSIdentityRef) CFArrayGetValueAtIndex(results2, 0));
            CHECK(u1 != NULL && u2 != NULL && CFEqual(u1, u2), "current-user UUID is stable across queries");
        }
        if (results2 != NULL) CFRelease(results2);
        if (query != NULL) CFRelease(query);
        if (second != NULL) CFRelease(second);
    printf("CORESERVICES_SYMBOLS_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
