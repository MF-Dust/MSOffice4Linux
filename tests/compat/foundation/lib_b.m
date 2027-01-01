#import "fixture_bridge.h"

unsigned long fb_read_len_from_libB(void *s) {
    return [(NSString *)s length];
}

void *fb_append_from_libB(void *s) {
    return [(NSString *)s stringByAppendingString:@"|B-side"];
}

long fb_compare_utf8_from_libB(void *s, const char *cstr) {
    NSString *other = [NSString stringWithUTF8String:cstr];
    return (long)[(NSString *)s compare:other];
}

void *fb_array_item_from_libB(void *arr, unsigned long idx) {
    return [(NSArray *)arr objectAtIndex:idx];
}

void *fb_dict_value_utf8_from_libB(void *d, const char *key) {
    return [(NSDictionary *)d objectForKey:[NSString stringWithUTF8String:key]];
}

void *fb_create_tracking_from_libB(const char *utf8) {
    // Direct cross-library ObjC class reference to TrackingString (defined in libA).
    return [[TrackingString alloc] initWithUTF8String:utf8];
}
