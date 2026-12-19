#include <CoreFoundation/CoreFoundation.h>
#include <CFNetwork/CFHTTPMessage.h>
#include <stdio.h>

int main(void) {
    CFURLRef url = CFURLCreateWithString(kCFAllocatorDefault, CFSTR("http://example.com/"), NULL);
    CFHTTPMessageRef msg = CFHTTPMessageCreateRequest(kCFAllocatorDefault, CFSTR("GET"), url, kCFHTTPVersion1_1);
    CFHTTPMessageSetHeaderFieldValue(msg, CFSTR("X-Existing"), CFSTR("value"));
    CFDictionaryRef hdrs = CFHTTPMessageCopyAllHeaderFields(msg); printf("set existing, count=%ld\n", (long)CFDictionaryGetCount(hdrs)); fflush(stdout); CFRelease(hdrs);
    fflush(stdout);
    CFHTTPMessageSetHeaderFieldValue(msg, CFSTR("X-Missing-Header"), NULL);
    printf("removed missing header with non-empty array\n");
    fflush(stdout);
    CFRelease(msg);
    CFRelease(url);
    return 0;
}
