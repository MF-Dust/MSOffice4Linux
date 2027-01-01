#pragma once
#include <sys/types.h>
#include <darwin_constants.h>

#define MAP_FAILED ((void *)-1)
void *mmap(void *, size_t, int, int, int, off_t);
int munmap(void *, size_t);
