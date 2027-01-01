// Shared declarations for CFRunLoop guest fixtures (Darwin guest pthread ABI).
#pragma once
#include "darwin_thread.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRunLoop.h>
#include <CoreFoundation/CFNotificationCenter.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

int clock_gettime(int clock_id, struct timespec *tp);

static inline double mono_sec(void) {
    struct timespec ts = {0, 0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

#define T_CHECK(cond, code) do { \
    if (!(cond)) { \
        fprintf(stderr, "CHECK FAIL line %d code %d: %s\n", __LINE__, (int)(code), #cond); \
        return (int)(code); \
    } \
} while (0)

#define CB_FAIL(code) do { cb_failures++; last_cb_fail = (int)(code); fprintf(stderr, "CB_FAIL %d\n", (int)(code)); CFRunLoopStop(CFRunLoopGetCurrent()); } while (0)
