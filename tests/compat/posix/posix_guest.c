// D10 libSystem / POSIX end-to-end guest fixture.
// Compiled with clang -target x86_64-apple-macos10.15 using Darwin test headers.
// All file side effects happen strictly under argv[1] (an isolated mktemp tree).
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

_Static_assert(sizeof(struct stat) == 144, "Darwin struct stat must be 144 bytes");
_Static_assert(offsetof(struct stat, st_ino) == 8, "st_ino offset");
_Static_assert(offsetof(struct stat, st_birthtimespec) == 80, "st_birthtimespec offset");
_Static_assert(offsetof(struct stat, st_size) == 96, "st_size offset");
_Static_assert(offsetof(struct stat, st_qspare) == 128, "st_qspare offset");
_Static_assert(sizeof(struct dirent) == 1048, "Darwin struct dirent must be 1048 bytes");
_Static_assert(offsetof(struct dirent, d_name) == 21, "d_name offset");
_Static_assert(sizeof(struct timeval) == 16, "Darwin timeval size");
_Static_assert(offsetof(struct timeval, tv_usec) == 8, "tv_usec offset");
_Static_assert(sizeof(struct tm) == 56, "Darwin tm size");
_Static_assert(offsetof(struct tm, tm_gmtoff) == 40, "tm_gmtoff offset");

#define CHECK(c)                                                                                 \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            fprintf(stderr, "check failed at line %d: %s (errno=%d)\n", __LINE__, #c, errno);    \
            return -1;                                                                           \
        }                                                                                        \
    } while (0)

static void make_path(char *out, size_t cap, const char *a, const char *b) {
    snprintf(out, cap, "%s/%s", a, b);
}

static int write_all(int fd, const char *data, size_t n) {
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, data + off, n - off);
        if (w <= 0)
            return -1;
        off += (size_t)w;
    }
    return 0;
}

static int read_all(int fd, char *buf, size_t n) {
    size_t off = 0;
    while (off < n) {
        ssize_t r = read(fd, buf + off, n - off);
        if (r <= 0)
            return -1;
        off += (size_t)r;
    }
    return 0;
}

static int read_small_file(const char *path, char *buf, size_t cap, size_t *out_len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t total = 0;
    while (total < (ssize_t)cap - 1) {
        ssize_t r = read(fd, buf + total, 3); // small short reads
        if (r < 0) {
            close(fd);
            return -1;
        }
        if (r == 0)
            break;
        total += r;
    }
    close(fd);
    buf[total] = '\0';
    if (out_len)
        *out_len = (size_t)total;
    return 0;
}

static int make_file_with_content(const char *path, const char *data) {
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    size_t n = strlen(data);
    int ok = write_all(fd, data, n) == 0 ? 0 : -1;
    if (close(fd) != 0)
        ok = -1;
    return ok;
}

// 1. open flags positive/negative cases: core 0x200 O_CREAT must NOT truncate.
static int test_open_flags(const char *root) {
    char p[1024];
    make_path(p, sizeof(p), root, "flags_keep.txt");
    int fd = open(p, O_CREAT | O_RDWR, 0644);
    CHECK(fd >= 0);
    CHECK(write_all(fd, "KEEPME", 6) == 0);
    CHECK(close(fd) == 0);

    fd = open(p, O_CREAT | O_RDWR, 0644); // no O_TRUNC
    CHECK(fd >= 0);
    char buf[32] = {0};
    CHECK(read(fd, buf, 6) == 6);
    CHECK(strcmp(buf, "KEEPME") == 0);
    CHECK(close(fd) == 0);

    fd = open(p, O_WRONLY | O_APPEND, 0644);
    CHECK(fd >= 0);
    CHECK(write(fd, "+APP", 4) == 4);
    CHECK(close(fd) == 0);
    size_t len = 0;
    CHECK(read_small_file(p, buf, sizeof(buf), &len) == 0);
    CHECK(len == 10 && strcmp(buf, "KEEPME+APP") == 0);

    errno = 0;
    fd = open(p, O_CREAT | O_EXCL | O_WRONLY, 0644);
    CHECK(fd == -1 && errno == EEXIST && errno == 17);
    CHECK(read_small_file(p, buf, sizeof(buf), &len) == 0);
    CHECK(len == 10 && strcmp(buf, "KEEPME+APP") == 0);

    fd = open(p, O_WRONLY | O_TRUNC);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
    struct stat st;
    CHECK(stat(p, &st) == 0 && st.st_size == 0);

    fd = open(p, O_RDWR | O_NONBLOCK);
    CHECK(fd >= 0 && close(fd) == 0);

    CHECK(open(p, O_RDONLY | O_NOFOLLOW_ANY) == -1 && errno == EINVAL);
    CHECK(open(p, O_RDONLY | 0x40000000) == -1 && errno == EINVAL); // O_EXEC unsupported
    CHECK(open(p, 3) == -1 && errno == EINVAL);

    mode_t old_mask = umask(0077);
    char up[1024];
    make_path(up, sizeof(up), root, "umask_test.txt");
    int ufd = open(up, O_CREAT | O_WRONLY, 0666);
    CHECK(ufd >= 0);
    CHECK(close(ufd) == 0);
    CHECK(umask(old_mask) == 0077);
    CHECK(stat(up, &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK(unlink(p) == 0 && unlink(up) == 0);
    return 0;
}

// 2. Unicode CJK + spaces paths, chdir/getcwd/fchdir.
static int test_unicode_paths(const char *root) {
    char d1[1024], d2[1024], f1[1024], f2[1024];
    make_path(d1, sizeof(d1), root, "目录 with space");
    make_path(d2, sizeof(d2), d1, "子目录 中文");
    make_path(f1, sizeof(f1), d2, "甲 文件.txt");
    make_path(f2, sizeof(f2), d2, "乙 文件.txt");
    CHECK(mkdir(d1, 0755) == 0);
    CHECK(mkdir(d2, 0755) == 0);
    int fd = open(f1, O_CREAT | O_RDWR, 0644);
    CHECK(fd >= 0);
    CHECK(write_all(fd, "UNICODE_OK", 10) == 0);
    CHECK(lseek(fd, 0, SEEK_SET) == 0);
    char buf[32] = {0};
    CHECK(read_all(fd, buf, 10) == 0 && memcmp(buf, "UNICODE_OK", 10) == 0);
    CHECK(close(fd) == 0);

    int homefd = open(".", O_RDONLY);
    CHECK(homefd >= 0);
    int dfd = open(d2, O_RDONLY | O_DIRECTORY);
    CHECK(dfd >= 0);
    CHECK(fchdir(dfd) == 0);
    char cwd[1024];
    CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
    CHECK(strstr(cwd, "子目录 中文") != NULL);
    CHECK(chdir(d2) == 0);
    CHECK(fchdir(homefd) == 0);
    CHECK(close(dfd) == 0 && close(homefd) == 0);

    CHECK(rename(f1, f2) == 0);
    struct stat st;
    CHECK(stat(f1, &st) == -1 && errno == ENOENT);
    CHECK(stat(f2, &st) == 0 && st.st_size == 10 && S_ISREG(st.st_mode));
    char out[32];
    size_t len = 0;
    CHECK(read_small_file(f2, out, sizeof(out), &len) == 0 && strcmp(out, "UNICODE_OK") == 0);
    CHECK(unlink(f2) == 0);
    CHECK(unlink(d1) == -1 && errno == EISDIR);
    CHECK(rmdir(d2) == 0);
    CHECK(rmdir(d1) == 0);
    return 0;
}

// 3. Long UTF-8 filename (<255B) and >255B ENAMETOOLONG=63 (Linux is 36).
static int test_long_name_enametoolong(const char *root) {
    CHECK(ENAMETOOLONG == 63);
    char name[512], path[1200];
    for (int i = 0; i < 80; ++i) { // 80 Chinese chars * 3 bytes = 240 bytes
        name[i * 3 + 0] = (char)0xE4;
        name[i * 3 + 1] = (char)0xB8;
        name[i * 3 + 2] = (char)0x80;
    }
    name[240] = '.'; name[241] = 't'; name[242] = 'x'; name[243] = 't'; name[244] = '\0';
    CHECK(strlen(name) == 244);
    make_path(path, sizeof(path), root, name);
    int fd = open(path, O_CREAT | O_WRONLY, 0644);
    CHECK(fd >= 0);
    CHECK(write(fd, "L", 1) == 1);
    CHECK(close(fd) == 0);
    struct stat st;
    CHECK(stat(path, &st) == 0 && st.st_size == 1);
    CHECK(unlink(path) == 0);

    for (int i = 0; i < 300; ++i)
        name[i] = 'a';
    name[300] = '\0';
    make_path(path, sizeof(path), root, name);
    errno = 0;
    CHECK(open(path, O_CREAT | O_WRONLY, 0644) == -1);
    CHECK(errno == ENAMETOOLONG && errno != 36);
    errno = 0;
    CHECK(stat(path, &st) == -1 && errno == ENAMETOOLONG);
    return 0;
}

// 4. Short reads/writes on pipe and file, pread/pwrite offset independence.
static int test_short_rw_pio(const char *root) {
    int p[2];
    CHECK(pipe(p) == 0);
    char in[64];
    for (int i = 0; i < 64; ++i) in[i] = (char)('A' + (i % 26));
    for (int i = 0; i < 64; ++i)
        CHECK(write(p[1], &in[i], 1) == 1);
    CHECK(close(p[1]) == 0);
    char out[64];
    size_t got = 0;
    while (got < sizeof(out)) {
        ssize_t r = read(p[0], out + got, (got % 7) + 1);
        CHECK(r >= 0);
        if (r == 0)
            break;
        got += (size_t)r;
    }
    CHECK(got == 64 && memcmp(in, out, 64) == 0);
    CHECK(read(p[0], out, 1) == 0); // EOF returns 0
    CHECK(close(p[0]) == 0);

    char fpath[1024];
    make_path(fpath, sizeof(fpath), root, "pio.bin");
    int fd = open(fpath, O_CREAT | O_RDWR, 0644);
    CHECK(fd >= 0);
    char base[256];
    for (int i = 0; i < 256; ++i) base[i] = (char)(i & 0x7f);
    CHECK(write_all(fd, base, 256) == 0);
    CHECK(lseek(fd, 100, SEEK_SET) == 100);
    char patch[16];
    for (int i = 0; i < 16; ++i) patch[i] = (char)(0x70 + i);
    CHECK(pwrite(fd, patch, 16, 10) == 16);
    CHECK(lseek(fd, 0, SEEK_CUR) == 100); // pwrite must not change file offset
    char pbuf[16] = {0};
    CHECK(pread(fd, pbuf, 16, 10) == 16 && memcmp(pbuf, patch, 16) == 0);
    CHECK(lseek(fd, 0, SEEK_CUR) == 100); // pread must not change file offset
    CHECK(lseek(fd, -10, SEEK_END) == 246);
    CHECK(pread(fd, pbuf, 1, 9999) == 0); // pread past EOF returns 0
    CHECK(fsync(fd) == 0);
    CHECK(ftruncate(fd, 120) == 0);
    struct stat st;
    CHECK(fstat(fd, &st) == 0 && st.st_size == 120);
    CHECK(close(fd) == 0);
    CHECK(truncate(fpath, 80) == 0);
    CHECK(stat(fpath, &st) == 0 && st.st_size == 80);
    CHECK(unlink(fpath) == 0);
    return 0;
}

// 5. Read-only directory & read-only file DAC checks, missing file ENOENT=2.
static int test_permissions_missing(const char *root) {
    char rd[1024], inner[1024], rofile[1024], missing[1024];
    make_path(rd, sizeof(rd), root, "readonly_dir");
    CHECK(mkdir(rd, 0700) == 0);
    make_path(inner, sizeof(inner), rd, "inner.txt");
    int fd = open(inner, O_CREAT | O_WRONLY, 0644);
    CHECK(fd >= 0 && write(fd, "x", 1) == 1);
    CHECK(close(fd) == 0);
    make_path(rofile, sizeof(rofile), root, "readonly_file.txt");
    fd = open(rofile, O_CREAT | O_WRONLY, 0644);
    CHECK(fd >= 0 && write(fd, "y", 1) == 1);
    CHECK(close(fd) == 0);
    CHECK(chmod(rofile, 0444) == 0);

    CHECK(chmod(rd, 0555) == 0);
    char newf[1024];
    make_path(newf, sizeof(newf), rd, "new.txt");
    if (getuid() != 0) {
        errno = 0;
        CHECK(open(newf, O_CREAT | O_WRONLY, 0644) == -1 && errno == EACCES);
        errno = 0;
        CHECK(unlink(inner) == -1 && errno == EACCES);
        errno = 0;
        CHECK(open(rofile, O_WRONLY) == -1 && errno == EACCES);
    } else {
        fprintf(stderr, "INFO root bypasses DAC; permission assertions skipped\n");
    }
    CHECK(chmod(rd, 0755) == 0); // restore for cleanup

    make_path(missing, sizeof(missing), root, "does_not_exist_12345");
    errno = 0;
    CHECK(open(missing, O_RDONLY) == -1 && errno == ENOENT && errno == 2);
    struct stat st;
    memset(&st, 0xAA, sizeof(st));
    unsigned char before[sizeof(st)];
    memcpy(before, &st, sizeof(st));
    errno = 0;
    CHECK(stat(missing, &st) == -1 && errno == ENOENT);
    CHECK(memcmp(before, &st, sizeof(st)) == 0); // failed stat must not touch guest buffer

    CHECK(unlink(inner) == 0 && rmdir(rd) == 0);
    CHECK(chmod(rofile, 0644) == 0 && unlink(rofile) == 0);
    return 0;
}

// 6. Atomic rename replacement, failed rename safety, /dev/full ENOSPC=28.
static int test_atomic_rename_enospc(const char *root) {
    char target[1024], tmp[1024], badsrc[1024];
    make_path(target, sizeof(target), root, "atomic_target.txt");
    make_path(tmp, sizeof(tmp), root, "atomic_target.txt.tmp");
    make_path(badsrc, sizeof(badsrc), root, "nonexistent_src.tmp");
    CHECK(make_file_with_content(target, "ORIGINAL") == 0);
    CHECK(make_file_with_content(tmp, "REPLACED") == 0);
    CHECK(rename(tmp, target) == 0);
    char buf[32];
    size_t len = 0;
    CHECK(read_small_file(target, buf, sizeof(buf), &len) == 0 && strcmp(buf, "REPLACED") == 0);

    errno = 0;
    CHECK(rename(badsrc, target) == -1 && errno == ENOENT);
    CHECK(read_small_file(target, buf, sizeof(buf), &len) == 0 && strcmp(buf, "REPLACED") == 0);

    char linkp[1024];
    make_path(linkp, sizeof(linkp), root, "hardlink.txt");
    CHECK(link(target, linkp) == 0);
    struct stat st;
    CHECK(stat(target, &st) == 0 && st.st_nlink == 2);
    CHECK(unlink(linkp) == 0);
    CHECK(stat(target, &st) == 0 && st.st_nlink == 1);

    int full = open("/dev/full", O_WRONLY);
    if (full >= 0) {
        errno = 0;
        CHECK(write(full, "12345678", 8) == -1 && errno == ENOSPC && errno == 28);
        CHECK(close(full) == 0);
    }
    char badout[1024];
    make_path(badout, sizeof(badout), root, "no_such_subdir/out.txt");
    CHECK(open(badout, O_CREAT | O_WRONLY, 0644) == -1 && errno == ENOENT);
    CHECK(read_small_file(target, buf, sizeof(buf), &len) == 0 && strcmp(buf, "REPLACED") == 0);

    // Keep final atomic_target.txt on disk for host-side content verification.
    return 0;
}

// 7. stat layout fields, symlink lstat vs stat, readlink, $INODE64 variants.
static int test_stat_symlink(const char *root) {
    char fpath[1024], lpath[1024], rbuf[256];
    make_path(fpath, sizeof(fpath), root, "stat12345.bin");
    make_path(lpath, sizeof(lpath), root, "link_to_12345");
    int fd = open(fpath, O_CREAT | O_RDWR, 0640);
    CHECK(fd >= 0);
    char chunk[100];
    memset(chunk, 'Z', sizeof(chunk));
    for (int i = 0; i < 123; ++i) CHECK(write(fd, chunk, 100) == 100);
    CHECK(write(fd, chunk, 45) == 45);
    struct stat st;
    CHECK(fstat(fd, &st) == 0 && st.st_size == 12345);
    CHECK(close(fd) == 0);

    CHECK(stat(fpath, &st) == 0);
    CHECK(st.st_size == 12345 && S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode));
    CHECK(st.st_nlink == 1 && st.st_uid == getuid() && (st.st_mode & 0777) == 0640);
    CHECK(st.st_ino != 0 && st.st_blocks > 0 && st.st_blksize > 0);
    CHECK(st.st_mtimespec.tv_sec > 1600000000 && st.st_atimespec.tv_sec > 1600000000);
    CHECK(st.st_mtimespec.tv_nsec >= 0 && st.st_mtimespec.tv_nsec < 1000000000);

    struct stat st64;
    CHECK(stat_inode64_symbol(fpath, &st64) == 0 && st64.st_size == 12345 && st64.st_ino == st.st_ino);

    CHECK(symlink(fpath, lpath) == 0);
    CHECK(lstat(lpath, &st) == 0 && S_ISLNK(st.st_mode) && !S_ISREG(st.st_mode));
    CHECK(lstat_inode64_symbol(lpath, &st64) == 0 && S_ISLNK(st64.st_mode));
    CHECK(stat(lpath, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 12345);
    memset(rbuf, 0x5A, sizeof(rbuf));
    ssize_t rl = readlink(lpath, rbuf, sizeof(rbuf));
    CHECK(rl == (ssize_t)strlen(fpath));
    CHECK((unsigned char)rbuf[rl] == 0x5A); // readlink does not append NUL
    rbuf[rl] = '\0';
    CHECK(strcmp(rbuf, fpath) == 0);
    memset(rbuf, 0x5A, sizeof(rbuf));
    CHECK(readlinkat(AT_FDCWD, lpath, rbuf, sizeof(rbuf)) == rl);
    CHECK((unsigned char)rbuf[rl] == 0x5A);
    rbuf[rl] = '\0';
    CHECK(strcmp(rbuf, fpath) == 0);

    char realbuf[1024];
    CHECK(realpath(lpath, realbuf) == realbuf);
    CHECK(strcmp(realbuf, fpath) == 0);
    char *rp = realpath(fpath, NULL);
    CHECK(rp != NULL && strcmp(rp, fpath) == 0);
    free(rp);
    char nonexist_real[1024];
    make_path(nonexist_real, sizeof(nonexist_real), root, "missing_target");
    CHECK(realpath(nonexist_real, realbuf) == NULL && errno == ENOENT);

    char dirp[1024];
    make_path(dirp, sizeof(dirp), root, "at_dir");
    CHECK(mkdir(dirp, 0755) == 0);
    int dfd = open(dirp, O_RDONLY | O_DIRECTORY);
    CHECK(dfd >= 0);
    CHECK(mkdirat(dfd, "sub_at", 0755) == 0);
    int subfd = openat(dfd, "sub_at", O_RDONLY | O_DIRECTORY);
    CHECK(subfd >= 0);
    CHECK(fstat(subfd, &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(fstat_inode64_symbol(subfd, &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(fstatat(dfd, "sub_at", &st, 0) == 0 && S_ISDIR(st.st_mode));
    CHECK(fstatat(dfd, "sub_at", &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode));
    CHECK(fstatat(dfd, "sub_at", &st, AT_REMOVEDIR) == -1 && errno == EINVAL);
    CHECK(fstatat_inode64_symbol(dfd, "sub_at", &st, 0) == 0 && S_ISDIR(st.st_mode));
    CHECK(close(subfd) == 0);
    CHECK(openat(-5, "x", O_RDONLY) == -1 && errno == EBADF); // invalid negative dirfd

    CHECK(renameat(dfd, "sub_at", dfd, "sub_at_renamed") == 0);
    CHECK(unlinkat(dfd, "sub_at_renamed", 0) == -1 && errno == EISDIR);
    CHECK(unlinkat(dfd, "sub_at_renamed", AT_REMOVEDIR) == 0);

    char fpath2[1024];
    make_path(fpath2, sizeof(fpath2), root, "stat12345_renamed.bin");
    CHECK(renameat(AT_FDCWD, fpath, AT_FDCWD, fpath2) == 0);
    CHECK(rename(fpath2, fpath) == 0);
    CHECK(close(dfd) == 0);
    CHECK(unlink(lpath) == 0 && unlink(fpath) == 0 && rmdir(dirp) == 0);
    return 0;
}

// 8. opendir/readdir/rewinddir/closedir, d_namlen, d_reclen, d_type, fdopendir.
static int test_dirent(const char *root) {
    char dpath[1024], p[1200], fpath[1200];
    make_path(dpath, sizeof(dpath), root, "dirent_dir");
    CHECK(mkdir(dpath, 0755) == 0);
    snprintf(p, sizeof(p), "%s/%s", dpath, "甲.txt");
    CHECK(make_file_with_content(p, "cn") == 0);
    snprintf(p, sizeof(p), "%s/%s", dpath, "b.c");
    CHECK(make_file_with_content(p, "bc") == 0);
    make_path(fpath, sizeof(fpath), dpath, "sub");
    CHECK(mkdir(fpath, 0755) == 0);
    char linkname[1200];
    make_path(linkname, sizeof(linkname), dpath, "link_to_b");
    CHECK(symlink("b.c", linkname) == 0);

    DIR *d = opendir(dpath);
    CHECK(d != NULL);
    int found_cn = 0, found_en = 0, found_sub = 0, found_lnk = 0, total = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        total++;
        CHECK(de->d_namlen == (uint16_t)strlen(de->d_name));
        CHECK(de->d_namlen < 1024);
        CHECK(de->d_reclen >= (uint16_t)(22 + de->d_namlen));
        CHECK(de->d_reclen <= 1048 && (de->d_reclen % 4) == 0);
        CHECK(de->d_ino != 0);
        CHECK(de->d_namlen > 0);
        if (strcmp(de->d_name, "甲.txt") == 0) { found_cn++; CHECK(de->d_type == DT_REG); }
        if (strcmp(de->d_name, "b.c") == 0) { found_en++; CHECK(de->d_type == DT_REG); }
        if (strcmp(de->d_name, "sub") == 0) { found_sub++; CHECK(de->d_type == DT_DIR); }
        if (strcmp(de->d_name, "link_to_b") == 0) { found_lnk++; CHECK(de->d_type == DT_LNK); }
    }
    CHECK(errno == 0); // clean EOF must leave errno == 0
    CHECK(found_cn == 1 && found_en == 1 && found_sub == 1 && found_lnk == 1);
    CHECK(total == 6); // . .. 甲.txt b.c sub link_to_b

    rewinddir(d);
    CHECK(readdir(d) != NULL);
    CHECK(closedir(d) == 0);

    // $INODE64 symbol variants and fdopendir ownership transfer.
    d = opendir_inode64_symbol(dpath);
    CHECK(d != NULL);
    CHECK(readdir_inode64_symbol(d) != NULL);
    CHECK(closedir(d) == 0);

    int fddir = open(dpath, O_RDONLY);
    CHECK(fddir >= 0);
    int dupfd = dup(fddir);
    CHECK(dupfd >= 0);
    CHECK(close(fddir) == 0);
    DIR *d2 = fdopendir(dupfd);
    CHECK(d2 != NULL);
    CHECK(closedir(d2) == 0);
    CHECK(fcntl(dupfd, F_GETFD) == -1 && errno == EBADF); // closedir closed dupfd

    char regpath[1200];
    make_path(regpath, sizeof(regpath), dpath, "b.c");
    CHECK(opendir(regpath) == NULL && errno == ENOTDIR);
    return 0;
}

// 9. access/faccessat flags and mode checks.
static int test_access(const char *root) {
    char fpath[1024];
    make_path(fpath, sizeof(fpath), root, "access_file.txt");
    CHECK(make_file_with_content(fpath, "abc") == 0);
    CHECK(access(fpath, F_OK) == 0);
    CHECK(access(fpath, R_OK) == 0);
    if (getuid() != 0)
        CHECK(access(fpath, X_OK) == -1 && errno == EACCES);
    CHECK(access(fpath, W_OK) == 0);
    CHECK(access("/nonexistent_d10_path", F_OK) == -1 && errno == ENOENT);
    CHECK(faccessat(AT_FDCWD, fpath, R_OK, 0) == 0);
    CHECK(faccessat(AT_FDCWD, fpath, R_OK, AT_SYMLINK_NOFOLLOW) == -1 && errno == EINVAL);
    CHECK(access(fpath, 8) == -1 && errno == EINVAL); // invalid access mode bits
    CHECK(unlink(fpath) == 0);
    return 0;
}

// 10. Preserve mmap/madvise safety boundaries: PROT_EXEC and MAP_SHARED rejected.
static int test_mmap_bounds(const char *root) {
    (void)root;
    void *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(p != MAP_FAILED);
    memset(p, 0x42, 4096);
    CHECK(((unsigned char *)p)[4095] == 0x42);
    CHECK(munmap(p, 4096) == 0);

    errno = 0;
    void *x = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(x == MAP_FAILED && errno == EINVAL && EINVAL == 22);
    errno = 0;
    void *sh = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, -1, 0);
    CHECK(sh == MAP_FAILED && errno == EINVAL);
    return 0;
}

// 11. clock_gettime/getres with Darwin CLOCK_* values and nanosleep/usleep/sleep.
static int test_clocks_sleep(const char *root) {
    (void)root;
    CHECK(CLOCK_REALTIME == 0 && CLOCK_MONOTONIC == 6);
    struct timespec a, b, res;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &a) == 0);
    CHECK(a.tv_nsec >= 0 && a.tv_nsec < 1000000000L);
    struct timespec req = {0, 10000000L}; // 10 ms
    CHECK(nanosleep(&req, NULL) == 0);
    CHECK(clock_gettime(CLOCK_MONOTONIC, &b) == 0);
    CHECK(b.tv_sec > a.tv_sec || (b.tv_sec == a.tv_sec && b.tv_nsec >= a.tv_nsec));
    CHECK(clock_getres(CLOCK_MONOTONIC, &res) == 0);
    CHECK(res.tv_sec > 0 || res.tv_nsec > 0);
    CHECK(clock_gettime(CLOCK_REALTIME, &b) == 0 && b.tv_sec > 1600000000L);
    CHECK(clock_gettime(CLOCK_MONOTONIC_RAW, &b) == 0);

    errno = 0;
    CHECK(clock_gettime(9999, &b) == -1 && errno == EINVAL);
    errno = 0;
    CHECK(clock_getres(9999, &res) == -1 && errno == EINVAL);
    CHECK(usleep(1000) == 0);
    CHECK(sleep(0) == 0);
    return 0;
}

// 12. gettimeofday/time, gmtime_r/localtime_r/mktime/timegm/difftime/strftime.
static int test_time_calendar(const char *root) {
    (void)root;
    time_t now = time(NULL);
    CHECK(now > 1600000000L);
    struct timeval tv;
    CHECK(gettimeofday(&tv, NULL) == 0);
    CHECK(tv.tv_sec >= (long)now - 2 && tv.tv_sec <= (long)now + 2);
    CHECK(tv.tv_usec >= 0 && tv.tv_usec < 1000000);

    time_t ts = 1700000000; // 2023-11-14 22:13:20 UTC
    struct tm g;
    memset(&g, 0, sizeof(g));
    CHECK(gmtime_r(&ts, &g) != NULL);
    CHECK(g.tm_year == 123 && g.tm_mon == 10 && g.tm_mday == 14);
    CHECK(g.tm_hour == 22 && g.tm_min == 13 && g.tm_sec == 20 && g.tm_gmtoff == 0);

    struct tm gm = {0};
    gm.tm_sec = 20; gm.tm_min = 13; gm.tm_hour = 22;
    gm.tm_mday = 14; gm.tm_mon = 10; gm.tm_year = 123;
    CHECK(timegm(&gm) == 1700000000);
    CHECK(gm.tm_yday == 317 && gm.tm_wday == 2); // normalized back

    const char *tz = getenv("TZ");
    CHECK(tz != NULL && strcmp(tz, "UTC") == 0); // run.sh sets TZ=UTC
    tzset();
    struct tm lt;
    CHECK(localtime_r(&ts, &lt) != NULL);
    CHECK(lt.tm_year == 123 && lt.tm_mon == 10 && lt.tm_mday == 14 && lt.tm_hour == 22);
    struct tm mk = {0};
    mk.tm_sec = 20; mk.tm_min = 13; mk.tm_hour = 22;
    mk.tm_mday = 14; mk.tm_mon = 10; mk.tm_year = 123;
    mk.tm_isdst = -1;
    CHECK(mktime(&mk) == 1700000000);
    CHECK(difftime(1700000100, 1700000000) == 100.0);
    char sbuf[64];
    CHECK(strftime(sbuf, sizeof(sbuf), "%Y-%m-%d %H:%M:%S", &g) == 19);
    CHECK(strcmp(sbuf, "2023-11-14 22:13:20") == 0);
    return 0;
}

// 13. utimes and utimensat conversion including UTIME_NOW/UTIME_OMIT and flags.
static int test_utimes(const char *root) {
    char p[1024];
    make_path(p, sizeof(p), root, "utime_file.txt");
    CHECK(make_file_with_content(p, "u") == 0);
    struct timeval tv[2];
    tv[0].tv_sec = 1600000000; tv[0].tv_usec = 500000;
    tv[1].tv_sec = 1600000001; tv[1].tv_usec = 123456;
    CHECK(utimes(p, tv) == 0);
    struct stat st;
    CHECK(stat(p, &st) == 0);
    CHECK(st.st_mtimespec.tv_sec == 1600000001 && st.st_mtimespec.tv_nsec == 123456000);

    struct timespec ts[2];
    ts[0].tv_sec = 1600000100; ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = 1600000200; ts[1].tv_nsec = 987654321;
    CHECK(utimensat(AT_FDCWD, p, ts, 0) == 0);
    CHECK(stat(p, &st) == 0);
    CHECK(st.st_atimespec.tv_sec == 1600000000 && st.st_atimespec.tv_nsec == 500000000); // omitted
    CHECK(st.st_mtimespec.tv_sec == 1600000200 && st.st_mtimespec.tv_nsec == 987654321);

    ts[0].tv_sec = 0; ts[0].tv_nsec = UTIME_NOW;
    ts[1].tv_sec = 0; ts[1].tv_nsec = UTIME_NOW;
    CHECK(utimensat(AT_FDCWD, p, ts, 0) == 0);
    CHECK(stat(p, &st) == 0 && st.st_mtimespec.tv_sec > 1700000000);

    ts[0].tv_nsec = 2000000000; // invalid nsec
    CHECK(utimensat(AT_FDCWD, p, ts, 0) == -1 && errno == EINVAL);
    CHECK(utimensat(AT_FDCWD, p, ts, 0x4000) == -1 && errno == EINVAL);
    CHECK(utimes(p, NULL) == 0);
    CHECK(unlink(p) == 0);
    return 0;
}

static int capture_perror_line(const char *prefix, char *out, size_t cap) {
    if (fflush(stderr) != 0)
        return -1;
    int saved2 = dup(2);
    if (saved2 < 0)
        return -1;
    int capfd[2];
    if (pipe(capfd) != 0) {
        close(saved2);
        return -1;
    }
    if (dup2(capfd[1], 2) != 2) {
        close(saved2); close(capfd[0]); close(capfd[1]);
        return -1;
    }
    close(capfd[1]);
    perror(prefix);
    int fok = fflush(stderr);
    int rok = dup2(saved2, 2) == 2 ? 0 : -1;
    close(saved2);
    ssize_t n = read(capfd[0], out, cap - 1);
    close(capfd[0]);
    if (fok != 0 || rok != 0 || n < 0)
        return -1;
    out[n] = '\0';
    return (int)n;
}

// 14. strerror / strerror_r / error numbers mapping, unknown errno fallback.
static int test_errno_strings(const char *root) {
    (void)root;
    char missing[1024];
    make_path(missing, sizeof(missing), root, "missing_for_errno");
    CHECK(open(missing, O_RDONLY) == -1 && errno == ENOENT);
    int err = errno;
    const char *msg = strerror(err);
    CHECK(msg != NULL && strlen(msg) > 0);

    const char *m35 = strerror(EAGAIN); // Darwin 35, NOT Linux EDEADLK
    CHECK(EAGAIN == 35 && EDEADLK == 11);
    CHECK(m35 != NULL && strlen(m35) > 0);
    CHECK(strstr(m35, "dead lock") == NULL && strstr(m35, "deadlock") == NULL);
    CHECK(strstr(m35, "Deadlock") == NULL);
    CHECK(strstr(m35, "temporarily") != NULL); // "Resource temporarily unavailable"
    const char *m11 = strerror(11);
    CHECK(m11 != NULL && strcmp(m35, m11) != 0);

    char small[4];
    CHECK(strerror_r(EAGAIN, small, sizeof(small)) == ERANGE && ERANGE == 34);
    char big[256];
    CHECK(strerror_r(EAGAIN, big, sizeof(big)) == 0 && strcmp(big, m35) == 0);
    CHECK(strerror_r(ERANGE, big, sizeof(big)) == 0 && strlen(big) > 0);
    CHECK(strerror_r(99999, big, sizeof(big)) == 0 && strstr(big, "99999") != NULL);

    CHECK(ENOTSUP == 45 && EOPNOTSUPP == 102);
    CHECK(strerror(ENOTSUP) != NULL && strlen(strerror(ENOTSUP)) > 0);
    CHECK(strerror(EOPNOTSUPP) != NULL && strlen(strerror(EOPNOTSUPP)) > 0);

    // Trigger ENOENT and confirm perror prints prefix + matching strerror message.
    CHECK(open(missing, O_RDONLY) == -1 && errno == ENOENT);
    char perr[512], expected[600];
    CHECK(capture_perror_line("posix_enoent", perr, sizeof(perr)) > 0);
    snprintf(expected, sizeof(expected), "posix_enoent: %s\n", strerror(ENOENT));
    CHECK(strcmp(perr, expected) == 0);
    return 0;
}

// 15. Nonblocking pipe EAGAIN=35 (not Linux EAGAIN=11), fcntl flags, perror text.
static int test_nonblock_eagain_perror(const char *root) {
    (void)root;
    int p[2];
    CHECK(pipe(p) == 0);
    CHECK(fcntl(p[0], F_SETFL, O_NONBLOCK) == 0);
    int fl = fcntl(p[0], F_GETFL);
    CHECK(fl != -1 && (fl & O_NONBLOCK) != 0);
    char c;
    errno = 0;
    CHECK(read(p[0], &c, 1) == -1);
    CHECK(*__error() == EAGAIN && *__error() == 35);

    // Capture perror("posix_probe") and compare text.
    char out[512], expected[600];
    *__error() = EAGAIN;
    CHECK(capture_perror_line("posix_probe", out, sizeof(out)) > 0);
    snprintf(expected, sizeof(expected), "posix_probe: %s\n", strerror(EAGAIN));
    CHECK(strcmp(out, expected) == 0);
    CHECK(strstr(out, "deadlock") == NULL && strstr(out, "dead lock") == NULL);

    // Now non-empty pipe reads 1 byte cleanly.
    CHECK(write(p[1], "Q", 1) == 1);
    CHECK(read(p[0], &c, 1) == 1 && c == 'Q');
    CHECK(close(p[0]) == 0 && close(p[1]) == 0);
    return 0;
}

// 16. fcntl F_DUPFD, F_DUPFD_CLOEXEC, FD_CLOEXEC, dup/dup2, errors.
static int test_fcntl_dup(const char *root) {
    char p[1024];
    make_path(p, sizeof(p), root, "fcntl_test.txt");
    int fd = open(p, O_CREAT | O_RDWR, 0644);
    CHECK(fd >= 0);
    CHECK(fcntl(fd, F_SETFD, FD_CLOEXEC) == 0);
    CHECK(fcntl(fd, F_GETFD) == FD_CLOEXEC);
    CHECK(fcntl(fd, F_SETFD, 0) == 0);
    CHECK(fcntl(fd, F_GETFD) == 0);

    int d1 = fcntl(fd, F_DUPFD, 10);
    CHECK(d1 >= 10);
    CHECK(fcntl(d1, F_GETFD) == 0);
    int d2 = fcntl(fd, F_DUPFD_CLOEXEC, 10);
    CHECK(d2 >= 10 && d2 != d1);
    CHECK(fcntl(d2, F_GETFD) == FD_CLOEXEC);
    CHECK(close(d1) == 0 && close(d2) == 0);

    CHECK(fcntl(fd, 9999, 0) == -1 && errno == EINVAL);
    CHECK(fcntl(fd, F_SETFL, O_CREAT) == -1 && errno == EINVAL); // non-setfl bit rejected
    CHECK(fcntl(99999, F_GETFD) == -1 && errno == EBADF);
    CHECK(fcntl(fd, F_DUPFD, -1) == -1 && errno == EINVAL);

    int d3 = dup(fd);
    CHECK(d3 >= 0);
    CHECK(dup2(d3, d3) == d3);
    CHECK(close(d3) == 0 && close(fd) == 0);
    CHECK(unlink(p) == 0);
    return 0;
}

// 17. stdio wrappers with opaque FILE* handles and errno mapping.
static int test_stdio_wrappers(const char *root) {
    char p[1024];
    make_path(p, sizeof(p), root, "stdio_test.txt");
    FILE *f = fopen(p, "wb");
    CHECK(f != NULL);
    CHECK(fwrite("line1\nline2\n", 1, 12, f) == 12);
    CHECK(fflush(f) == 0);
    CHECK(fclose(f) == 0);

    f = fopen(p, "rb");
    CHECK(f != NULL && fileno(f) >= 0);
    char line[32] = {0};
    CHECK(fgets(line, sizeof(line), f) != NULL && strcmp(line, "line1\n") == 0);
    CHECK(fgetc(f) == 'l');
    CHECK(fseek(f, 0, SEEK_SET) == 0 && ftell(f) == 0);
    char raw[16] = {0};
    CHECK(fread(raw, 1, 5, f) == 5 && memcmp(raw, "line1", 5) == 0);
    rewind(f);
    CHECK(ftell(f) == 0);
    CHECK(fseek(f, 0, SEEK_END) == 0 && ftell(f) == 12);
    CHECK(fgetc(f) == EOF && feof(f) != 0 && ferror(f) == 0);
    clearerr(f);
    CHECK(feof(f) == 0);
    CHECK(fclose(f) == 0);

    // "wx" exclusive create on existing file -> NULL and Darwin EEXIST=17.
    FILE *ex = fopen(p, "wx");
    CHECK(ex == NULL && errno == EEXIST);
        CHECK((ex = fopen("/nonexistent_d10_dir/x", "rb")) == NULL && errno == ENOENT);

    // fputs/fputc/fdopen path; fclose via fdopen closes underlying fd.
    int fd = open(p, O_WRONLY | O_APPEND);
    CHECK(fd >= 0);
    FILE *w = fdopen(fd, "a");
    CHECK(w != NULL);
    CHECK(fputs("+fputs", w) >= 0);
    CHECK(fputc('!', w) == '!');
    CHECK(fclose(w) == 0);
    CHECK(fcntl(fd, F_GETFD) == -1 && errno == EBADF); // closed by fclose
    size_t len = 0;
    char content[64];
    CHECK(read_small_file(p, content, sizeof(content), &len) == 0);
    CHECK(len == 19 && memcmp(content + 12, "+fputs!", 7) == 0);

    // Bad fopen directory -> EISDIR or success open; writing to it fails cleanly.
    FILE *df = fopen(root, "rb");
    if (df != NULL) {
        char b[4];
        CHECK(fread(b, 1, 4, df) == 0 && ferror(df) != 0); // EISDIR on read from dir FILE*
        CHECK(fclose(df) == 0);
    }
    CHECK(unlink(p) == 0);
    return 0;
}

// 18. posix_memalign POSIX error returns, realloc, alignment guarantees.
static int test_posix_memalign_realloc(const char *root) {
    (void)root;
    void *ptr = NULL;
    CHECK(posix_memalign(&ptr, 64, 4096) == 0);
    CHECK(ptr != NULL && ((size_t)ptr % 64) == 0);
    memset(ptr, 0x11, 4096);
    free(ptr);

    ptr = NULL;
    CHECK(posix_memalign(&ptr, 4096, 8192) == 0);
    CHECK(ptr != NULL && ((size_t)ptr % 4096) == 0);
    free(ptr);

    void *sentinel = (void *)0x12345678;
    ptr = sentinel;
    CHECK(posix_memalign(&ptr, 3, 64) != 0 && ptr == sentinel); // not power of two
    CHECK(posix_memalign(&ptr, 2, 64) != 0 && ptr == sentinel); // < sizeof(void*)
    CHECK(posix_memalign(&ptr, 24, 64) != 0 && ptr == sentinel); // not power of two
    CHECK(posix_memalign(&ptr, (size_t)-1, 64) != 0 && ptr == sentinel);

    char *buf = (char *)malloc(64);
    CHECK(buf != NULL);
    memcpy(buf, "REALLOC_KEEP", 13);
    buf = (char *)realloc(buf, 8192);
    CHECK(buf != NULL && memcmp(buf, "REALLOC_KEEP", 13) == 0);
    free(buf);
    return 0;
}

// 19. String and memory wrappers coverage.
static int test_strings_mem(const char *root) {
    (void)root;
    char dst[64];
    CHECK(strcpy(dst, "Hello") == dst && strcmp(dst, "Hello") == 0);
    CHECK(strcat(dst, " World") == dst && strcmp(dst, "Hello World") == 0);
    CHECK(strncat(dst, "!!!extra", 3) == dst && strcmp(dst, "Hello World!!!") == 0);
    char src[32];
    strncpy(src, "abcdefghij", 10);
    src[10] = '\0';
    CHECK(strncmp(src, "abcdXXXX", 4) == 0 && strncmp(src, "abcdXXXX", 5) != 0);
    CHECK(strcasecmp("AbCdEf", "aBcDeF") == 0);
    CHECK(strncasecmp("AbCdEf", "aBcXXX", 3) == 0);
    CHECK(strchr(src, 'd') != NULL && *strchr(src, 'd') == 'd');
    char repeated[16];
    strcpy(repeated, "abcabc");
    CHECK(strrchr(repeated, 'a') == repeated + 3);
    CHECK(strstr(repeated, "cab") == repeated + 2);
    CHECK(strspn("abc123", "abc") == 3 && strcspn("123abc", "abc") == 3);
    CHECK(strpbrk("hello", "xyzlo") != NULL && strpbrk("hello", "xyzlo")[0] == 'l');
    CHECK(strchr("hello", 'l') != NULL && strpbrk("hello", "xyzlo")[0] == 'l');

    char tokbuf[32];
    strcpy(tokbuf, "one:two:three");
    char *save = NULL;
    char *t1 = strtok_r(tokbuf, ":", &save);
    char *t2 = strtok_r(NULL, ":", &save);
    char *t3 = strtok_r(NULL, ":", &save);
    CHECK(t1 && t2 && t3 && strcmp(t1, "one") == 0 && strcmp(t2, "two") == 0 && strcmp(t3, "three") == 0);
    CHECK(strtok_r(NULL, ":", &save) == NULL);
    CHECK(strcmp(strtok(tokbuf, ":"), "one") == 0); // strtok non-reentrant wrapper

    char *dup1 = strdup("duplicated");
    char *dup2 = strndup("truncated_long", 4);
    CHECK(dup1 && dup2 && strcmp(dup1, "duplicated") == 0 && strcmp(dup2, "trun") == 0);
    free(dup1);
    free(dup2);
    CHECK(strlen("12345") == 5 && strnlen("12345", 3) == 3);

    char ov[16] = "0123456789";
    memmove(ov + 2, ov, 8); // overlap
    CHECK(memcmp(ov, "0101234567", 10) == 0);
    CHECK(memchr(ov, '3', 10) == ov + 5);
    return 0;
}

static int cmp_ints(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

// 20. snprintf return/truncation, qsort/bsearch guest callback execution.
static int test_snprintf_qsort_bsearch(const char *root) {
    (void)root;
    char buf[64];
    int n = snprintf(buf, sizeof(buf), "%s:%d:%zu", "abc", 42, (size_t)7);
    CHECK(n == 8 && strcmp(buf, "abc:42:7") == 0);
    n = snprintf(buf, 5, "abcdef");
    CHECK(n == 6 && strcmp(buf, "abcd") == 0);

    int arr[8] = {50, -3, 12, 99, 0, 42, -100, 7};
    qsort(arr, 8, sizeof(arr[0]), cmp_ints);
    for (int i = 1; i < 8; ++i)
        CHECK(arr[i - 1] <= arr[i]);
    int key = 42;
    int *found = (int *)bsearch(&key, arr, 8, sizeof(arr[0]), cmp_ints);
    CHECK(found != NULL && *found == 42);
    key = 12345;
    CHECK(bsearch(&key, arr, 8, sizeof(arr[0]), cmp_ints) == NULL);
    return 0;
}

// 21. strtol/strtoll/strtoul/strtoull/strtod with ERANGE=34 and errno preservation.
static int test_conversions(const char *root) {
    (void)root;
    char *end = NULL;
    errno = 777;
    CHECK(strtol("12345xyz", &end, 10) == 12345 && *end == 'x' && errno == 777);
    errno = 0;
    long r = strtol("999999999999999999999999999", &end, 10);
    CHECK(r > 0 && errno == ERANGE && ERANGE == 34);
    CHECK(strtoll("-9223372036854775807", &end, 10) == -9223372036854775807LL);
    CHECK(strtoul("0x1f", &end, 16) == 31ul && *end == '\0');
    CHECK(strtoull("18446744073709551615", &end, 10) == 18446744073709551615ULL);
    double d = strtod("3.25abc", &end);
    CHECK(d > 3.24 && d < 3.26 && *end == 'a');
    CHECK(abs(-42) == 42 && labs(-123L) == 123L && llabs(-999LL) == 999LL);
    return 0;
}

// 22. Environment and id/tty helpers.
static int test_env_ids(const char *root) {
    (void)root;
    CHECK(getpid() > 0 && getppid() > 0);
    CHECK(getuid() == geteuid() && getgid() == getegid());
    CHECK(setenv("D10_TEST_ENV", "first value", 1) == 0);
    CHECK(getenv("D10_TEST_ENV") != NULL && strcmp(getenv("D10_TEST_ENV"), "first value") == 0);
    CHECK(setenv("D10_TEST_ENV", "second", 0) == 0);
    CHECK(strcmp(getenv("D10_TEST_ENV"), "first value") == 0); // overwrite=0 keeps old
    CHECK(setenv("D10_TEST_ENV", "second", 1) == 0);
    CHECK(strcmp(getenv("D10_TEST_ENV"), "second") == 0);
    CHECK(unsetenv("D10_TEST_ENV") == 0 && getenv("D10_TEST_ENV") == NULL);
    static char putstr[] = "D10_PUTENV_KEY=put_value";
    CHECK(putenv(putstr) == 0);
    CHECK(getenv("D10_PUTENV_KEY") != NULL && strcmp(getenv("D10_PUTENV_KEY"), "put_value") == 0);
    CHECK(unsetenv("D10_PUTENV_KEY") == 0);

    char p[1024];
    make_path(p, sizeof(p), root, "isatty_file.txt");
    int fd = open(p, O_CREAT | O_RDWR, 0644);
    CHECK(fd >= 0);
    errno = 0;
    CHECK(isatty(fd) == 0 && errno == ENOTTY);
    CHECK(close(fd) == 0 && unlink(p) == 0);
    return 0;
}

// 23. arc4random family and getentropy (including >256 byte chunking and limit).
static int test_random_entropy(const char *root) {
    (void)root;
    uint32_t seen = 0;
    for (int i = 0; i < 10000; ++i) {
        uint32_t v = arc4random_uniform(10);
        CHECK(v < 10);
        seen |= (1u << v);
    }
    CHECK(seen == 0x3ffu);
    CHECK(arc4random_uniform(0) == 0 && arc4random_uniform(1) == 0);
    uint32_t u10 = 0;
    for (int i = 0; i < 100; ++i) u10 ^= arc4random();
    (void)u10; // arc4random never blocks

    unsigned char b1[400], b2[400];
    memset(b1, 0, sizeof(b1));
    memset(b2, 0, sizeof(b2));
    arc4random_buf(b1, 0); // zero length safe
    arc4random_buf(b1, sizeof(b1)); // 400 bytes exercises chunking
    arc4random_buf(b2, sizeof(b2));
    int nonzero = 0;
    for (size_t i = 0; i < sizeof(b1); ++i) if (b1[i]) nonzero = 1;
    CHECK(nonzero && memcmp(b1, b2, sizeof(b1)) != 0);

    unsigned char ent[32];
    memset(ent, 0, sizeof(ent));
    CHECK(getentropy(ent, sizeof(ent)) == 0);
    int nz = 0;
    for (int i = 0; i < 32; ++i) if (ent[i]) nz = 1;
    CHECK(nz);
    errno = 0;
    CHECK(getentropy(ent, 257) == -1 && errno == EIO && EIO == 5);
    CHECK(getentropy(ent, 256) == 0 && getentropy(ent, 0) == 0);
    return 0;
}

static int count_open_fds(void) {
    DIR *d = opendir("/proc/self/fd");
    if (!d)
        return -1;
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") != 0 && strcmp(de->d_name, "..") != 0)
            n++;
    }
    closedir(d);
    return n;
}

// 24. Repeated open/read/close and opendir/closedir must not leak descriptors.
static int test_fd_no_leak(const char *root) {
    char p[1024];
    make_path(p, sizeof(p), root, "leak_test.txt");
    CHECK(make_file_with_content(p, "leak-check-content") == 0);
    int before = count_open_fds();
    CHECK(before > 0);
    for (int i = 0; i < 500; ++i) {
        int fd = open(p, O_RDONLY);
        CHECK(fd >= 0);
        char b[8];
        CHECK(read(fd, b, sizeof(b)) == 8);
        CHECK(close(fd) == 0);
    }
    for (int i = 0; i < 100; ++i) {
        DIR *d = opendir(root);
        CHECK(d != NULL);
        CHECK(readdir(d) != NULL);
        CHECK(closedir(d) == 0);
    }
    int after = count_open_fds();
    CHECK(after == before);

    // Unsupported bound symbols stay unbound (mprotect must be a strong missing import,
    // verified separately by run.sh negative fixture). Cleanup:
    CHECK(unlink(p) == 0);
    return 0;
}

typedef int (*test_fn)(const char *);

struct test_case {
    const char *name;
    test_fn fn;
};

int main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    const char *root = argv[1];
    if (mkdir(root, 0700) != 0)
        return 3;

    static const struct test_case cases[] = {
        {"open_flags", test_open_flags},
        {"unicode_paths", test_unicode_paths},
        {"long_name_enametoolong", test_long_name_enametoolong},
        {"short_rw_pio", test_short_rw_pio},
        {"permissions_missing", test_permissions_missing},
        {"atomic_rename_enospc", test_atomic_rename_enospc},
        {"stat_symlink", test_stat_symlink},
        {"dirent", test_dirent},
        {"access", test_access},
        {"mmap_bounds", test_mmap_bounds},
        {"clocks_sleep", test_clocks_sleep},
        {"time_calendar", test_time_calendar},
        {"utimes", test_utimes},
        {"errno_strings", test_errno_strings},
        {"nonblock_eagain_perror", test_nonblock_eagain_perror},
        {"fcntl_dup", test_fcntl_dup},
        {"stdio_wrappers", test_stdio_wrappers},
        {"posix_memalign_realloc", test_posix_memalign_realloc},
        {"strings_mem", test_strings_mem},
        {"snprintf_qsort_bsearch", test_snprintf_qsort_bsearch},
        {"conversions", test_conversions},
        {"env_ids", test_env_ids},
        {"random_entropy", test_random_entropy},
        {"fd_no_leak", test_fd_no_leak},
    };
    const int ncases = (int)(sizeof(cases) / sizeof(cases[0]));
    int passed = 0, failed = 0;
    for (int i = 0; i < ncases; ++i) {
        if (cases[i].fn(root) == 0) {
            printf("PASS posix_%s\n", cases[i].name);
            passed++;
        } else {
            printf("FAIL posix_%s\n", cases[i].name);
            failed++;
        }
        fflush(stdout);
    }
    printf("SUMMARY posix passed=%d failed=%d\n", passed, failed);
    fflush(stdout);
    return failed != 0 ? 1 : 0;
}
