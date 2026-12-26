#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

typedef struct {
    CFRunLoopRef rl;
    int gotCanAcceptBytes;
    int gotHasBytesAvailable;
    int gotEndEncountered;
    int gotError;
    int wrotePayload;
    char received[64];
    CFIndex receivedLen;
    CFWriteStreamRef writeStream;
} BoundPairRLState;

static void bound_write_cb(CFWriteStreamRef stream, CFStreamEventType type, void *info)
{
    BoundPairRLState *st = (BoundPairRLState *)info;
    if (type == kCFStreamEventCanAcceptBytes) {
        st->gotCanAcceptBytes = 1;
        if (!st->wrotePayload) {
            const char *msg = "async-runloop-ok";
            CFIndex n = CFWriteStreamWrite(stream, (const UInt8 *)msg, (CFIndex)strlen(msg));
            if (n == (CFIndex)strlen(msg)) {
                st->wrotePayload = 1;
                CFWriteStreamUnscheduleFromRunLoop(stream, st->rl, kCFRunLoopDefaultMode);
            }
        }
    } else if (type == kCFStreamEventErrorOccurred) {
        st->gotError = 1;
        CFRunLoopStop(st->rl);
    }
}

static void bound_read_cb(CFReadStreamRef stream, CFStreamEventType type, void *info)
{
    BoundPairRLState *st = (BoundPairRLState *)info;
    if (type == kCFStreamEventHasBytesAvailable) {
        st->gotHasBytesAvailable = 1;
        if (st->receivedLen < (CFIndex)sizeof(st->received) - 1) {
            CFIndex n = CFReadStreamRead(stream, (UInt8 *)st->received + st->receivedLen,
                                         (CFIndex)sizeof(st->received) - 1 - st->receivedLen);
            if (n > 0) {
                st->receivedLen += n;
                st->received[st->receivedLen] = '\0';
            }
        }
        if (st->receivedLen == (CFIndex)strlen("async-runloop-ok") && st->writeStream != NULL) {
            CFWriteStreamClose(st->writeStream);
            CFRelease(st->writeStream);
            st->writeStream = NULL;
        }
    } else if (type == kCFStreamEventEndEncountered) {
        st->gotEndEncountered = 1;
        CFRunLoopStop(st->rl);
    } else if (type == kCFStreamEventErrorOccurred) {
        st->gotError = 1;
        CFRunLoopStop(st->rl);
    }
}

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

    // CFStreamCreateBoundPair async CFRunLoop event delivery (CanAcceptBytes, HasBytesAvailable, EndEncountered).
    {
        CFReadStreamRef rStream = NULL;
        CFWriteStreamRef wStream = NULL;
        CFStreamCreateBoundPair(kCFAllocatorDefault, &rStream, &wStream, 4096);
        CHECK(rStream != NULL && wStream != NULL, "async bound pair created");
        if (rStream != NULL && wStream != NULL) {
            BoundPairRLState st;
            memset(&st, 0, sizeof(st));
            st.rl = CFRunLoopGetCurrent();
            st.writeStream = (CFWriteStreamRef)CFRetain(wStream);

            CFStreamClientContext ctx = { 0, &st, NULL, NULL, NULL };
            Boolean rClientOk = CFReadStreamSetClient(
                rStream,
                kCFStreamEventHasBytesAvailable | kCFStreamEventEndEncountered | kCFStreamEventErrorOccurred,
                bound_read_cb, &ctx);
            Boolean wClientOk = CFWriteStreamSetClient(
                wStream,
                kCFStreamEventCanAcceptBytes | kCFStreamEventErrorOccurred,
                bound_write_cb, &ctx);
            CHECK(rClientOk && wClientOk, "async bound pair clients set");

            CFReadStreamScheduleWithRunLoop(rStream, st.rl, kCFRunLoopDefaultMode);
            CFWriteStreamScheduleWithRunLoop(wStream, st.rl, kCFRunLoopDefaultMode);
            CHECK(CFReadStreamOpen(rStream) && CFWriteStreamOpen(wStream), "async bound pair streams open");

            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 3.0, false);

            CHECK(st.gotCanAcceptBytes == 1, "async bound write stream fired kCFStreamEventCanAcceptBytes");
            CHECK(st.gotHasBytesAvailable == 1, "async bound read stream fired kCFStreamEventHasBytesAvailable");
            CHECK(strcmp(st.received, "async-runloop-ok") == 0, "async bound read stream delivered written bytes");
            CHECK(st.gotEndEncountered == 1, "async bound read stream fired kCFStreamEventEndEncountered on close");
            CHECK(st.gotError == 0, "async bound pair reported no errors");

            CFReadStreamUnscheduleFromRunLoop(rStream, st.rl, kCFRunLoopDefaultMode);
            CFWriteStreamUnscheduleFromRunLoop(wStream, st.rl, kCFRunLoopDefaultMode);
            CFReadStreamSetClient(rStream, kCFStreamEventNone, NULL, NULL);
            CFWriteStreamSetClient(wStream, kCFStreamEventNone, NULL, NULL);
            CFReadStreamClose(rStream);
            if (st.writeStream != NULL) {
                CFWriteStreamClose(st.writeStream);
                CFRelease(st.writeStream);
                st.writeStream = NULL;
            }
            CFRelease(rStream);
            CFRelease(wStream);
        }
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
