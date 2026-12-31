// Uses only documented operations so the same Mach-O can test other runtimes.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

static int check_growth(CFIndex capacity, int shrink, int increase)
{
    const UInt8 initial[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const UInt8 expected[] = {1, 2, 3, 0, 0, 0, 0, 0};
    CFMutableDataRef data = CFDataCreateMutable(NULL, capacity);
    if (!data)
        return 1;
    CFDataAppendBytes(data, initial, 8);
    switch (shrink) {
    case 0: CFDataSetLength(data, 3); break;
    case 1: CFDataDeleteBytes(data, CFRangeMake(3, 5)); break;
    case 2: CFDataReplaceBytes(data, CFRangeMake(2, 6), initial + 2, 1); break;
    }
    int truncated = CFDataGetLength(data) == 3 && !memcmp(CFDataGetBytePtr(data), expected, 3);
    if (increase)
        CFDataIncreaseLength(data, 5);
    else
        CFDataSetLength(data, 8);
    int size = CFDataGetLength(data) == 8;
    int prefix = size && !memcmp(CFDataGetBytePtr(data), expected, 3);
    int zeros = size && !memcmp(CFDataGetBytePtr(data) + 3, expected + 3, 5);
    CFRelease(data);
    if (truncated && prefix && zeros)
        return 0;
    printf("capacity=%ld shrink=%s extend=%s truncated=%d size=%d prefix=%d zeros=%d\n",
           capacity, shrink == 0 ? "set" : shrink == 1 ? "delete" : "replace",
           increase ? "increase" : "set", truncated, size, prefix, zeros);
    return 1;
}

int main(void)
{
    int failures = 0;
    for (int capacity = 0; capacity <= 8; capacity += 8)
        for (int shrink = 0; shrink < 3; ++shrink)
            for (int increase = 0; increase <= 1; ++increase)
                failures += check_growth(capacity, shrink, increase);
    printf("CFDATA_GROWTH failures=%d\n", failures);
    return failures != 0;
}
