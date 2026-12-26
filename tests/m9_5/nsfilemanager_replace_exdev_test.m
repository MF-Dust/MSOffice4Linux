#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

int main(void) {
    @autoreleasepool {
        NSFileManager *fm = [NSFileManager defaultManager];
        NSString *src = [NSString stringWithFormat:@"/private/tmp/m95_exdev_src_%d.txt", getpid()];
        const char *envDst = getenv("M95_EXDEV_DST_DIR");
        NSString *dstDir = (envDst && envDst[0] != '\0')
            ? [NSString stringWithUTF8String:envDst]
            : @"/Volumes/SystemRoot/tmp";
        if (![fm fileExistsAtPath:dstDir]) {
            dstDir = @"/private/tmp";
        }
        NSString *dst = [dstDir stringByAppendingPathComponent:
            [NSString stringWithFormat:@"m95_exdev_dst_%d.txt", getpid()]];
        NSString *freshDst = [dstDir stringByAppendingPathComponent:
            [NSString stringWithFormat:@"m95_exdev_new_%d.txt", getpid()]];

        [fm removeItemAtPath:src error:nil];
        [fm removeItemAtPath:dst error:nil];
        [fm removeItemAtPath:freshDst error:nil];

        // 1. Replace existing item across volumes (/private/tmp -> /Volumes/SystemRoot).
        CHECK([@"OLD_DATA" writeToFile:dst atomically:NO encoding:NSUTF8StringEncoding error:nil],
              "write original destination file");
        CHECK([@"NEW_中文_DATA" writeToFile:src atomically:NO encoding:NSUTF8StringEncoding error:nil],
              "write replacement source file");
        NSURL *res = nil;
        NSError *err = nil;
        BOOL ok = [fm replaceItemAtURL:[NSURL fileURLWithPath:dst]
                         withItemAtURL:[NSURL fileURLWithPath:src]
                        backupItemName:nil
                               options:0
                      resultingItemURL:&res
                                 error:&err];
        CHECK(ok && err == nil, "replaceItemAtURL succeeds across volumes");
        NSString *got = [NSString stringWithContentsOfFile:dst encoding:NSUTF8StringEncoding error:nil];
        CHECK([got isEqualToString:@"NEW_中文_DATA"], "destination contains updated UTF-8 payload");
        CHECK(![fm fileExistsAtPath:src], "replacement temp file removed after replace");

        // 2. Replace non-existent destination across volumes.
        CHECK([@"FRESH_DATA" writeToFile:src atomically:NO encoding:NSUTF8StringEncoding error:nil],
              "write source for non-existent target");
        ok = [fm replaceItemAtURL:[NSURL fileURLWithPath:freshDst]
                    withItemAtURL:[NSURL fileURLWithPath:src]
                   backupItemName:nil
                          options:0
                 resultingItemURL:&res
                            error:&err];
        CHECK(ok && err == nil, "replaceItemAtURL succeeds when original does not exist");
        got = [NSString stringWithContentsOfFile:freshDst encoding:NSUTF8StringEncoding error:nil];
        CHECK([got isEqualToString:@"FRESH_DATA"], "new destination contains payload");

        // 3. Missing replacement must preserve original content and fail cleanly.
        NSError *missErr = nil;
        ok = [fm replaceItemAtURL:[NSURL fileURLWithPath:dst]
                    withItemAtURL:[NSURL fileURLWithPath:src]
                   backupItemName:nil
                          options:0
                 resultingItemURL:&res
                            error:&missErr];
        CHECK(!ok && missErr != nil, "missing replacement returns NO with NSError");
        got = [NSString stringWithContentsOfFile:dst encoding:NSUTF8StringEncoding error:nil];
        CHECK([got isEqualToString:@"NEW_中文_DATA"], "original preserved on missing replacement");

        [fm removeItemAtPath:dst error:nil];
        [fm removeItemAtPath:freshDst error:nil];

        if (g_fails != 0) {
            fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
            return 1;
        }
        printf("ALL M9.5 NSFileManager EXDEV CHECKS PASSED\n");
        return 0;
    }
}
