#import <Foundation/Foundation.h>
#include <unistd.h>
#include <dispatch/dispatch.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

int main(void)
{
    @autoreleasepool {
        NSString *s = [NSString stringWithFormat:@"hello %d", 42];
        CHECK([s isEqualToString:@"hello 42"], "NSString stringWithFormat");

        NSArray *a = @[@1, @2, @3];
        CHECK(a.count == 3 && [a[1] intValue] == 2, "NSArray literal");

        NSMutableArray *ma = [NSMutableArray array];
        [ma addObject:@"x"];
        [ma addObject:@"y"];
        [ma removeObjectAtIndex:0];
        CHECK(ma.count == 1 && [ma[0] isEqualToString:@"y"], "NSMutableArray");

        NSDictionary *d = @{@"k": @"v", @"n": @7};
        CHECK([d[@"k"] isEqualToString:@"v"] && [d[@"n"] intValue] == 7, "NSDictionary literal");

        NSData *json = [NSJSONSerialization dataWithJSONObject:d options:0 error:NULL];
        id back = json ? [NSJSONSerialization JSONObjectWithData:json options:0 error:NULL] : nil;
        CHECK(back && [back[@"n"] intValue] == 7, "NSJSONSerialization roundtrip");

        NSData *arch = [NSKeyedArchiver archivedDataWithRootObject:a];
        id unarch = arch ? [NSKeyedUnarchiver unarchiveObjectWithData:arch] : nil;
        CHECK([unarch isEqual:a], "NSKeyedArchiver roundtrip");

        NSRegularExpression *re = [NSRegularExpression regularExpressionWithPattern:@"^[a-z]+([0-9]+)$" options:0 error:NULL];
        NSString *str = @"abc123";
        NSTextCheckingResult *m = [re firstMatchInString:str options:0 range:NSMakeRange(0, str.length)];
        CHECK(m && [str substringWithRange:[m rangeAtIndex:1]].intValue == 123, "NSRegularExpression");

        NSDateFormatter *df = [NSDateFormatter new];
        df.dateFormat = @"yyyy-MM-dd";
        NSDate *dt = [df dateFromString:@"2020-01-02"];
        CHECK(dt && [[df stringFromDate:dt] isEqualToString:@"2020-01-02"], "NSDateFormatter");

        NSPredicate *p = [NSPredicate predicateWithFormat:@"SELF > 2"];
        CHECK([[a filteredArrayUsingPredicate:p] count] == 1, "NSPredicate");

        NSFileManager *fm = [NSFileManager defaultManager];
        NSString *tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:@"m0_foundation_test.txt"];
        CHECK([fm createFileAtPath:tmp contents:[@"data" dataUsingEncoding:NSUTF8StringEncoding] attributes:nil],
              "NSFileManager createFile");
        CHECK([[NSString stringWithContentsOfFile:tmp encoding:NSUTF8StringEncoding error:NULL] isEqualToString:@"data"],
              "NSString read file");
        [fm removeItemAtPath:tmp error:NULL];

        NSURL *u = [NSURL URLWithString:@"https://example.com/a?b=c"];
        CHECK([[u host] isEqualToString:@"example.com"] && [[u query] isEqualToString:@"b=c"], "NSURL parsing");

        NSMutableString *ms = [NSMutableString stringWithString:@"abc"];
        [ms appendString:@"def"];
        CHECK([ms isEqualToString:@"abcdef"], "NSMutableString");

        NSNumber *n = @(3.5);
        CHECK([n doubleValue] == 3.5, "NSNumber");

        NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
        [ud setObject:@"v" forKey:@"m0test"];
        [ud synchronize];
        CHECK([[ud stringForKey:@"m0test"] isEqualToString:@"v"], "NSUserDefaults");
        [ud removeObjectForKey:@"m0test"];
        [ud synchronize];

        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        __block BOOL got = NO;
        id tok = [nc addObserverForName:@"M0Test" object:nil queue:nil usingBlock:^(NSNotification *note) {
            (void)note;
            got = YES;
        }];
        [nc postNotificationName:@"M0Test" object:nil];
        [nc removeObserver:tok];
        CHECK(got, "NSNotificationCenter block observer");

        NSBundle *b = [NSBundle mainBundle];
        CHECK(b != nil, "NSBundle mainBundle");

        NSOperationQueue *q = [NSOperationQueue new];
        q.maxConcurrentOperationCount = 1;
        __block int opv = 0;
        [q addOperations:@[[NSBlockOperation blockOperationWithBlock:^{ opv = 7; }]] waitUntilFinished:YES];
        CHECK(opv == 7, "NSOperationQueue/NSBlockOperation");

        __block int gv = 0;
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            gv = 42;
            dispatch_semaphore_signal(sem);
        });
        long waited = dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2 * NSEC_PER_SEC)));
        CHECK(waited == 0 && gv == 42, "libdispatch global queue");

        NSProcessInfo *pi = [NSProcessInfo processInfo];
        CHECK(pi.processIdentifier == getpid(), "NSProcessInfo pid");
    }

    printf("FOUNDATION_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
