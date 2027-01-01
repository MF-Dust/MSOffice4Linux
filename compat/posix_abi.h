// D10 libSystem / POSIX ABI adapters: Darwin LP64 layouts and error codes.
// Pure C++ header: all symbols live in namespace guest_posix with wrap_ names
// so including it never collides with global struct stat / FILE tags.
#pragma once

#include <cstddef>
#include <cstdint>

namespace guest_posix {

// Darwin LP64: time_t = long (8B), off_t = int64_t, dev_t = int32_t,
// mode_t = uint16_t, nlink_t = uint16_t, suseconds_t = int32_t.
struct GuestTimespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

struct GuestTimeval {
    int64_t tv_sec;
    int32_t tv_usec;
};

// SDK sys/stat.h __DARWIN_STRUCT_STAT64 (sizeof == 144).
struct GuestStat {
    int32_t st_dev;             // 0
    uint16_t st_mode;           // 4
    uint16_t st_nlink;          // 6
    uint64_t st_ino;            // 8
    uint32_t st_uid;            // 16
    uint32_t st_gid;            // 20
    int32_t st_rdev;            // 24 (4B implicit pad at 28)
    GuestTimespec st_atimespec; // 32
    GuestTimespec st_mtimespec; // 48
    GuestTimespec st_ctimespec; // 64
    GuestTimespec st_birthtimespec; // 80
    int64_t st_size;            // 96
    int64_t st_blocks;          // 104
    int32_t st_blksize;         // 112
    uint32_t st_flags;          // 116
    uint32_t st_gen;            // 120
    int32_t st_lspare;          // 124
    int64_t st_qspare[2];       // 128
};

static_assert(sizeof(GuestTimespec) == 16, "Darwin timespec size");
static_assert(sizeof(GuestTimeval) == 16, "Darwin timeval size");
static_assert(offsetof(GuestTimeval, tv_usec) == 8, "Darwin timeval tv_usec offset");
static_assert(sizeof(GuestStat) == 144, "Darwin stat size");
static_assert(offsetof(GuestStat, st_dev) == 0, "st_dev");
static_assert(offsetof(GuestStat, st_mode) == 4, "st_mode");
static_assert(offsetof(GuestStat, st_nlink) == 6, "st_nlink");
static_assert(offsetof(GuestStat, st_ino) == 8, "st_ino");
static_assert(offsetof(GuestStat, st_uid) == 16, "st_uid");
static_assert(offsetof(GuestStat, st_gid) == 20, "st_gid");
static_assert(offsetof(GuestStat, st_rdev) == 24, "st_rdev");
static_assert(offsetof(GuestStat, st_atimespec) == 32, "st_atimespec");
static_assert(offsetof(GuestStat, st_mtimespec) == 48, "st_mtimespec");
static_assert(offsetof(GuestStat, st_ctimespec) == 64, "st_ctimespec");
static_assert(offsetof(GuestStat, st_birthtimespec) == 80, "st_birthtimespec");
static_assert(offsetof(GuestStat, st_size) == 96, "st_size");
static_assert(offsetof(GuestStat, st_blocks) == 104, "st_blocks");
static_assert(offsetof(GuestStat, st_blksize) == 112, "st_blksize");
static_assert(offsetof(GuestStat, st_flags) == 116, "st_flags");
static_assert(offsetof(GuestStat, st_gen) == 120, "st_gen");
static_assert(offsetof(GuestStat, st_lspare) == 124, "st_lspare");
static_assert(offsetof(GuestStat, st_qspare) == 128, "st_qspare");

// SDK sys/dirent.h __DARWIN_STRUCT_DIRENTRY (64-bit ino).
struct GuestDirent {
    uint64_t d_ino;             // 0
    uint64_t d_seekoff;         // 8
    uint16_t d_reclen;          // 16
    uint16_t d_namlen;          // 18
    uint8_t d_type;             // 20
    char d_name[1024];          // 21 (3B tail padding -> 1048)
};
static_assert(sizeof(GuestDirent) == 1048, "Darwin dirent size");
static_assert(offsetof(GuestDirent, d_seekoff) == 8, "d_seekoff");
static_assert(offsetof(GuestDirent, d_reclen) == 16, "d_reclen");
static_assert(offsetof(GuestDirent, d_namlen) == 18, "d_namlen");
static_assert(offsetof(GuestDirent, d_type) == 20, "d_type");
static_assert(offsetof(GuestDirent, d_name) == 21, "d_name");

// SDK time.h struct tm (sizeof == 56 on Darwin LP64).
struct GuestTm {
    int tm_sec;      // 0
    int tm_min;      // 4
    int tm_hour;     // 8
    int tm_mday;     // 12
    int tm_mon;      // 16
    int tm_year;     // 20
    int tm_wday;     // 24
    int tm_yday;     // 28
    int tm_isdst;    // 32
    int64_t tm_gmtoff; // 40 (4B pad at 36)
    char *tm_zone;   // 48
};
static_assert(sizeof(GuestTm) == 56, "Darwin tm size");
static_assert(offsetof(GuestTm, tm_gmtoff) == 40, "tm_gmtoff");
static_assert(offsetof(GuestTm, tm_zone) == 48, "tm_zone");

struct GuestDir;

// errno
int *wrap___error();
const char *wrap_strerror(int darwin_err);
int wrap_strerror_r(int errnum, char *buf, std::size_t buflen);
void wrap_perror(const char *prefix);

// File descriptors and paths
int wrap_open(const char *path, int flags, ...);
int wrap_openat(int dirfd, const char *path, int flags, ...);
int wrap_creat(const char *path, uint32_t mode);
int wrap_close(int fd);
long wrap_read(int fd, void *buf, std::size_t count);   // ssize_t (64-bit)
long wrap_write(int fd, const void *buf, std::size_t count);
long wrap_pread(int fd, void *buf, std::size_t count, int64_t offset);
long wrap_pwrite(int fd, const void *buf, std::size_t count, int64_t offset);
int64_t wrap_lseek(int fd, int64_t offset, int whence);
int wrap_fsync(int fd);
int wrap_ftruncate(int fd, int64_t length);
int wrap_truncate(const char *path, int64_t length);
int wrap_unlink(const char *path);
int wrap_unlinkat(int dirfd, const char *path, int flags);
int wrap_rename(const char *oldpath, const char *newpath);
int wrap_renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath);
int wrap_mkdir(const char *path, uint32_t mode);
int wrap_mkdirat(int dirfd, const char *path, uint32_t mode);
int wrap_rmdir(const char *path);
int wrap_link(const char *oldpath, const char *newpath);
int wrap_symlink(const char *target, const char *linkpath);
long wrap_readlink(const char *path, char *buf, std::size_t bufsize);
long wrap_readlinkat(int dirfd, const char *path, char *buf, std::size_t bufsize);
char *wrap_realpath(const char *path, char *resolved);
char *wrap_getcwd(char *buf, std::size_t size);
int wrap_chdir(const char *path);
int wrap_fchdir(int fd);
int wrap_access(const char *path, int mode);
int wrap_faccessat(int dirfd, const char *path, int mode, int flags);
int wrap_chmod(const char *path, uint32_t mode);
int wrap_fchmod(int fd, uint32_t mode);
int wrap_stat(const char *path, GuestStat *out);
int wrap_fstat(int fd, GuestStat *out);
int wrap_lstat(const char *path, GuestStat *out);
int wrap_fstatat(int dirfd, const char *path, GuestStat *out, int flags);
int wrap_dup(int fd);
int wrap_dup2(int oldfd, int newfd);
int wrap_pipe(int fds[2]);
int wrap_fcntl(int fd, int cmd, ...);
int wrap_isatty(int fd);
int wrap_getpid();
int wrap_getppid();
uint32_t wrap_getuid();
uint32_t wrap_geteuid();
uint32_t wrap_getgid();
uint32_t wrap_getegid();
uint16_t wrap_umask(uint32_t mask);

// Opaque stdio handles: host FILE* passed opaquely as void* (no Darwin FILE layout).
void *wrap_fopen(const char *path, const char *mode);
int wrap_fclose(void *stream);
int wrap_fflush(void *stream);
std::size_t wrap_fread(void *ptr, std::size_t size, std::size_t nmemb, void *stream);
std::size_t wrap_fwrite(const void *ptr, std::size_t size, std::size_t nmemb, void *stream);
char *wrap_fgets(char *s, int size, void *stream);
int wrap_fputs(const char *s, void *stream);
int wrap_fgetc(void *stream);
int wrap_fputc(int c, void *stream);
int wrap_feof(void *stream);
int wrap_ferror(void *stream);
void wrap_clearerr(void *stream);
int wrap_fseek(void *stream, long offset, int whence);
long wrap_ftell(void *stream);
void wrap_rewind(void *stream);
int wrap_fileno(void *stream);
void *wrap_fdopen(int fd, const char *mode);
int wrap_snprintf(char *buf, std::size_t n, const char *fmt, ...);

// Directories
GuestDir *wrap_opendir(const char *path);
GuestDir *wrap_fdopendir(int fd);
GuestDirent *wrap_readdir(GuestDir *dir);
int wrap_closedir(GuestDir *dir);
void wrap_rewinddir(GuestDir *dir);

// Time
int64_t wrap_time(int64_t *tloc);
int wrap_gettimeofday(GuestTimeval *tv, void *tz);
int wrap_clock_gettime(int clock_id, GuestTimespec *tp);
int wrap_clock_getres(int clock_id, GuestTimespec *tp);
int wrap_nanosleep(const GuestTimespec *req, GuestTimespec *rem);
int wrap_usleep(uint32_t usec);
uint32_t wrap_sleep(uint32_t seconds);
int wrap_utimes(const char *path, const GuestTimeval *times);
int wrap_utimensat(int dirfd, const char *path, const GuestTimespec *times, int flags);
GuestTm *wrap_localtime_r(const int64_t *timep, GuestTm *result);
GuestTm *wrap_gmtime_r(const int64_t *timep, GuestTm *result);
void wrap_tzset();
int64_t wrap_mktime(GuestTm *tm);
int64_t wrap_timegm(GuestTm *tm);
double wrap_difftime(int64_t time1, int64_t time0);
std::size_t wrap_strftime(char *s, std::size_t max, const char *fmt, const GuestTm *tm);

// Memory and strings
void *wrap_realloc(void *ptr, std::size_t size);
int wrap_posix_memalign(void **memptr, std::size_t alignment, std::size_t size);
void *wrap_memmove(void *dst, const void *src, std::size_t n);
void *wrap_memchr(const void *s, int c, std::size_t n);
char *wrap_strcpy(char *dst, const char *src);
char *wrap_strncpy(char *dst, const char *src, std::size_t n);
char *wrap_strcat(char *dst, const char *src);
char *wrap_strncat(char *dst, const char *src, std::size_t n);
int wrap_strncmp(const char *a, const char *b, std::size_t n);
int wrap_strcasecmp(const char *a, const char *b);
int wrap_strncasecmp(const char *a, const char *b, std::size_t n);
char *wrap_strchr(const char *s, int c);
char *wrap_strrchr(const char *s, int c);
char *wrap_strstr(const char *haystack, const char *needle);
std::size_t wrap_strspn(const char *s, const char *accept);
std::size_t wrap_strcspn(const char *s, const char *reject);
char *wrap_strpbrk(const char *s, const char *accept);
char *wrap_strtok(char *str, const char *delim);
char *wrap_strtok_r(char *str, const char *delim, char **saveptr);
char *wrap_strdup(const char *s);
char *wrap_strndup(const char *s, std::size_t n);
std::size_t wrap_strlen(const char *s);
std::size_t wrap_strnlen(const char *s, std::size_t max);

// Environment, sorting, conversions, randomness
char *wrap_getenv(const char *name);
int wrap_setenv(const char *name, const char *value, int overwrite);
int wrap_unsetenv(const char *name);
int wrap_putenv(char *string);
void wrap_qsort(void *base, std::size_t nmemb, std::size_t size,
                int (*compar)(const void *, const void *));
void *wrap_bsearch(const void *key, const void *base, std::size_t nmemb, std::size_t size,
                   int (*compar)(const void *, const void *));
int wrap_abs(int x);
long wrap_labs(long x);
long long wrap_llabs(long long x);
long wrap_strtol(const char *nptr, char **endptr, int base);
long long wrap_strtoll(const char *nptr, char **endptr, int base);
unsigned long wrap_strtoul(const char *nptr, char **endptr, int base);
unsigned long long wrap_strtoull(const char *nptr, char **endptr, int base);
double wrap_strtod(const char *nptr, char **endptr);
uint32_t wrap_arc4random();
void wrap_arc4random_buf(void *buf, std::size_t n);
uint32_t wrap_arc4random_uniform(uint32_t upper_bound);
int wrap_getentropy(void *buffer, std::size_t length);

} // namespace guest_posix
