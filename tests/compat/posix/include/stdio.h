#pragma once
#include <stddef.h>

typedef struct guest_test_file FILE;
extern FILE *__stdoutp;
extern FILE *__stderrp;
#define stdout __stdoutp
#define stderr __stderrp
#define EOF (-1)

int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int puts(const char *);
void perror(const char *);

FILE *fopen(const char *, const char *);
int fclose(FILE *);
int fflush(FILE *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
char *fgets(char *, int, FILE *);
int fputs(const char *, FILE *);
int fgetc(FILE *);
int fputc(int, FILE *);
int feof(FILE *);
int ferror(FILE *);
void clearerr(FILE *);
int fseek(FILE *, long, int);
long ftell(FILE *);
void rewind(FILE *);
int fileno(FILE *);
FILE *fdopen(int, const char *);
int snprintf(char *, size_t, const char *, ...);
