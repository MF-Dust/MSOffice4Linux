#pragma once
#include <sys/types.h>

struct timeval {
    long tv_sec;
    int tv_usec;
};

int gettimeofday(struct timeval *, void *);
int utimes(const char *, const struct timeval [2]);
