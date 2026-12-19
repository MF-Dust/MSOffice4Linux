#import <Foundation/Foundation.h>
#import <AddressBook/ABAddressBookC.h>
#import <AddressBook/AddressBook.h>
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        CHECK([kABAddressCityKey isEqualToString:@"City"], "kABAddressCityKey value");
        CHECK([kABAddressStreetKey isEqualToString:@"Street"], "kABAddressStreetKey value");
        CHECK([kABAddressStateKey isEqualToString:@"State"], "kABAddressStateKey value");
        CHECK([kABAddressZIPKey isEqualToString:@"ZIP"], "kABAddressZIPKey value");
        CHECK([kABAddressCountryKey isEqualToString:@"Country"], "kABAddressCountryKey value");
        CHECK([kABAddressHomeLabel isEqualToString:@"_$!<Home>!$_"], "kABAddressHomeLabel value");
        CHECK([kABAddressWorkLabel isEqualToString:@"_$!<Work>!$_"], "kABAddressWorkLabel value");
        CHECK([kABEmailHomeLabel isEqualToString:@"_$!<Home>!$_"], "kABEmailHomeLabel value");
        CHECK([kABEmailWorkLabel isEqualToString:@"_$!<Work>!$_"], "kABEmailWorkLabel value");
        CHECK([kABPhoneHomeLabel isEqualToString:@"_$!<Home>!$_"], "kABPhoneHomeLabel value");
        CHECK([kABPhoneWorkLabel isEqualToString:@"_$!<Work>!$_"], "kABPhoneWorkLabel value");
        CHECK([kABPhoneMobileLabel isEqualToString:@"_$!<Mobile>!$_"], "kABPhoneMobileLabel value");
        CHECK([kABPhoneMainLabel isEqualToString:@"_$!<Main>!$_"], "kABPhoneMainLabel value");
        CHECK([kABPhoneHomeFAXLabel isEqualToString:@"_$!<HomeFAX>!$_"], "kABPhoneHomeFAXLabel value");
        CHECK([kABPhoneWorkFAXLabel isEqualToString:@"_$!<WorkFAX>!$_"], "kABPhoneWorkFAXLabel value");
        CHECK([kABPhonePagerLabel isEqualToString:@"_$!<Pager>!$_"], "kABPhonePagerLabel value");
        CHECK([kABHomePageLabel isEqualToString:@"_$!<HomePage>!$_"], "kABHomePageLabel value");
        CHECK([kABAnniversaryLabel isEqualToString:@"_$!<Anniversary>!$_"], "kABAnniversaryLabel value");
        CHECK([kABSpouseLabel isEqualToString:@"_$!<Spouse>!$_"], "kABSpouseLabel value");
        CHECK([kABNoteProperty isEqualToString:@"Note"], "kABNoteProperty value");
        CHECK([kABRelatedNamesProperty isEqualToString:@"ABRelatedNames"], "kABRelatedNamesProperty value");

        ABAddressBookRef book = ABGetSharedAddressBook();
        CHECK(book != NULL, "ABGetSharedAddressBook");
        CHECK(ABGetMe(book) != NULL, "ABGetMe returns a person");
        CFArrayRef people = ABCopyArrayOfAllPeople(book);
        CHECK(people != NULL && CFGetTypeID(people) == CFArrayGetTypeID(), "ABCopyArrayOfAllPeople returns CFArray");
        if (people) CFRelease(people);
        CFArrayRef groups = ABCopyArrayOfAllGroups(book);
        CHECK(groups != NULL && CFGetTypeID(groups) == CFArrayGetTypeID(), "ABCopyArrayOfAllGroups returns CFArray");
        if (groups) CFRelease(groups);
        CFArrayRef members = ABGroupCopyArrayOfAllMembers(NULL);
        CHECK(members != NULL && CFArrayGetCount(members) == 0, "ABGroupCopyArrayOfAllMembers(NULL) empty array");
        if (members) CFRelease(members);
        CFArrayRef subgroups = ABGroupCopyArrayOfAllSubgroups(NULL);
        CHECK(subgroups != NULL && CFArrayGetCount(subgroups) == 0, "ABGroupCopyArrayOfAllSubgroups(NULL) empty array");
        if (subgroups) CFRelease(subgroups);

        ABPerson *p = [[ABPerson alloc] init];
        [p setValue:@"Alice" forProperty:kABFirstNameProperty];
        CFStringRef v = ABRecordCopyValue((__bridge ABRecordRef)p, (__bridge CFStringRef)kABFirstNameProperty);
        CHECK(v != NULL && CFEqual(v, CFSTR("Alice")), "ABRecordCopyValue copies property");
        if (v) CFRelease(v);

        NSDictionary *address = @{
            kABAddressStreetKey: @"1 Main St",
            kABAddressCityKey: @"Springfield",
            kABAddressStateKey: @"IL",
            kABAddressZIPKey: @"62701",
            kABAddressCountryKey: @"USA",
        };
        CFStringRef formatted = ABCreateFormattedAddressFromDictionary(book, (__bridge CFDictionaryRef)address);
        CHECK(formatted != NULL && CFGetTypeID(formatted) == CFStringGetTypeID(), "ABCreateFormattedAddressFromDictionary type");
        if (formatted) {
            char buf[256];
            CFStringGetCString(formatted, buf, sizeof(buf), kCFStringEncodingUTF8);
            printf("INFO formatted address:\n%s\n", buf);
            CHECK(strstr(buf, "1 Main St") && strstr(buf, "Springfield") && strstr(buf, "62701"),
                  "formatted address includes street/city/zip");
            CFRelease(formatted);
        }
    }
    printf("ADDRESSBOOK_C_API_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
