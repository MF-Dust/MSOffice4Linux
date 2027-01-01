// Minimal Darwin LP64 types for D10 POSIX guest fixtures.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifndef D10_TIMESPEC_DECLARED
#define D10_TIMESPEC_DECLARED
struct timespec {
    long tv_sec;
    long tv_nsec;
};
#endif

typedef long ssize_t;
typedef long time_t;
typedef int64_t off_t;
typedef uint16_t mode_t;
typedef int32_t dev_t;
typedef uint64_t ino_t;
typedef uint16_t nlink_t;
typedef uint32_t uid_t;
typedef uint32_t gid_t;
typedef int pid_t;
typedef int32_t suseconds_t;
typedef int clockid_t;
