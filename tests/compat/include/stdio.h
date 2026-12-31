// Test-only Darwin declarations for compiling with clang -ffreestanding.
#pragma once
#include <stddef.h>
typedef struct guest_file FILE;
extern FILE *__stdoutp, *__stderrp;
#define stdout __stdoutp
#define stderr __stderrp
#define _IONBF 2
int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int setvbuf(FILE *, char *, int, size_t);
void perror(const char *);
