#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    // CFStreamCreateBoundPair: write bytes, read them back, close the write side for EOF.
    CFReadStreamRef readStream = NULL;
    CFWriteStreamRef writeStream = NULL;
    CFStreamCreateBoundPair(kCFAllocatorDefault, &readStream, &writeStream, 4096);
    CHECK(readStream != NULL && writeStream != NULL, "CFStreamCreateBoundPair returns both streams");
    if (readStream != NULL && writeStream != NULL) {
        CHECK(CFReadStreamOpen(readStream), "bound read stream opens");
        CHECK(CFWriteStreamOpen(writeStream), "bound write stream opens");
        const char *message = "bound-pair-hello";
        CFIndex written = CFWriteStreamWrite(writeStream, (const UInt8 *)message, strlen(message));
        CHECK(written == (CFIndex)strlen(message), "bound write stream writes all bytes");
        UInt8 buffer[64] = { 0 };
        CFIndex got = 0;
        while (got < written) {
            CFIndex n = CFReadStreamRead(readStream, buffer + got, sizeof(buffer) - (size_t)got);
            if (n <= 0) break;
            got += n;
        }
        CHECK(got == written && memcmp(buffer, message, strlen(message)) == 0, "bound read stream reads the written bytes");
        CHECK(CFWriteStreamCanAcceptBytes(writeStream), "bound write stream can accept bytes");
        CFWriteStreamClose(writeStream);
        UInt8 eofBuffer[8];
        CFIndex eofRead = CFReadStreamRead(readStream, eofBuffer, sizeof(eofBuffer));
        CHECK(eofRead == 0, "bound read stream sees EOF after write stream closes");
        CFReadStreamClose(readStream);
        CFRelease(readStream);
        CFRelease(writeStream);
    }

    // CFURL volume encryption key.
    CHECK(kCFURLVolumeIsEncryptedKey != NULL && CFEqual(kCFURLVolumeIsEncryptedKey, CFSTR("NSURLVolumeIsEncryptedKey")),
          "kCFURLVolumeIsEncryptedKey value");

    // CFURLCreateBookmarkDataFromAliasRecord: invalid input returns NULL.
    CHECK(CFURLCreateBookmarkDataFromAliasRecord(kCFAllocatorDefault, NULL) == NULL, "alias record NULL input returns NULL");
    UInt8 junk[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    CFDataRef junkData = CFDataCreate(kCFAllocatorDefault, junk, sizeof(junk));
    CHECK(CFURLCreateBookmarkDataFromAliasRecord(kCFAllocatorDefault, junkData) == NULL, "invalid alias record returns NULL");
    CFRelease(junkData);

    // Build a Darling Alias Manager record (6-byte header + 26-byte body + path) for a temporary file.
    const char *path = "/tmp/m2_alias_record_target";
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fputs("alias target\n", f);
        fclose(f);
        uint16_t version = 1, nameLen = 4, volumeLen = 0, pathLen = (uint16_t)strlen(path);
        UInt8 record[6 + 26 + 4 + 256];
        memset(record, 0, sizeof(record));
        size_t total = 6 + 26 + nameLen + volumeLen + pathLen;
        record[4] = (UInt8)(total >> 8);
        record[5] = (UInt8)(total & 0xff);
        memcpy(record + 6, &version, 2);
        memcpy(record + 6 + 20, &nameLen, 2);
        memcpy(record + 6 + 22, &volumeLen, 2);
        memcpy(record + 6 + 24, &pathLen, 2);
        memcpy(record + 6 + 26, "file", nameLen);
        memcpy(record + 6 + 26 + nameLen + volumeLen, path, pathLen);
        CFDataRef aliasData = CFDataCreate(kCFAllocatorDefault, record, (CFIndex)total);
        CFDataRef bookmark = CFURLCreateBookmarkDataFromAliasRecord(kCFAllocatorDefault, aliasData);
        CHECK(bookmark != NULL, "alias record converts to bookmark data");
        if (bookmark != NULL) {
            CFURLRef resolved = CFURLCreateByResolvingBookmarkData(kCFAllocatorDefault, bookmark, 0, NULL, NULL, NULL, NULL);
            CHECK(resolved != NULL, "bookmark resolves to URL");
            if (resolved != NULL) {
                UInt8 resolvedPath[512] = { 0 };
                CHECK(CFURLGetFileSystemRepresentation(resolved, true, resolvedPath, sizeof(resolvedPath)) &&
                      strcmp((const char *)resolvedPath, path) == 0, "resolved URL matches alias target path");
                CFRelease(resolved);
            }
            CFRelease(bookmark);
        }
        CFRelease(aliasData);
        unlink(path);
    }

    printf("CF_BOUNDPAIR_URL_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
