#import <AppKit/AppKit.h>
#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_order_idx = 0;
static int g_did_finish_idx = -1;
static int g_open_file_idx = -1;

@interface OrderDelegate : NSObject <NSApplicationDelegate>
@end

@implementation OrderDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    (void)note;
    g_did_finish_idx = ++g_order_idx;
}
- (BOOL)application:(NSApplication *)sender openFile:(NSString *)filename {
    (void)sender;
    (void)filename;
    g_open_file_idx = ++g_order_idx;
    return YES;
}
@end

static int test_host_rw_and_missing_volume_id(void) {
    int fails = 0;
    const char *dir = "/Volumes/SystemRoot/tmp";
    char path[256];
    snprintf(path, sizeof(path), "%s/m10_rw_test_%d.txt", dir, getpid());
    char ro_path[256];
    snprintf(ro_path, sizeof(ro_path), "%s/m10_ro_test_%d.txt", dir, getpid());

    int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    if (fd < 0) {
        fprintf(stderr, "FAIL: cannot create %s (errno=%d)\n", path, errno);
        return 1;
    }
    write(fd, "ok", 2);
    close(fd);

    int rfd = open(ro_path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    if (rfd >= 0) {
        write(rfd, "ro", 2);
        close(rfd);
        chmod(ro_path, 0444);
    }

    struct statfs sfs;
    if (statfs(path, &sfs) != 0 || (sfs.f_flags & MNT_RDONLY) != 0) {
        fprintf(stderr, "FAIL: statfs MNT_RDONLY set on writable host path\n");
        fails++;
    }
    if (access(path, W_OK) != 0) {
        fprintf(stderr, "FAIL: access(W_OK) failed on writable host path\n");
        fails++;
    }
    fd = open(path, O_RDWR | O_NONBLOCK | O_SHLOCK);
    if (fd < 0) {
        fprintf(stderr, "FAIL: open(O_RDWR|O_SHLOCK) failed errno=%d\n", errno);
        fails++;
    } else {
        struct flock fl;
        memset(&fl, 0, sizeof(fl));
        fl.l_type = F_WRLCK;
        fl.l_whence = SEEK_SET;
        if (fcntl(fd, F_GETLK, &fl) != 0 || fl.l_type != F_UNLCK) {
            fprintf(stderr, "FAIL: fcntl(F_GETLK) unexpected l_type=%d\n", fl.l_type);
            fails++;
        }
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            fprintf(stderr, "FAIL: flock(EX|NB) failed errno=%d\n", errno);
            fails++;
        }
        flock(fd, LOCK_UN);
        close(fd);
    }

    NSURL *rwURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
    NSNumber *volRO = nil, *isWritable = nil;
    [rwURL getResourceValue:&volRO forKey:NSURLVolumeIsReadOnlyKey error:nil];
    [rwURL getResourceValue:&isWritable forKey:NSURLIsWritableKey error:nil];
    BOOL fmWritable = [[NSFileManager defaultManager] isWritableFileAtPath:[rwURL path]];
    printf("host_rw: volRO=%d isWritable=%d fmWritable=%d\n", [volRO intValue], [isWritable intValue], (int)fmWritable);
    if (volRO == nil || [volRO boolValue] != NO) { fprintf(stderr, "FAIL: volRO != NO\n"); fails++; }
    if (isWritable == nil || [isWritable boolValue] != YES) { fprintf(stderr, "FAIL: isWritable != YES\n"); fails++; }
    if (!fmWritable) { fprintf(stderr, "FAIL: fmWritable == NO\n"); fails++; }

    // Check NSURLIsWritableKey on 0444 file reports NO
    NSURL *roURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:ro_path]];
    NSNumber *roWritable = nil;
    [roURL getResourceValue:&roWritable forKey:NSURLIsWritableKey error:nil];
    printf("host_ro_0444: NSURLIsWritableKey=%d\n", roWritable ? [roWritable intValue] : -1);
    if (roWritable != nil && [roWritable boolValue] != NO) {
        fprintf(stderr, "FAIL: 0444 file reported NSURLIsWritableKey=YES\n");
        fails++;
    }

    // Regression: CFURLCopyResourcePropertyForKey(missingURL, kCFURLVolumeIdentifierKey)
    // must return FALSE with value=NULL (not TRUE+NULL which triggers CFEqual(NULL) SIGTRAP).
    NSURL *missingURL = [NSURL fileURLWithPath:@"/Volumes/SystemRoot/tmp/m10_definitely_missing_xyz_99999.tmp"];
    CFTypeRef volId = (CFTypeRef)0x1;
    CFErrorRef err = NULL;
    Boolean ok = CFURLCopyResourcePropertyForKey((CFURLRef)missingURL, kCFURLVolumeIdentifierKey, &volId, &err);
    printf("missing_vol_id: ok=%d volId=%p err=%p\n", (int)ok, volId, err);
    if (ok || volId != NULL) {
        fprintf(stderr, "FAIL: missing URL volume id returned ok=%d volId=%p\n", (int)ok, volId);
        fails++;
    }
    if (err) CFRelease(err);

    chmod(ro_path, 0644);
    unlink(path);
    unlink(ro_path);
    return fails;
}

static int test_launch_order(void) {
    // Only test when invoked with a dummy non-switch argument (or re-exec self? We check via NSProcessInfo!)
    int fails = 0;
    NSArray *args = [[NSProcessInfo processInfo] arguments];
    if ([args count] >= 2) {
        [NSApplication sharedApplication];
        OrderDelegate *del = [[[OrderDelegate alloc] init] autorelease];
        [NSApp setDelegate:del];
        [NSApp finishLaunching];
        printf("launch_order: didFinish=%d openFile=%d\n", g_did_finish_idx, g_open_file_idx);
        if (g_did_finish_idx <= 0 || g_open_file_idx <= 0 || g_did_finish_idx >= g_open_file_idx) {
            fprintf(stderr, "FAIL: expected didFinish before openFile (got %d vs %d)\n",
                    g_did_finish_idx, g_open_file_idx);
            fails++;
        }
    }
    return fails;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        int fails = test_host_rw_and_missing_volume_id();
        if (argc < 2) {
            // Re-exec self with a dummy document path argument to verify NSApplication launch ordering
            char cmd[1024];
            snprintf(cmd, sizeof(cmd), "%s /Volumes/SystemRoot/tmp/m10_dummy_arg.pptx", argv[0]);
            int rc = system(cmd);
            if (rc != 0) {
                fprintf(stderr, "FAIL: launch_order child failed rc=%d\n", rc);
                fails++;
            }
        } else {
            fails += test_launch_order();
        }
        printf("fails=%d\n", fails);
        return fails == 0 ? 0 : 1;
    }
}
