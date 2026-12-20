/* M4 guest test: login keychain creation/default and SecItem lifecycle/persistence. */
#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

static CFDictionaryRef make_query(const char *service, const char *account, int return_data)
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef cls = CFSTR("genp");
    CFStringRef svc = CFStringCreateWithCString(NULL, service, kCFStringEncodingUTF8);
    CFStringRef acct = CFStringCreateWithCString(NULL, account, kCFStringEncodingUTF8);
    CFDictionarySetValue(q, kSecClass, cls);
    CFDictionarySetValue(q, kSecAttrService, svc);
    CFDictionarySetValue(q, kSecAttrAccount, acct);
    if (return_data) {
        CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    }
    CFRelease(svc);
    CFRelease(acct);
    return q;
}

static OSStatus add_item(const char *service, const char *account, const char *value)
{
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef svc = CFStringCreateWithCString(NULL, service, kCFStringEncodingUTF8);
    CFStringRef acct = CFStringCreateWithCString(NULL, account, kCFStringEncodingUTF8);
    CFStringRef val = CFStringCreateWithCString(NULL, value, kCFStringEncodingUTF8);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)value, (CFIndex)strlen(value));
    CFDictionarySetValue(d, kSecClass, CFSTR("genp"));
    CFDictionarySetValue(d, kSecAttrService, svc);
    CFDictionarySetValue(d, kSecAttrAccount, acct);
    CFDictionarySetValue(d, kSecValueData, data);
    CFDictionarySetValue(d, kSecAttrLabel, val);
    OSStatus st = SecItemAdd(d, NULL);
    CFRelease(data); CFRelease(val); CFRelease(acct); CFRelease(svc); CFRelease(d);
    return st;
}

static OSStatus copy_item(const char *service, const char *account, char *out, size_t out_size)
{
    CFDictionaryRef q = make_query(service, account, 1);
    CFTypeRef result = NULL;
    OSStatus st = SecItemCopyMatching(q, &result);
    CFRelease(q);
    if (st == errSecSuccess && result != NULL) {
        if (CFGetTypeID(result) == CFDataGetTypeID()) {
            CFIndex len = CFDataGetLength((CFDataRef)result);
            if ((size_t)len >= out_size) len = (CFIndex)out_size - 1;
            memcpy(out, CFDataGetBytePtr((CFDataRef)result), (size_t)len);
            out[len] = '\0';
        } else if (CFGetTypeID(result) == CFStringGetTypeID()) {
            CFStringGetCString((CFStringRef)result, out, (CFIndex)out_size, kCFStringEncodingUTF8);
        } else {
            out[0] = '\0';
        }
        CFRelease(result);
    }
    return st;
}

static OSStatus update_item(const char *service, const char *account, const char *value)
{
    CFDictionaryRef q = make_query(service, account, 0);
    CFMutableDictionaryRef changes = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)value, (CFIndex)strlen(value));
    CFDictionarySetValue(changes, kSecValueData, data);
    OSStatus st = SecItemUpdate(q, changes);
    CFRelease(data); CFRelease(changes); CFRelease(q);
    return st;
}

static OSStatus delete_item(const char *service, const char *account)
{
    CFDictionaryRef q = make_query(service, account, 0);
    OSStatus st = SecItemDelete(q);
    CFRelease(q);
    return st;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 2 && strcmp(argv[1], "persist-read") == 0 && argc >= 5) {
        char buf[256] = "";
        OSStatus st = copy_item(argv[2], argv[3], buf, sizeof(buf));
        printf("child read status=%d value=%s\n", (int)st, buf);
        return (st == errSecSuccess && strcmp(buf, argv[4]) == 0) ? 0 : 1;
    }
    if (argc >= 2 && strcmp(argv[1], "persist-delete") == 0 && argc >= 4) {
        return delete_item(argv[2], argv[3]) == errSecSuccess ? 0 : 1;
    }

    printf("uid=%d euid=%d HOME=%s\n", getuid(), geteuid(), getenv("HOME") ? getenv("HOME") : "(null)");

    /* 1. Default keychain must be the user's login keychain, created by the
       loginkeychain LaunchAgent at container start. */
    SecKeychainRef def = NULL;
    OSStatus st = SecKeychainCopyDefault(&def);
    CHECK(st == errSecSuccess && def != NULL, "SecKeychainCopyDefault succeeds");
    char kcpath[1024] = "";
    UInt32 kclen = sizeof(kcpath);
    if (def) {
        SecKeychainGetPath(def, &kclen, kcpath);
        if (kclen < sizeof(kcpath)) kcpath[kclen] = '\0';
        printf("default keychain path=%s\n", kcpath);
        CHECK(strstr(kcpath, "login.keychain") != NULL, "default keychain is the user login keychain");
        SecKeychainStatus ks = 0;
        if (SecKeychainGetStatus(def, &ks) == errSecSuccess)
            CHECK((ks & kSecUnlockStateStatus) != 0, "login keychain is unlocked");
        CFRelease(def);
    }

    char svc[128], acct[128], v1[128], v2[128];
    snprintf(svc, sizeof(svc), "org.darlinghq.m4test.%d", (int)getpid());
    snprintf(acct, sizeof(acct), "account-%d", (int)getpid());
    snprintf(v1, sizeof(v1), "secret-initial-%d", (int)getpid());
    snprintf(v2, sizeof(v2), "secret-updated-%d", (int)getpid());
    delete_item(svc, acct); /* clean any stale test item */

    st = add_item(svc, acct, v1);
    CHECK(st == errSecSuccess, "SecItemAdd (SecItemAdd_osx) succeeds");
    st = add_item(svc, acct, v1);
    CHECK(st == errSecDuplicateItem, "duplicate SecItemAdd returns errSecDuplicateItem");

    char got[256] = "";
    st = copy_item(svc, acct, got, sizeof(got));
    CHECK(st == errSecSuccess && strcmp(got, v1) == 0, "SecItemCopyMatching returns stored value");

    st = update_item(svc, acct, v2);
    CHECK(st == errSecSuccess, "SecItemUpdate succeeds");
    got[0] = '\0';
    st = copy_item(svc, acct, got, sizeof(got));
    CHECK(st == errSecSuccess && strcmp(got, v2) == 0, "SecItemCopyMatching sees updated value");

    st = delete_item(svc, acct);
    CHECK(st == errSecSuccess, "SecItemDelete succeeds");
    got[0] = '\0';
    st = copy_item(svc, acct, got, sizeof(got));
    CHECK(st == errSecItemNotFound, "deleted item is gone (errSecItemNotFound)");

    /* 2. Cross-process persistence: this process adds, a freshly exec'd child
       reads it, then this process deletes it. */
    char psvc[128], pacct[128], pval[128];
    snprintf(psvc, sizeof(psvc), "org.darlinghq.m4persist.%d", (int)getpid());
    snprintf(pacct, sizeof(pacct), "persist-%d", (int)getpid());
    snprintf(pval, sizeof(pval), "persisted-%d", (int)getpid());
    delete_item(psvc, pacct);
    st = add_item(psvc, pacct, pval);
    CHECK(st == errSecSuccess, "persistence item added in parent");
    pid_t child = fork();
    if (child == 0) {
        execl(argv[0], argv[0], "persist-read", psvc, pacct, pval, (char *)NULL);
        _exit(127);
    }
    int wstatus = 0;
    waitpid(child, &wstatus, 0);
    CHECK(WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 0, "child process reads item persisted by parent");
    st = delete_item(psvc, pacct);
    CHECK(st == errSecSuccess, "cleanup persistence item");

    printf("KEYCHAIN_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
