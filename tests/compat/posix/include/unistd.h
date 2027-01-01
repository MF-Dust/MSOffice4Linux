#pragma once
#include <sys/types.h>
#include <darwin_constants.h>

ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
ssize_t pread(int, void *, size_t, off_t);
ssize_t pwrite(int, const void *, size_t, off_t);
off_t lseek(int, off_t, int);
int close(int);
int fsync(int);
int ftruncate(int, off_t);
int truncate(const char *, off_t);
int unlink(const char *);
int unlinkat(int, const char *, int);
int rename(const char *, const char *);
int renameat(int, const char *, int, const char *);
int rmdir(const char *);
int link(const char *, const char *);
int symlink(const char *, const char *);
ssize_t readlink(const char *, char *, size_t);
ssize_t readlinkat(int, const char *, char *, size_t);
int chdir(const char *);
int fchdir(int);
char *getcwd(char *, size_t);
char *realpath(const char *, char *);
int access(const char *, int);
int faccessat(int, const char *, int, int);
int dup(int);
int dup2(int, int);
int pipe(int [2]);
int isatty(int);
pid_t getpid(void);
pid_t getppid(void);
uid_t getuid(void);
uid_t geteuid(void);
gid_t getgid(void);
gid_t getegid(void);
int usleep(unsigned int);
unsigned int sleep(unsigned int);
int getentropy(void *, size_t);
int *__error(void);
#define __D10_ERRNO_HACK 1
