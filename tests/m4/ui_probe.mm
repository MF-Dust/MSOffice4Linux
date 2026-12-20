#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static FILE *g_file;
static void dump_view(NSView *v, int depth, NSWindow *win)
{
    if (!v || depth > 10) return;
    NSRect wf = [v convertRect:v.bounds toView:nil];
    NSRect sf = [win convertRectToScreen:NSMakeRect(wf.origin.x, wf.origin.y, wf.size.width, wf.size.height)];
    fprintf(g_file, "%*s%s frame=%.1f,%.1f %.1fx%.1f screen=%.1f,%.1f %.1fx%.1f hidden=%d alpha=%.2f",
            depth*2, "", NSStringFromClass([v class]).UTF8String,
            wf.origin.x, wf.origin.y, wf.size.width, wf.size.height,
            sf.origin.x, sf.origin.y, sf.size.width, sf.size.height,
            (int)v.hidden, (double)v.alphaValue);
    if ([v respondsToSelector:@selector(title)]) {
        NSString *t = [(id)v title];
        if (t) fprintf(g_file, " title=\"%s\"", t.UTF8String);
    }
    if ([v respondsToSelector:@selector(stringValue)]) {
        NSString *s = [(id)v stringValue];
        if (s) fprintf(g_file, " string=\"%s\"", s.UTF8String);
    }
    if ([v respondsToSelector:@selector(placeholderString)]) {
        NSString *s = [(id)v placeholderString];
        if (s) fprintf(g_file, " placeholder=\"%s\"", s.UTF8String);
    }
    if ([v respondsToSelector:@selector(toolTip)]) {
        NSString *s = [(id)v toolTip];
        if (s) fprintf(g_file, " tooltip=\"%s\"", s.UTF8String);
    }
    if ([v respondsToSelector:@selector(action)]) {
        SEL a = [(id)v action];
        if (a) fprintf(g_file, " action=%s", sel_getName(a));
    }
    if ([v respondsToSelector:@selector(target)]) {
        id t = [(id)v target];
        if (t) fprintf(g_file, " target=%s", NSStringFromClass([t class]).UTF8String);
    }
    if ([v respondsToSelector:@selector(identifier)]) {
        id ident = [(id)v identifier];
        if (ident) fprintf(g_file, " identifier=%s", [[ident description] UTF8String]);
    }
    if ([v respondsToSelector:@selector(accessibilityLabel)]) {
        NSString *al = [(id)v accessibilityLabel];
        if (al) fprintf(g_file, " axlabel=\"%s\"", al.UTF8String);
    }
    if ([v respondsToSelector:@selector(accessibilityTitle)]) {
        NSString *at = [(id)v accessibilityTitle];
        if (at) fprintf(g_file, " axtitle=\"%s\"", at.UTF8String);
    }
    fprintf(g_file, "\n");
    for (NSView *sv in v.subviews) dump_view(sv, depth+1, win);
}


static void m4_exception_handler(NSException *e)
{
    const char *path = getenv("M4_EXC_OUT");
    if (path && *path) {
        FILE *f = fopen(path, "a");
        if (f) {
            fprintf(f, "EXCEPTION name=%s reason=%s\n", e.name ? e.name.UTF8String : "(null)", e.reason ? e.reason.UTF8String : "(null)");
            fprintf(f, "CALLSTACK %s\n", [[e callStackSymbols] description].UTF8String);
            fflush(f); fclose(f);
        }
    }
}

static void dump_all(void)
{
    if (!g_file) return;
    fprintf(g_file, "=== UI DUMP pid=%d time=%ld ===\n", (int)getpid(), (long)time(NULL));
    NSArray<NSWindow *> *wins = [NSApp windows];
    fprintf(g_file, "windows=%lu\n", (unsigned long)wins.count);
    for (NSWindow *w in wins) {
        NSRect fr = w.frame;
        fprintf(g_file, "WINDOW class=%s title=\"%s\" frame=%.1f,%.1f %.1fx%.1f visible=%d key=%d main=%d sheet=%d controller=%s\n",
                NSStringFromClass([w class]).UTF8String, w.title ? w.title.UTF8String : "",
                fr.origin.x, fr.origin.y, fr.size.width, fr.size.height,
                (int)w.visible, (int)w.isKeyWindow, (int)w.isMainWindow, (int)[w isSheet],
                w.windowController ? NSStringFromClass([w.windowController class]).UTF8String : "(nil)");
        if (w.contentView) dump_view(w.contentView, 1, w);
    }
    fflush(g_file);
}

__attribute__((constructor)) static void ui_probe_init(void)
{
    const char *path = getenv("M4_UI_DUMP");
    if (!path || !*path) return;
    g_file = fopen(path, "a");
    if (!g_file) return;
    const char *d = getenv("M4_UI_DELAY");
    double delay = d ? atof(d) : 10.0;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(delay * NSEC_PER_SEC)), dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        for (int i = 0; i < 8; i++) {
            dispatch_async(dispatch_get_main_queue(), ^{
                NSSetUncaughtExceptionHandler(m4_exception_handler);
                dump_all();
            });
            [NSThread sleepForTimeInterval:2.0];
        }
    });
}
