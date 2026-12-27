// Compare Apple event file URL and bookmark coercions at two API levels.
// https://developer.apple.com/documentation/coreservices/typefileurl
// https://developer.apple.com/documentation/foundation/nsappleeventdescriptor
#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__arm64__)
static const char *arch = "arm64";
#elif defined(__x86_64__)
static const char *arch = "x86_64";
#else
static const char *arch = "other";
#endif

static const char *typeName(DescType type)
{
    switch (type) {
        case typeFileURL:      return "furl";
        case typeBookmarkData: return "bmrk";
        case typeUTF8Text:     return "utf8";
        case typeUnicodeText:  return "utxt";
        default:               return "unknown";
    }
}

// Preserve the distinction between a URL, a POSIX path, nil and an empty string.
static NSString *value(NSString *text, NSURL *file)
{
    if (!text)
        return @"nil";
    if ([text isEqualToString:file.absoluteString])
        return @"URL";
    if ([text isEqualToString:file.path])
        return @"PATH";
    return [NSString stringWithFormat:@"other(%lu)=%@", (unsigned long)text.length, text];
}

// Read the result bytes directly. Calling stringValue here would ask Foundation
// for a second conversion, including for results returned by AECoerceDesc.
static NSString *decode(NSAppleEventDescriptor *result, DescType target)
{
    if (result.descriptorType != target)
        return nil;
    NSData *data = result.data;
    if (!data)
        return nil;
    if (target == typeFileURL)
        return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (data.length % sizeof(unichar))
        return nil;
    return [NSString stringWithCharacters:data.bytes length:data.length / sizeof(unichar)];
}

static BOOL compare(NSURL *file, DescType source, NSData *data, DescType target)
{
    NSAppleEventDescriptor *item = [NSAppleEventDescriptor descriptorWithDescriptorType:source data:data];
    if (item.descriptorType != source || !item.aeDesc || ![item.data isEqualToData:data]) {
        fprintf(stderr, "Could not preserve %s input bytes\n", typeName(source));
        return NO;
    }

    NSString *direct = target == typeUnicodeText ? item.stringValue : nil;
    NSAppleEventDescriptor *ns = [item coerceToDescriptorType:target];
    AEDesc result;
    OSErr status = AECoerceDesc(item.aeDesc, target, &result);
    NSAppleEventDescriptor *ae = nil;
    if (status == noErr)
        ae = [[NSAppleEventDescriptor alloc] initWithAEDescNoCopy:&result];

    NSString *nsText = decode(ns, target);
    NSString *aeText = decode(ae, target);
    printf("%s -> %s  stringValue=%s  coerceToDescriptorType=%s  AECoerceDesc=%d value=%s\n",
           typeName(source), typeName(target),
           target == typeUnicodeText ? value(direct, file).UTF8String : "-",
           ns && !nsText ? "invalid" : value(nsText, file).UTF8String, (int)status,
           status == noErr && !aeText ? "invalid" : value(aeText, file).UTF8String);
    if ((ns && !nsText) || (status == noErr && !aeText))
        return NO;

    // Only the controls have known results. Record file-to-text outcomes
    // independently until there is a native macOS baseline for these inputs.
    if (source == typeUTF8Text && ![direct isEqualToString:file.absoluteString])
        return NO;
    if (source == typeUTF8Text || target == typeFileURL)
        return [nsText isEqualToString:file.absoluteString] && [aeText isEqualToString:file.absoluteString];
    return YES;
}

static BOOL runComparisons(NSURL *file)
{
    NSError *error = nil;
    if (![@"test" writeToURL:file atomically:NO encoding:NSUTF8StringEncoding error:&error]) {
        fprintf(stderr, "Cannot create fixture (%s)\n", error.description.UTF8String ?: "unknown error");
        return NO;
    }
    NSURL *parsed = [NSURL URLWithString:file.absoluteString];
    if (!parsed.isFileURL || ![parsed.path isEqualToString:file.path] || parsed.fragment) {
        fprintf(stderr, "File URL did not preserve the fixture path\n");
        return NO;
    }
    NSData *url = [file.absoluteString dataUsingEncoding:NSUTF8StringEncoding];
    NSData *bookmark = [file bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil
                                      relativeToURL:nil error:&error];
    if (!url.length || !bookmark.length) {
        fprintf(stderr, "Missing file URL or bookmark (%s)\n", error.description.UTF8String ?: "unknown error");
        return NO;
    }
    printf("PATH=%s\nURL=%s\n", file.path.UTF8String, file.absoluteString.UTF8String);
    BOOL ok = compare(file, typeFileURL, url, typeUnicodeText);
    ok &= compare(file, typeBookmarkData, bookmark, typeUnicodeText);
    ok &= compare(file, typeUTF8Text, url, typeUnicodeText);
    ok &= compare(file, typeBookmarkData, bookmark, typeFileURL);
    return ok;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        BOOL appKit = argc == 2 && strcmp(argv[1], "--appkit") == 0;
        if (argc != 1 && !appKit) {
            fprintf(stderr, "usage: %s [--appkit]\n", argv[0]);
            return 2;
        }
        if (appKit)
            [NSApplication sharedApplication];
        printf("OS=%s arch=%s sharedApplication=%d\n",
               [NSProcessInfo processInfo].operatingSystemVersionString.UTF8String ?: "unknown", arch, appKit);
        char directory[] = "/private/tmp/ae-file.XXXXXX";
        if (!mkdtemp(directory)) {
            perror("mkdtemp");
            return 1;
        }
        NSString *dir = [NSString stringWithUTF8String:directory];
        NSURL *file = [NSURL fileURLWithPath:[dir stringByAppendingPathComponent:@"文档 #2.txt"]];
        BOOL ok = runComparisons(file);
        if (![[NSFileManager defaultManager] removeItemAtPath:dir error:NULL]) {
            fprintf(stderr, "Cannot remove fixture directory %s\n", directory);
            ok = NO;
        }
        puts(ok ? "AE_FILE_COERCION_TEST_OK" : "AE_FILE_COERCION_TEST_FAIL");
        return ok ? 0 : 1;
    }
}
