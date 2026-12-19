#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        CHECK(NSClassFromString(@"NSFontCollection") != Nil, "NSFontCollection class is registered");
        CHECK(NSClassFromString(@"NSMutableFontCollection") != Nil, "NSMutableFontCollection class is registered");
        CHECK([NSFontCollectionAllFonts isEqualToString:@"com.apple.AllFonts"], "NSFontCollectionAllFonts value");
        CHECK([NSFontCollectionUser isEqualToString:@"com.apple.UserFonts"], "NSFontCollectionUser value");
        CHECK([NSFontCollectionFavorites isEqualToString:@"com.apple.Favorites"], "NSFontCollectionFavorites value");
        CHECK([NSFontCollectionRecentlyUsed isEqualToString:@"com.apple.Recents"], "NSFontCollectionRecentlyUsed value");
        CHECK([NSFontCollectionDidChangeNotification isEqualToString:@"NSFontCollectionDidChange"], "NSFontCollectionDidChangeNotification value");
        CHECK([NSFontCollectionIncludeDisabledFontsOption isEqualToString:@"NSCTFontCollectionIncludeDisabledFontsOption"], "include-disabled option value");
        CHECK([NSFontCollectionRemoveDuplicatesOption isEqualToString:@"NSCTFontCollectionRemoveDuplicatesOption"], "remove-duplicates option value");
        CHECK([NSFontCollectionDisallowAutoActivationOption isEqualToString:@"NSCTFontCollectionDisallowAutoActivationOption"], "disallow-autoactivation option value");
        CHECK([NSFontCollectionWasShown isEqualToString:@"NSFontCollectionWasShown"], "NSFontCollectionWasShown value");

        NSFontCollection *all = [NSFontCollection fontCollectionWithAllAvailableDescriptors];
        CHECK(all != nil, "fontCollectionWithAllAvailableDescriptors returns a collection");
        NSArray *matching = [all matchingDescriptors];
        CHECK(matching != nil && [matching count] > 0, "matchingDescriptors lists installed fonts");
        printf("INFO matching descriptor count=%lu\n", (unsigned long)[matching count]);
        if ([matching count] > 0)
            CHECK([matching[0] isKindOfClass:NSClassFromString(@"NSFontDescriptor")], "matching descriptors are NSFontDescriptor");
        NSFontCollection *byName = [NSFontCollection fontCollectionWithName:NSFontCollectionAllFonts];
        CHECK(byName != nil, "fontCollectionWithName:AllFonts");
        NSMutableFontCollection *mutableCollection = [all mutableCopy];
        CHECK([mutableCollection isKindOfClass:[NSMutableFontCollection class]], "mutableCopy returns NSMutableFontCollection");
        // The all-available collection has no query descriptors (nil), as on macOS; a collection made
        // from an explicit query exposes that query.
        CHECK([mutableCollection queryDescriptors] == nil, "all-available collection has nil query descriptors");
        NSFontDescriptor *queryDescriptor = [NSFontDescriptor fontDescriptorWithFontAttributes:@{}];
        NSFontCollection *queried = [NSFontCollection fontCollectionWithDescriptors:@[queryDescriptor]];
        CHECK([queried.queryDescriptors count] == 1, "collection made from a query exposes query descriptors");
        NSMutableFontCollection *queriedMutable = [queried mutableCopy];
        CHECK([queriedMutable.queryDescriptors count] == 1, "mutable copy exposes query descriptors");
        NSArray *names = [NSFontCollection allFontCollectionNames];
        CHECK(names != nil && [names containsObject:NSFontCollectionAllFonts], "allFontCollectionNames includes AllFonts");
    }
    printf("NSFONTCOLLECTION_CORETEXT_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
