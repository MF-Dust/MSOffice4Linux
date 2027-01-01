#pragma once
#include <sys/types.h>
#include <darwin_constants.h>

int open(const char *, int, ...);
int openat(int, const char *, int, ...);
int creat(const char *, mode_t);
int fcntl(int, int, ...);
