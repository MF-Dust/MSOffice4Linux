#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>

int main(void) {
    /* 1. Tiny heap allocation on a shared page (mirrors WebCore::SharedBuffer::hintMemoryNotNeededSoon). */
    char *guard = (char *)malloc(32);
    char *buf = (char *)malloc(8);
    if (!guard || !buf) {
        fprintf(stderr, "FAIL: malloc\n");
        return 1;
    }
    memcpy(guard, "KEEP_NEIGHBOR_BYTES_INTACT_1234", 32);
    memcpy(buf, "ASYNC_OK", 8);

    if (madvise(buf, 8, MADV_DONTNEED) != 0) {
        perror("FAIL: madvise(heap, 8, MADV_DONTNEED)");
        return 2;
    }
    if (memcmp(buf, "ASYNC_OK", 8) != 0) {
        fprintf(stderr, "FAIL: MADV_DONTNEED destroyed target heap bytes: '%.8s'\n", buf);
        return 3;
    }
    if (memcmp(guard, "KEEP_NEIGHBOR_BYTES_INTACT_1234", 32) != 0) {
        fprintf(stderr, "FAIL: MADV_DONTNEED destroyed neighbor heap bytes\n");
        return 4;
    }
    free(buf);
    free(guard);

    /* 2. Page-aligned anonymous mapping must also preserve contents under macOS MADV_DONTNEED. */
    size_t sz = 4096;
    unsigned char *page = (unsigned char *)mmap(NULL, sz, PROT_READ | PROT_WRITE,
                                                MAP_PRIVATE | MAP_ANON, -1, 0);
    if (page == MAP_FAILED) {
        perror("FAIL: mmap");
        return 5;
    }
    memset(page, 0xA5, sz);
    if (madvise(page, sz, MADV_DONTNEED) != 0) {
        perror("FAIL: madvise(page, 4096, MADV_DONTNEED)");
        munmap(page, sz);
        return 6;
    }
    for (size_t i = 0; i < sz; i++) {
        if (page[i] != 0xA5) {
            fprintf(stderr, "FAIL: MADV_DONTNEED zeroed byte at offset %zu (got 0x%02x)\n", i, page[i]);
            munmap(page, sz);
            return 7;
        }
    }
    munmap(page, sz);

    /* 3. Zero-length hint must succeed as a no-op. */
    if (madvise(NULL, 0, MADV_DONTNEED) != 0) {
        perror("FAIL: madvise(NULL, 0, MADV_DONTNEED)");
        return 8;
    }

    printf("PASS: madvise_dontneed_test\n");
    return 0;
}
