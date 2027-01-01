#pragma once
#include <sys/types.h>
#include <darwin_constants.h>

struct stat {
    dev_t st_dev;                // 0
    mode_t st_mode;              // 4
    nlink_t st_nlink;            // 6
    uint64_t st_ino;             // 8
    uid_t st_uid;                // 16
    gid_t st_gid;                // 20
    dev_t st_rdev;               // 24
    struct timespec st_atimespec;       // 32
    struct timespec st_mtimespec;       // 48
    struct timespec st_ctimespec;       // 64
    struct timespec st_birthtimespec;   // 80
    off_t st_size;               // 96
    int64_t st_blocks;           // 104
    int32_t st_blksize;          // 112
    uint32_t st_flags;           // 116
    uint32_t st_gen;             // 120
    int32_t st_lspare;           // 124
    int64_t st_qspare[2];        // 128
};

#define S_ISUID 0004000
#define S_ISGID 0002000
#define S_ISVTX 0001000
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)

int stat(const char *, struct stat *);
int lstat(const char *, struct stat *);
int fstat(int, struct stat *);
int fstatat(int, const char *, struct stat *, int);
int chmod(const char *, mode_t);
int fchmod(int, mode_t);
int utimensat(int, const char *, const struct timespec [2], int);
int mkdir(const char *, mode_t);
int mkdirat(int, const char *, mode_t);
mode_t umask(mode_t);

int stat_inode64_symbol(const char *, struct stat *) __asm__("_stat$INODE64");
int lstat_inode64_symbol(const char *, struct stat *) __asm__("_lstat$INODE64");
int fstat_inode64_symbol(int, struct stat *) __asm__("_fstat$INODE64");
int fstatat_inode64_symbol(int, const char *, struct stat *, int) __asm__("_fstatat$INODE64");
