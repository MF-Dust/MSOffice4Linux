// Minimal freestanding libc declarations for commonlib guest tests.
// Every function below is exported by tests/compat/libSystem.tbd.
#ifndef COMMONLIB_MIN_LIBC_H
#define COMMONLIB_MIN_LIBC_H

typedef unsigned long size_t;
#define NULL ((void *)0)

void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void free(void *ptr);
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int value, size_t n);
int memcmp(const void *a, const void *b, size_t n);
int strcmp(const char *a, const char *b);
int printf(const char *fmt, ...);
int puts(const char *s);
void abort(void);

static unsigned long cl_strlen(const char *s) {
    unsigned long n = 0;
    while (s && s[n]) ++n;
    return n;
}

static int cl_streq(const char *a, const char *b) {
    return a && b && strcmp(a, b) == 0;
}

// Returns 1 if needle occurs inside haystack (NUL-terminated strings).
static int cl_contains(const char *haystack, const char *needle) {
    if (!haystack || !needle) return 0;
    unsigned long nl = cl_strlen(needle);
    if (nl == 0) return 1;
    for (const char *p = haystack; *p; ++p) {
        unsigned long i = 0;
        while (i < nl && p[i] && p[i] == needle[i]) ++i;
        if (i == nl) return 1;
    }
    return 0;
}

// Joins a directory path and a relative name using a guest buffer.
static char *cl_join_path(char *buf, unsigned long cap, const char *dir, const char *rel) {
    unsigned long dl = cl_strlen(dir);
    unsigned long rl = cl_strlen(rel);
    int need_slash = (dl > 0 && dir[dl - 1] != '/') ? 1 : 0;
    if (dl + (unsigned long)need_slash + rl + 1 > cap) return NULL;
    for (unsigned long i = 0; i < dl; ++i) buf[i] = dir[i];
    unsigned long pos = dl;
    if (need_slash) buf[pos++] = '/';
    for (unsigned long i = 0; i < rl; ++i) buf[pos++] = rel[i];
    buf[pos] = '\0';
    return buf;
}

#endif
