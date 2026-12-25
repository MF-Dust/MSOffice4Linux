#import <CoreText/CoreText.h>
#import <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
int main(void) {
    CTFontRef base = CTFontCreateWithName(CFSTR("Helvetica"), 14.0, NULL);
    if (!base) { printf("base=NULL\n"); return 1; }
    CFStringRef bname = CTFontCopyFamilyName(base);
    char bbuf[128] = {0};
    if (bname) { CFStringGetCString(bname, bbuf, sizeof(bbuf), kCFStringEncodingUTF8); CFRelease(bname); }
    printf("base=%s\n", bbuf);
    CFStringRef sample = CFSTR("中文测试 x²+y²=r²");
    CTFontRef fb = CTFontCreateForString(base, sample, CFRangeMake(0, 4));
    if (fb) {
        CFStringRef fname = CTFontCopyFamilyName(fb);
        char fbuf[128] = {0};
        if (fname) { CFStringGetCString(fname, fbuf, sizeof(fbuf), kCFStringEncodingUTF8); CFRelease(fname); }
        printf("cjk_fallback=%s\n", fbuf);
        CFRelease(fb);
    } else {
        printf("cjk_fallback=NULL\n");
    }
    CFRelease(base);
    return 0;
}
