// D10 libSystem / POSIX ABI adapters.
// All guest-visible errors are Darwin errno numbers; host errno is translated
// at every failure boundary. Guest FILE* handles remain opaque host pointers,
// directory handles are GuestDir wrappers, and struct stat / dirent / timeval /
// timespec / tm are converted field-by-field using SDK layouts.

#include "posix_abi.h"

#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <new>
#include <strings.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

static_assert(sizeof(long) == 8, "Darwin LP64 long must be 8 bytes");
static_assert(sizeof(off_t) == 8, "Host LP64 off_t must be 8 bytes");

namespace {

// Darwin constants verified against MacOSX.sdk sys/errno.h, sys/fcntl.h,
// sys/stat.h, dirent.h, and libc _time.h.
constexpr int kDEIO = 5;
constexpr int kDEBADF = 9;
constexpr int kDENOMEM = 12;
constexpr int kDEINVAL = 22;
constexpr int kDERANGE = 34;
constexpr int kDENAMETOOLONG = 63;

constexpr int kDATFDCWD = -2;
constexpr int kDAT_EACCESS = 0x0010;
constexpr int kDAT_SYMLINK_NOFOLLOW = 0x0020;
constexpr int kDAT_REMOVEDIR = 0x0080;

constexpr int kDUTIME_NOW = -1;
constexpr int kDUTIME_OMIT = -2;

constexpr uint32_t kD_IFIFO = 0010000;
constexpr uint32_t kD_IFCHR = 0020000;
constexpr uint32_t kD_IFDIR = 0040000;
constexpr uint32_t kD_IFBLK = 0060000;
constexpr uint32_t kD_IFREG = 0100000;
constexpr uint32_t kD_IFLNK = 0120000;
constexpr uint32_t kD_IFSOCK = 0140000;

constexpr uint8_t kDDT_UNKNOWN = 0;
constexpr uint8_t kDDT_FIFO = 1;
constexpr uint8_t kDDT_CHR = 2;
constexpr uint8_t kDDT_DIR = 4;
constexpr uint8_t kDDT_BLK = 6;
constexpr uint8_t kDDT_REG = 8;
constexpr uint8_t kDDT_LNK = 10;
constexpr uint8_t kDDT_SOCK = 12;

constexpr size_t kDarwinPathMax = 1024;

// Generated from SDK sys/errno.h and host <errno.h> values.
int linux_to_darwin_errno(int host_err) {
    switch (host_err) {
        case 0: return 0;
        case EPERM: return 1;
        case ENOENT: return 2;
        case ESRCH: return 3;
        case EINTR: return 4;
        case EIO: return 5;
        case ENXIO: return 6;
        case E2BIG: return 7;
        case ENOEXEC: return 8;
        case EBADF: return 9;
        case ECHILD: return 10;
        case EAGAIN: return 35;
        case ENOMEM: return 12;
        case EACCES: return 13;
        case EFAULT: return 14;
        case ENOTBLK: return 15;
        case EBUSY: return 16;
        case EEXIST: return 17;
        case EXDEV: return 18;
        case ENODEV: return 19;
        case ENOTDIR: return 20;
        case EISDIR: return 21;
        case EINVAL: return 22;
        case ENFILE: return 23;
        case EMFILE: return 24;
        case ENOTTY: return 25;
        case ETXTBSY: return 26;
        case EFBIG: return 27;
        case ENOSPC: return 28;
        case ESPIPE: return 29;
        case EROFS: return 30;
        case EMLINK: return 31;
        case EPIPE: return 32;
        case EDOM: return 33;
        case ERANGE: return 34;
        case EDEADLK: return 11;
        case ENAMETOOLONG: return 63;
        case ENOLCK: return 77;
        case ENOSYS: return 78;
        case ENOTEMPTY: return 66;
        case ELOOP: return 62;
        case ENOMSG: return 91;
        case EIDRM: return 90;
        case ENOSTR: return 99;
        case ENODATA: return 96;
        case ETIME: return 101;
        case ENOSR: return 98;
        case EREMOTE: return 71;
        case ENOLINK: return 97;
        case EPROTO: return 100;
        case EMULTIHOP: return 95;
        case EBADMSG: return 94;
        case EOVERFLOW: return 84;
        case EILSEQ: return 92;
        case EUSERS: return 68;
        case ENOTSOCK: return 38;
        case EDESTADDRREQ: return 39;
        case EMSGSIZE: return 40;
        case EPROTOTYPE: return 41;
        case ENOPROTOOPT: return 42;
        case EPROTONOSUPPORT: return 43;
        case ESOCKTNOSUPPORT: return 44;
        case ENOTSUP: return 45;
        case EPFNOSUPPORT: return 46;
        case EAFNOSUPPORT: return 47;
        case EADDRINUSE: return 48;
        case EADDRNOTAVAIL: return 49;
        case ENETDOWN: return 50;
        case ENETUNREACH: return 51;
        case ENETRESET: return 52;
        case ECONNABORTED: return 53;
        case ECONNRESET: return 54;
        case ENOBUFS: return 55;
        case EISCONN: return 56;
        case ENOTCONN: return 57;
        case ESHUTDOWN: return 58;
        case ETOOMANYREFS: return 59;
        case ETIMEDOUT: return 60;
        case ECONNREFUSED: return 61;
        case EHOSTDOWN: return 64;
        case EHOSTUNREACH: return 65;
        case EALREADY: return 37;
        case EINPROGRESS: return 36;
        case ESTALE: return 70;
        case EDQUOT: return 69;
        case ECANCELED: return 89;
        case EOWNERDEAD: return 105;
        case ENOTRECOVERABLE: return 104;
        default: return 5; /* Darwin EIO for Linux-only errnos */
    }
}

int darwin_to_linux_errno(int darwin_err) {
    switch (darwin_err) {
        case 0: return 0;
        case 1: return EPERM;
        case 2: return ENOENT;
        case 3: return ESRCH;
        case 4: return EINTR;
        case 5: return EIO;
        case 6: return ENXIO;
        case 7: return E2BIG;
        case 8: return ENOEXEC;
        case 9: return EBADF;
        case 10: return ECHILD;
        case 11: return EDEADLK;
        case 12: return ENOMEM;
        case 13: return EACCES;
        case 14: return EFAULT;
        case 15: return ENOTBLK;
        case 16: return EBUSY;
        case 17: return EEXIST;
        case 18: return EXDEV;
        case 19: return ENODEV;
        case 20: return ENOTDIR;
        case 21: return EISDIR;
        case 22: return EINVAL;
        case 23: return ENFILE;
        case 24: return EMFILE;
        case 25: return ENOTTY;
        case 26: return ETXTBSY;
        case 27: return EFBIG;
        case 28: return ENOSPC;
        case 29: return ESPIPE;
        case 30: return EROFS;
        case 31: return EMLINK;
        case 32: return EPIPE;
        case 33: return EDOM;
        case 34: return ERANGE;
        case 35: return EAGAIN;
        case 36: return EINPROGRESS;
        case 37: return EALREADY;
        case 38: return ENOTSOCK;
        case 39: return EDESTADDRREQ;
        case 40: return EMSGSIZE;
        case 41: return EPROTOTYPE;
        case 42: return ENOPROTOOPT;
        case 43: return EPROTONOSUPPORT;
        case 44: return ESOCKTNOSUPPORT;
        case 45: return ENOTSUP;
        case 46: return EPFNOSUPPORT;
        case 47: return EAFNOSUPPORT;
        case 48: return EADDRINUSE;
        case 49: return EADDRNOTAVAIL;
        case 50: return ENETDOWN;
        case 51: return ENETUNREACH;
        case 52: return ENETRESET;
        case 53: return ECONNABORTED;
        case 54: return ECONNRESET;
        case 55: return ENOBUFS;
        case 56: return EISCONN;
        case 57: return ENOTCONN;
        case 58: return ESHUTDOWN;
        case 59: return ETOOMANYREFS;
        case 60: return ETIMEDOUT;
        case 61: return ECONNREFUSED;
        case 62: return ELOOP;
        case 63: return ENAMETOOLONG;
        case 64: return EHOSTDOWN;
        case 65: return EHOSTUNREACH;
        case 66: return ENOTEMPTY;
        case 68: return EUSERS;
        case 69: return EDQUOT;
        case 70: return ESTALE;
        case 71: return EREMOTE;
        case 77: return ENOLCK;
        case 78: return ENOSYS;
        case 84: return EOVERFLOW;
        case 89: return ECANCELED;
        case 90: return EIDRM;
        case 91: return ENOMSG;
        case 92: return EILSEQ;
        case 94: return EBADMSG;
        case 95: return EMULTIHOP;
        case 96: return ENODATA;
        case 97: return ENOLINK;
        case 98: return ENOSR;
        case 99: return ENOSTR;
        case 100: return EPROTO;
        case 101: return ETIME;
        case 102: return EOPNOTSUPP;
        case 104: return ENOTRECOVERABLE;
        case 105: return EOWNERDEAD;
        default: return -1;
    }
}

int darwin_fail() {
    int e = linux_to_darwin_errno(errno);
    errno = e;
    return -1;
}

template <typename T>
T *darwin_fail_ptr() {
    int e = linux_to_darwin_errno(errno);
    errno = e;
    return nullptr;
}

bool set_darwin_einval() {
    errno = kDEINVAL;
    return false;
}

bool convert_open_flags(int flags, int &out) {
    auto u = static_cast<unsigned int>(flags);
    unsigned int accmode = u & 3u;
    if (accmode == 3u)
        return set_darwin_einval();
    constexpr unsigned int supported =
        0x0004u | // O_NONBLOCK
        0x0008u | // O_APPEND
        0x0080u | // O_SYNC
        0x0100u | // O_NOFOLLOW
        0x0200u | // O_CREAT
        0x0400u | // O_TRUNC
        0x0800u | // O_EXCL
        0x20000u | // O_NOCTTY
        0x100000u | // O_DIRECTORY
        0x200000u | // O_SYMLINK
        0x400000u | // O_DSYNC
        0x1000000u | // O_CLOEXEC
        0x3u; // O_ACCMODE
    if ((u & ~supported) != 0)
        return set_darwin_einval(); // includes O_NOFOLLOW_ANY, O_SHLOCK, O_EXEC, etc.

    out = 0;
    switch (accmode) {
        case 0: out |= O_RDONLY; break;
        case 1: out |= O_WRONLY; break;
        case 2: out |= O_RDWR; break;
    }
    if (u & 0x0004u) out |= O_NONBLOCK;
    if (u & 0x0008u) out |= O_APPEND;
    if (u & 0x0080u) out |= O_SYNC;
    if (u & 0x0100u) out |= O_NOFOLLOW;
    if (u & 0x0200u) out |= O_CREAT;
    if (u & 0x0400u) out |= O_TRUNC;
    if (u & 0x0800u) out |= O_EXCL;
    if (u & 0x20000u) out |= O_NOCTTY;
    if (u & 0x100000u) out |= O_DIRECTORY;
    // Darwin O_SYMLINK opens the symlink itself; approximate with O_NOFOLLOW.
    if (u & 0x200000u) out |= O_NOFOLLOW;
    if (u & 0x400000u) out |= O_DSYNC;
    if (u & 0x1000000u) out |= O_CLOEXEC;
    return true;
}

bool convert_setfl_flags(int flags, int &out) {
    auto u = static_cast<unsigned int>(flags);
    // Access-mode bits are ignored by F_SETFL on both platforms.
    constexpr unsigned int supported = 0x0004u | 0x0008u | 0x0080u | 0x400000u | 0x3u;
    if ((u & ~supported) != 0)
        return set_darwin_einval();
    out = 0;
    if (u & 0x0004u) out |= O_NONBLOCK;
    if (u & 0x0008u) out |= O_APPEND;
    if (u & 0x0080u) out |= O_SYNC;
    if (u & 0x400000u) out |= O_DSYNC;
    return true;
}

int linux_flags_to_darwin(int lflags) {
    auto u = static_cast<unsigned int>(lflags);
    int out = static_cast<int>(u & O_ACCMODE); // 0/1/2 match on both
    if (u & O_APPEND) out |= 0x0008;
    if (u & O_NONBLOCK) out |= 0x0004;
    if (u & O_SYNC) out |= 0x0080;
#ifdef O_DSYNC
    if ((u & O_DSYNC) && !(u & O_SYNC)) out |= 0x400000;
#endif
    return out;
}

bool convert_dirfd(int dirfd, int &out) {
    if (dirfd >= 0) {
        out = dirfd;
        return true;
    }
    if (dirfd == kDATFDCWD) {
        out = AT_FDCWD;
        return true;
    }
    errno = kDEBADF;
    return false;
}

bool convert_access_mode(int mode) {
    return (mode & ~7) == 0; // F_OK=0, X_OK=1, W_OK=2, R_OK=4 match on Linux
}

uint16_t convert_s_ifmt(uint32_t lmode) {
    switch (lmode & S_IFMT) {
        case S_IFIFO: return static_cast<uint16_t>(kD_IFIFO);
        case S_IFCHR: return static_cast<uint16_t>(kD_IFCHR);
        case S_IFDIR: return static_cast<uint16_t>(kD_IFDIR);
        case S_IFBLK: return static_cast<uint16_t>(kD_IFBLK);
        case S_IFREG: return static_cast<uint16_t>(kD_IFREG);
        case S_IFLNK: return static_cast<uint16_t>(kD_IFLNK);
        case S_IFSOCK: return static_cast<uint16_t>(kD_IFSOCK);
        default: return 0;
    }
}

int32_t convert_dev(dev_t ldev) {
    // Darwin dev_t: major in bits 24..31, minor in low 24 bits.
    unsigned int maj = static_cast<unsigned int>(major(ldev));
    unsigned int min = static_cast<unsigned int>(minor(ldev));
    return static_cast<int32_t>(((maj & 0xffu) << 24) | (min & 0xffffffu));
}

void fill_guest_stat(const struct stat &hs, guest_posix::GuestStat *out) {
    guest_posix::GuestStat g{};
    g.st_dev = convert_dev(hs.st_dev);
    g.st_mode = static_cast<uint16_t>(convert_s_ifmt(static_cast<uint32_t>(hs.st_mode)) |
                                      (static_cast<uint32_t>(hs.st_mode) & 07777u));
    g.st_nlink = static_cast<uint16_t>(hs.st_nlink);
    g.st_ino = static_cast<uint64_t>(hs.st_ino);
    g.st_uid = static_cast<uint32_t>(hs.st_uid);
    g.st_gid = static_cast<uint32_t>(hs.st_gid);
    g.st_rdev = convert_dev(hs.st_rdev);
    g.st_atimespec = {static_cast<int64_t>(hs.st_atim.tv_sec), static_cast<int64_t>(hs.st_atim.tv_nsec)};
    g.st_mtimespec = {static_cast<int64_t>(hs.st_mtim.tv_sec), static_cast<int64_t>(hs.st_mtim.tv_nsec)};
    g.st_ctimespec = {static_cast<int64_t>(hs.st_ctim.tv_sec), static_cast<int64_t>(hs.st_ctim.tv_nsec)};
    // Linux stat(2) lacks birthtime; report ctime as approximate birth time.
    g.st_birthtimespec = g.st_ctimespec;
    g.st_size = static_cast<int64_t>(hs.st_size);
    g.st_blocks = static_cast<int64_t>(hs.st_blocks);
    g.st_blksize = static_cast<int32_t>(hs.st_blksize);
    // st_flags, st_gen, st_lspare, st_qspare remain zero.
    *out = g;
}

uint8_t convert_dtype(unsigned int ltype) {
    switch (ltype) {
#ifdef DT_FIFO
        case DT_FIFO: return kDDT_FIFO;
#endif
#ifdef DT_CHR
        case DT_CHR: return kDDT_CHR;
#endif
#ifdef DT_DIR
        case DT_DIR: return kDDT_DIR;
#endif
#ifdef DT_BLK
        case DT_BLK: return kDDT_BLK;
#endif
#ifdef DT_REG
        case DT_REG: return kDDT_REG;
#endif
#ifdef DT_LNK
        case DT_LNK: return kDDT_LNK;
#endif
#ifdef DT_SOCK
        case DT_SOCK: return kDDT_SOCK;
#endif
        default: return kDDT_UNKNOWN;
    }
}

bool convert_clock_id(int clock_id, clockid_t &out) {
    switch (clock_id) {
        case 0: out = CLOCK_REALTIME; return true;              // CLOCK_REALTIME
        case 6: out = CLOCK_MONOTONIC; return true;             // CLOCK_MONOTONIC
        case 4: out = CLOCK_MONOTONIC_RAW; return true;         // CLOCK_MONOTONIC_RAW
        case 5: out = CLOCK_MONOTONIC_RAW; return true;         // CLOCK_MONOTONIC_RAW_APPROX (approx)
        case 8: out = CLOCK_MONOTONIC; return true;             // CLOCK_UPTIME_RAW (approx: CLOCK_MONOTONIC)
        case 9: out = CLOCK_MONOTONIC; return true;             // CLOCK_UPTIME_RAW_APPROX (approx)
        case 12: out = CLOCK_PROCESS_CPUTIME_ID; return true;   // CLOCK_PROCESS_CPUTIME_ID
        case 16: out = CLOCK_THREAD_CPUTIME_ID; return true;    // CLOCK_THREAD_CPUTIME_ID
        default: return false;
    }
}

void to_host_tm(const guest_posix::GuestTm &src, struct tm &dst) {
    dst = tm{};
    dst.tm_sec = src.tm_sec;
    dst.tm_min = src.tm_min;
    dst.tm_hour = src.tm_hour;
    dst.tm_mday = src.tm_mday;
    dst.tm_mon = src.tm_mon;
    dst.tm_year = src.tm_year;
    dst.tm_wday = src.tm_wday;
    dst.tm_yday = src.tm_yday;
    dst.tm_isdst = src.tm_isdst;
}

void from_host_tm(const struct tm &src, guest_posix::GuestTm &dst) {
    dst.tm_sec = src.tm_sec;
    dst.tm_min = src.tm_min;
    dst.tm_hour = src.tm_hour;
    dst.tm_mday = src.tm_mday;
    dst.tm_mon = src.tm_mon;
    dst.tm_year = src.tm_year;
    dst.tm_wday = src.tm_wday;
    dst.tm_yday = src.tm_yday;
    dst.tm_isdst = src.tm_isdst;
    // tm_zone points to host static/zone string storage, valid until tzset/time
    // updates just like Darwin's tm_zone pointer lifetime.
    dst.tm_gmtoff = static_cast<int64_t>(src.tm_gmtoff);
    dst.tm_zone = const_cast<char *>(src.tm_zone);
}

bool convert_utime_nsec(int64_t nsec, long &out) {
    if (nsec == kDUTIME_NOW) {
        out = UTIME_NOW;
        return true;
    }
    if (nsec == kDUTIME_OMIT) {
        out = UTIME_OMIT;
        return true;
    }
    if (nsec < 0 || nsec >= 1000000000)
        return false;
    out = static_cast<long>(nsec);
    return true;
}

} // namespace

namespace guest_posix {

struct GuestDir {
    DIR *host;
    GuestDirent entry;
};

int *wrap___error() {
    return &errno;
}

const char *wrap_strerror(int darwin_err) {
    int herr = darwin_to_linux_errno(darwin_err);
    if (herr < 0) {
        static thread_local char buf[64];
        std::snprintf(buf, sizeof(buf), "Unknown error: %d", darwin_err);
        return buf;
    }
    const char *msg = std::strerror(herr);
    if (!msg) {
        static thread_local char buf[64];
        std::snprintf(buf, sizeof(buf), "Unknown error: %d", darwin_err);
        return buf;
    }
    return msg;
}

int wrap_strerror_r(int errnum, char *buf, size_t buflen) {
    const char *msg = wrap_strerror(errnum);
    size_t len = std::strlen(msg);
    if (!buf || buflen == 0 || len >= buflen)
        return kDERANGE; // Darwin ERANGE = 34
    std::memcpy(buf, msg, len + 1);
    return 0;
}

void wrap_perror(const char *prefix) {
    int darwin_err = errno;
    const char *msg = wrap_strerror(darwin_err);
    if (prefix && *prefix) {
        std::fputs(prefix, stderr);
        std::fputs(": ", stderr);
    }
    std::fputs(msg, stderr);
    std::fputc('\n', stderr);
}

int wrap_open(const char *path, int flags, ...) {
    int lflags = 0;
    if (!convert_open_flags(flags, lflags))
        return -1;
    if (static_cast<unsigned int>(flags) & 0x0200u) {
        va_list ap;
        va_start(ap, flags);
        unsigned int mode = va_arg(ap, unsigned int);
        va_end(ap);
        int fd = ::open(path, lflags, static_cast<mode_t>(mode & 07777u));
        return fd < 0 ? darwin_fail() : fd;
    }
    int fd = ::open(path, lflags);
    return fd < 0 ? darwin_fail() : fd;
}

int wrap_openat(int dirfd, const char *path, int flags, ...) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    int lflags = 0;
    if (!convert_open_flags(flags, lflags))
        return -1;
    int fd = -1;
    if (static_cast<unsigned int>(flags) & 0x0200u) {
        va_list ap;
        va_start(ap, flags);
        unsigned int mode = va_arg(ap, unsigned int);
        va_end(ap);
        fd = ::openat(host_dirfd, path, lflags, static_cast<mode_t>(mode & 07777u));
    } else {
        fd = ::openat(host_dirfd, path, lflags);
    }
    return fd < 0 ? darwin_fail() : fd;
}

int wrap_creat(const char *path, uint32_t mode) {
    return wrap_open(path, 0x00000200 | 0x0001 | 0x00000400, static_cast<unsigned int>(mode & 07777u));
}

int wrap_close(int fd) {
    return ::close(fd) != 0 ? darwin_fail() : 0;
}

long wrap_read(int fd, void *buf, size_t count) {
    ssize_t n = ::read(fd, buf, count);
    return n < 0 ? darwin_fail() : static_cast<long>(n);
}

long wrap_write(int fd, const void *buf, size_t count) {
    ssize_t n = ::write(fd, buf, count);
    return n < 0 ? darwin_fail() : static_cast<long>(n);
}

long wrap_pread(int fd, void *buf, size_t count, int64_t offset) {
    ssize_t n = ::pread(fd, buf, count, static_cast<off_t>(offset));
    return n < 0 ? darwin_fail() : static_cast<long>(n);
}

long wrap_pwrite(int fd, const void *buf, size_t count, int64_t offset) {
    ssize_t n = ::pwrite(fd, buf, count, static_cast<off_t>(offset));
    return n < 0 ? darwin_fail() : static_cast<long>(n);
}

int64_t wrap_lseek(int fd, int64_t offset, int whence) {
    off_t r = ::lseek(fd, static_cast<off_t>(offset), whence);
    return r < 0 ? darwin_fail() : static_cast<int64_t>(r);
}

int wrap_fsync(int fd) {
    return ::fsync(fd) != 0 ? darwin_fail() : 0;
}

int wrap_ftruncate(int fd, int64_t length) {
    return ::ftruncate(fd, static_cast<off_t>(length)) != 0 ? darwin_fail() : 0;
}

int wrap_truncate(const char *path, int64_t length) {
    return ::truncate(path, static_cast<off_t>(length)) != 0 ? darwin_fail() : 0;
}

int wrap_unlink(const char *path) {
    return ::unlink(path) != 0 ? darwin_fail() : 0;
}

int wrap_unlinkat(int dirfd, const char *path, int flags) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    if ((flags & ~kDAT_REMOVEDIR) != 0)
        return (errno = kDEINVAL, -1);
    int lflags = (flags & kDAT_REMOVEDIR) ? AT_REMOVEDIR : 0;
    return ::unlinkat(host_dirfd, path, lflags) != 0 ? darwin_fail() : 0;
}

int wrap_rename(const char *oldpath, const char *newpath) {
    return ::rename(oldpath, newpath) != 0 ? darwin_fail() : 0;
}

int wrap_renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath) {
    int old_host = 0, new_host = 0;
    if (!convert_dirfd(olddirfd, old_host) || !convert_dirfd(newdirfd, new_host))
        return -1;
    return ::renameat(old_host, oldpath, new_host, newpath) != 0 ? darwin_fail() : 0;
}

int wrap_mkdir(const char *path, uint32_t mode) {
    return ::mkdir(path, static_cast<mode_t>(mode & 07777u)) != 0 ? darwin_fail() : 0;
}

int wrap_mkdirat(int dirfd, const char *path, uint32_t mode) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    return ::mkdirat(host_dirfd, path, static_cast<mode_t>(mode & 07777u)) != 0 ? darwin_fail() : 0;
}

int wrap_rmdir(const char *path) {
    return ::rmdir(path) != 0 ? darwin_fail() : 0;
}

int wrap_link(const char *oldpath, const char *newpath) {
    return ::link(oldpath, newpath) != 0 ? darwin_fail() : 0;
}

int wrap_symlink(const char *target, const char *linkpath) {
    return ::symlink(target, linkpath) != 0 ? darwin_fail() : 0;
}

long wrap_readlink(const char *path, char *buf, size_t bufsize) {
    ssize_t n = ::readlink(path, buf, bufsize);
    return n < 0 ? darwin_fail() : static_cast<long>(n);
}

long wrap_readlinkat(int dirfd, const char *path, char *buf, size_t bufsize) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    ssize_t n = ::readlinkat(host_dirfd, path, buf, bufsize);
    return n < 0 ? darwin_fail() : static_cast<long>(n);
}

char *wrap_realpath(const char *path, char *resolved) {
    // Use host-allocated realpath first so a 4096-byte host PATH_MAX can never
    // overflow a guest's 1024-byte (Darwin PATH_MAX) buffer.
    char *host = ::realpath(path, nullptr);
    if (!host)
        return darwin_fail_ptr<char>();
    if (!resolved)
        return host; // allocated with host malloc, released by guest free
    size_t len = std::strlen(host);
    if (len >= kDarwinPathMax) {
        std::free(host);
        errno = kDENAMETOOLONG;
        return nullptr;
    }
    std::memcpy(resolved, host, len + 1);
    std::free(host);
    return resolved;
}

char *wrap_getcwd(char *buf, size_t size) {
    char *r = ::getcwd(buf, size);
    return r ? r : darwin_fail_ptr<char>();
}

int wrap_chdir(const char *path) {
    return ::chdir(path) != 0 ? darwin_fail() : 0;
}

int wrap_fchdir(int fd) {
    return ::fchdir(fd) != 0 ? darwin_fail() : 0;
}

int wrap_access(const char *path, int mode) {
    if (!convert_access_mode(mode)) {
        errno = kDEINVAL;
        return -1;
    }
    return ::access(path, mode) != 0 ? darwin_fail() : 0;
}

int wrap_faccessat(int dirfd, const char *path, int mode, int flags) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    if (!convert_access_mode(mode) || (flags & ~kDAT_EACCESS) != 0) {
        errno = kDEINVAL;
        return -1;
    }
    int lflags = (flags & kDAT_EACCESS) ? AT_EACCESS : 0;
    return ::faccessat(host_dirfd, path, mode, lflags) != 0 ? darwin_fail() : 0;
}

int wrap_chmod(const char *path, uint32_t mode) {
    return ::chmod(path, static_cast<mode_t>(mode & 07777u)) != 0 ? darwin_fail() : 0;
}

int wrap_fchmod(int fd, uint32_t mode) {
    return ::fchmod(fd, static_cast<mode_t>(mode & 07777u)) != 0 ? darwin_fail() : 0;
}

int wrap_stat(const char *path, GuestStat *out) {
    struct stat hs;
    if (::stat(path, &hs) != 0)
        return darwin_fail();
    fill_guest_stat(hs, out);
    return 0;
}

int wrap_fstat(int fd, GuestStat *out) {
    struct stat hs;
    if (::fstat(fd, &hs) != 0)
        return darwin_fail();
    fill_guest_stat(hs, out);
    return 0;
}

int wrap_lstat(const char *path, GuestStat *out) {
    struct stat hs;
    if (::lstat(path, &hs) != 0)
        return darwin_fail();
    fill_guest_stat(hs, out);
    return 0;
}

int wrap_fstatat(int dirfd, const char *path, GuestStat *out, int flags) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    if ((flags & ~kDAT_SYMLINK_NOFOLLOW) != 0) {
        errno = kDEINVAL;
        return -1;
    }
    int lflags = (flags & kDAT_SYMLINK_NOFOLLOW) ? AT_SYMLINK_NOFOLLOW : 0;
    struct stat hs;
    if (::fstatat(host_dirfd, path, &hs, lflags) != 0)
        return darwin_fail();
    fill_guest_stat(hs, out);
    return 0;
}

int wrap_dup(int fd) {
    int r = ::dup(fd);
    return r < 0 ? darwin_fail() : r;
}

int wrap_dup2(int oldfd, int newfd) {
    int r = ::dup2(oldfd, newfd);
    return r < 0 ? darwin_fail() : r;
}

int wrap_pipe(int fds[2]) {
    return ::pipe(fds) != 0 ? darwin_fail() : 0;
}

int wrap_fcntl(int fd, int cmd, ...) {
    va_list ap;
    switch (cmd) {
        case 1: { // F_GETFD
            int r = ::fcntl(fd, F_GETFD);
            return r < 0 ? darwin_fail() : (r & FD_CLOEXEC);
        }
        case 2: { // F_SETFD
            va_start(ap, cmd);
            int arg = va_arg(ap, int);
            va_end(ap);
            int r = ::fcntl(fd, F_SETFD, arg & FD_CLOEXEC);
            return r < 0 ? darwin_fail() : 0;
        }
        case 3: { // F_GETFL
            int r = ::fcntl(fd, F_GETFL);
            return r < 0 ? darwin_fail() : linux_flags_to_darwin(r);
        }
        case 4: { // F_SETFL
            va_start(ap, cmd);
            int arg = va_arg(ap, int);
            va_end(ap);
            int lflags = 0;
            if (!convert_setfl_flags(arg, lflags))
                return -1;
            int r = ::fcntl(fd, F_SETFL, lflags);
            return r < 0 ? darwin_fail() : 0;
        }
        case 0: { // F_DUPFD
            va_start(ap, cmd);
            int arg = va_arg(ap, int);
            va_end(ap);
            int r = ::fcntl(fd, F_DUPFD, arg);
            return r < 0 ? darwin_fail() : r;
        }
        case 67: { // F_DUPFD_CLOEXEC (Darwin 67)
#ifdef F_DUPFD_CLOEXEC
            va_start(ap, cmd);
            int arg = va_arg(ap, int);
            va_end(ap);
            int r = ::fcntl(fd, F_DUPFD_CLOEXEC, arg);
            return r < 0 ? darwin_fail() : r;
#else
            errno = kDEINVAL;
            return -1;
#endif
        }
        default:
            errno = kDEINVAL;
            return -1;
    }
}

int wrap_isatty(int fd) {
    int r = ::isatty(fd);
    if (r == 1)
        return 1;
    if (errno != 0)
        (void)darwin_fail();
    return 0;
}

int wrap_getpid() { return static_cast<int>(::getpid()); }
int wrap_getppid() { return static_cast<int>(::getppid()); }
uint32_t wrap_getuid() { return static_cast<uint32_t>(::getuid()); }
uint32_t wrap_geteuid() { return static_cast<uint32_t>(::geteuid()); }
uint32_t wrap_getgid() { return static_cast<uint32_t>(::getgid()); }
uint32_t wrap_getegid() { return static_cast<uint32_t>(::getegid()); }
uint16_t wrap_umask(uint32_t mask) { return static_cast<uint16_t>(::umask(static_cast<mode_t>(mask))); }

void *wrap_fopen(const char *path, const char *mode) {
    FILE *f = std::fopen(path, mode);
    return f ? static_cast<void *>(f) : darwin_fail_ptr<void>();
}

int wrap_fclose(void *stream) {
    int r = std::fclose(static_cast<FILE *>(stream));
    return r != 0 ? darwin_fail() : 0;
}

int wrap_fflush(void *stream) {
    int r = std::fflush(static_cast<FILE *>(stream));
    return r != 0 ? darwin_fail() : 0;
}

size_t wrap_fread(void *ptr, size_t size, size_t nmemb, void *stream) {
    size_t r = std::fread(ptr, size, nmemb, static_cast<FILE *>(stream));
    if (r != nmemb && std::ferror(static_cast<FILE *>(stream)) && errno != 0)
        (void)darwin_fail();
    return r;
}

size_t wrap_fwrite(const void *ptr, size_t size, size_t nmemb, void *stream) {
    size_t r = std::fwrite(ptr, size, nmemb, static_cast<FILE *>(stream));
    if (r != nmemb && errno != 0)
        (void)darwin_fail();
    return r;
}

char *wrap_fgets(char *s, int size, void *stream) {
    char *r = std::fgets(s, size, static_cast<FILE *>(stream));
    if (!r && std::ferror(static_cast<FILE *>(stream)) && errno != 0)
        (void)darwin_fail();
    return r;
}

int wrap_fputs(const char *s, void *stream) {
    int r = std::fputs(s, static_cast<FILE *>(stream));
    return r == EOF ? darwin_fail() : r;
}

int wrap_fgetc(void *stream) {
    int r = std::fgetc(static_cast<FILE *>(stream));
    if (r == EOF && std::ferror(static_cast<FILE *>(stream)) && errno != 0)
        (void)darwin_fail();
    return r;
}

int wrap_fputc(int c, void *stream) {
    int r = std::fputc(c, static_cast<FILE *>(stream));
    return r == EOF ? darwin_fail() : r;
}

int wrap_feof(void *stream) { return std::feof(static_cast<FILE *>(stream)); }
int wrap_ferror(void *stream) { return std::ferror(static_cast<FILE *>(stream)); }
void wrap_clearerr(void *stream) { std::clearerr(static_cast<FILE *>(stream)); }

int wrap_fseek(void *stream, long offset, int whence) {
    int r = std::fseek(static_cast<FILE *>(stream), offset, whence);
    return r != 0 ? darwin_fail() : 0;
}

long wrap_ftell(void *stream) {
    long r = std::ftell(static_cast<FILE *>(stream));
    return r < 0 ? darwin_fail() : r;
}

void wrap_rewind(void *stream) { std::rewind(static_cast<FILE *>(stream)); }

int wrap_fileno(void *stream) {
    int r = fileno(static_cast<FILE *>(stream));
    return r < 0 ? darwin_fail() : r;
}

void *wrap_fdopen(int fd, const char *mode) {
    FILE *f = ::fdopen(fd, mode);
    return f ? static_cast<void *>(f) : darwin_fail_ptr<void>();
}

int wrap_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = std::vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    if (r < 0)
        (void)darwin_fail();
    return r;
}

GuestDir *wrap_opendir(const char *path) {
    DIR *h = ::opendir(path);
    if (!h)
        return darwin_fail_ptr<GuestDir>();
    GuestDir *g = new (std::nothrow) GuestDir{h, GuestDirent{}};
    if (!g) {
        int e = ENOMEM;
        ::closedir(h);
        errno = linux_to_darwin_errno(e);
        return nullptr;
    }
    return g;
}

GuestDir *wrap_fdopendir(int fd) {
    DIR *h = ::fdopendir(fd);
    if (!h)
        return darwin_fail_ptr<GuestDir>();
    GuestDir *g = new (std::nothrow) GuestDir{h, GuestDirent{}};
    if (!g) {
        int e = ENOMEM;
        ::closedir(h);
        errno = linux_to_darwin_errno(e);
        return nullptr;
    }
    return g;
}

GuestDirent *wrap_readdir(GuestDir *dir) {
    if (!dir || !dir->host) {
        errno = kDEBADF;
        return nullptr;
    }
    errno = 0;
    struct dirent *de = ::readdir(dir->host);
    if (!de) {
        int e = errno;
        errno = e != 0 ? linux_to_darwin_errno(e) : 0;
        return nullptr;
    }
    size_t len = std::strlen(de->d_name);
    if (len >= sizeof(GuestDirent::d_name)) {
        errno = kDENAMETOOLONG;
        return nullptr;
    }
    long seekoff = ::telldir(dir->host);
    GuestDirent out{};
    out.d_ino = static_cast<uint64_t>(de->d_ino);
    out.d_seekoff = static_cast<uint64_t>(seekoff);
    // XNU DIRENT_LEN(namelen) for 64-bit dirent:
    // ((sizeof(dirent) + (namlen + 1) - 1024 + 3) & ~3) == ((namlen + 28) & ~3).
    size_t reclen = (len + 28u) & ~size_t(3);
    if (reclen > sizeof(GuestDirent))
        reclen = sizeof(GuestDirent);
    out.d_reclen = static_cast<uint16_t>(reclen);
    out.d_namlen = static_cast<uint16_t>(len);
    out.d_type = convert_dtype(static_cast<unsigned int>(de->d_type));
    std::memcpy(out.d_name, de->d_name, len + 1);
    dir->entry = out;
    return &dir->entry;
}

int wrap_closedir(GuestDir *dir) {
    if (!dir || !dir->host) {
        errno = kDEBADF;
        return -1;
    }
    DIR *h = dir->host;
    dir->host = nullptr;
    int rc = ::closedir(h);
    int saved = errno;
    delete dir;
    if (rc != 0) {
        errno = linux_to_darwin_errno(saved);
        return -1;
    }
    return 0;
}

void wrap_rewinddir(GuestDir *dir) {
    if (dir && dir->host)
        ::rewinddir(dir->host);
}

int64_t wrap_time(int64_t *tloc) {
    static_assert(sizeof(time_t) == 8, "LP64 time_t");
    time_t t = ::time(nullptr);
    if (t == static_cast<time_t>(-1))
        return darwin_fail();
    if (tloc)
        *tloc = static_cast<int64_t>(t);
    return static_cast<int64_t>(t);
}

int wrap_gettimeofday(GuestTimeval *tv, void *tz) {
    (void)tz; // Darwin ignores timezone arg on modern kernels
    struct timeval htv{};
    if (::gettimeofday(&htv, nullptr) != 0)
        return darwin_fail();
    if (tv) {
        tv->tv_sec = static_cast<int64_t>(htv.tv_sec);
        tv->tv_usec = static_cast<int32_t>(htv.tv_usec);
    }
    return 0;
}

int wrap_clock_gettime(int clock_id, GuestTimespec *tp) {
    clockid_t hclk;
    if (!convert_clock_id(clock_id, hclk)) {
        errno = kDEINVAL;
        return -1;
    }
    struct timespec hts{};
    if (::clock_gettime(hclk, &hts) != 0)
        return darwin_fail();
    if (tp) {
        tp->tv_sec = static_cast<int64_t>(hts.tv_sec);
        tp->tv_nsec = static_cast<int64_t>(hts.tv_nsec);
    }
    return 0;
}

int wrap_clock_getres(int clock_id, GuestTimespec *tp) {
    clockid_t hclk;
    if (!convert_clock_id(clock_id, hclk)) {
        errno = kDEINVAL;
        return -1;
    }
    struct timespec hts{};
    if (::clock_getres(hclk, &hts) != 0)
        return darwin_fail();
    if (tp) {
        tp->tv_sec = static_cast<int64_t>(hts.tv_sec);
        tp->tv_nsec = static_cast<int64_t>(hts.tv_nsec);
    }
    return 0;
}

int wrap_nanosleep(const GuestTimespec *req, GuestTimespec *rem) {
    if (!req) {
        errno = kDEINVAL;
        return -1;
    }
    struct timespec hrs{};
    struct timespec hrem{};
    hrs.tv_sec = static_cast<time_t>(req->tv_sec);
    hrs.tv_nsec = static_cast<long>(req->tv_nsec);
    int rc = ::nanosleep(&hrs, rem ? &hrem : nullptr);
    if (rc != 0) {
        int saved = errno;
        if (rem && saved == EINTR) {
            rem->tv_sec = static_cast<int64_t>(hrem.tv_sec);
            rem->tv_nsec = static_cast<int64_t>(hrem.tv_nsec);
        }
        errno = linux_to_darwin_errno(saved);
        return -1;
    }
    return 0;
}

int wrap_usleep(uint32_t usec) {
    return ::usleep(static_cast<useconds_t>(usec)) != 0 ? darwin_fail() : 0;
}

uint32_t wrap_sleep(uint32_t seconds) {
    return static_cast<uint32_t>(::sleep(static_cast<unsigned int>(seconds)));
}

int wrap_utimes(const char *path, const GuestTimeval *times) {
    struct timeval htv[2]{};
    if (times) {
        htv[0].tv_sec = static_cast<time_t>(times[0].tv_sec);
        htv[0].tv_usec = static_cast<suseconds_t>(times[0].tv_usec);
        htv[1].tv_sec = static_cast<time_t>(times[1].tv_sec);
        htv[1].tv_usec = static_cast<suseconds_t>(times[1].tv_usec);
    }
    return ::utimes(path, times ? htv : nullptr) != 0 ? darwin_fail() : 0;
}

int wrap_utimensat(int dirfd, const char *path, const GuestTimespec *times, int flags) {
    int host_dirfd = 0;
    if (!convert_dirfd(dirfd, host_dirfd))
        return -1;
    if ((flags & ~kDAT_SYMLINK_NOFOLLOW) != 0) {
        errno = kDEINVAL;
        return -1;
    }
    int lflags = (flags & kDAT_SYMLINK_NOFOLLOW) ? AT_SYMLINK_NOFOLLOW : 0;
    struct timespec hts[2]{};
    if (times) {
        for (int i = 0; i < 2; ++i) {
            hts[i].tv_sec = static_cast<time_t>(times[i].tv_sec);
            if (!convert_utime_nsec(times[i].tv_nsec, hts[i].tv_nsec)) {
                errno = kDEINVAL;
                return -1;
            }
        }
    }
    return ::utimensat(host_dirfd, path, times ? hts : nullptr, lflags) != 0 ? darwin_fail() : 0;
}

GuestTm *wrap_localtime_r(const int64_t *timep, GuestTm *result) {
    if (!timep || !result) {
        errno = kDEINVAL;
        return nullptr;
    }
    time_t t = static_cast<time_t>(*timep);
    struct tm htm{};
    if (!::localtime_r(&t, &htm))
        return darwin_fail_ptr<GuestTm>();
    from_host_tm(htm, *result);
    return result;
}

GuestTm *wrap_gmtime_r(const int64_t *timep, GuestTm *result) {
    if (!timep || !result) {
        errno = kDEINVAL;
        return nullptr;
    }
    time_t t = static_cast<time_t>(*timep);
    struct tm htm{};
    if (!::gmtime_r(&t, &htm))
        return darwin_fail_ptr<GuestTm>();
    from_host_tm(htm, *result);
    return result;
}

void wrap_tzset() {
    ::tzset();
}

int64_t wrap_mktime(GuestTm *tm) {
    if (!tm)
        return darwin_fail();
    struct tm htm{};
    to_host_tm(*tm, htm);
    time_t r = ::mktime(&htm);
    from_host_tm(htm, *tm);
    return static_cast<int64_t>(r);
}

int64_t wrap_timegm(GuestTm *tm) {
    if (!tm)
        return darwin_fail();
    struct tm htm{};
    to_host_tm(*tm, htm);
    time_t r = ::timegm(&htm);
    from_host_tm(htm, *tm);
    return static_cast<int64_t>(r);
}

double wrap_difftime(int64_t time1, int64_t time0) {
    return ::difftime(static_cast<time_t>(time1), static_cast<time_t>(time0));
}

size_t wrap_strftime(char *s, size_t max, const char *fmt, const GuestTm *tm) {
    if (!tm) {
        errno = kDEINVAL;
        return 0;
    }
    struct tm htm{};
    to_host_tm(*tm, htm);
    return ::strftime(s, max, fmt, &htm);
}

void *wrap_realloc(void *ptr, size_t size) {
    void *r = std::realloc(ptr, size);
    if (!r && size != 0)
        return darwin_fail_ptr<void>();
    return r;
}

int wrap_posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (!memptr || alignment < sizeof(void *) || (alignment & (alignment - 1)) != 0)
        return kDEINVAL; // POSIX: return error number, do not set errno
    void *p = nullptr;
    int rc = ::posix_memalign(&p, alignment, size);
    if (rc != 0)
        return rc == ENOMEM ? kDENOMEM : kDEINVAL;
    *memptr = p;
    return 0;
}

void *wrap_memmove(void *dst, const void *src, size_t n) { return std::memmove(dst, src, n); }
void *wrap_memchr(const void *s, int c, size_t n) { return const_cast<void *>(std::memchr(s, c, n)); }
char *wrap_strcpy(char *dst, const char *src) { return std::strcpy(dst, src); }
char *wrap_strncpy(char *dst, const char *src, size_t n) { return std::strncpy(dst, src, n); }
char *wrap_strcat(char *dst, const char *src) { return std::strcat(dst, src); }
char *wrap_strncat(char *dst, const char *src, size_t n) { return std::strncat(dst, src, n); }
int wrap_strncmp(const char *a, const char *b, size_t n) { return std::strncmp(a, b, n); }
int wrap_strcasecmp(const char *a, const char *b) { return ::strcasecmp(a, b); }
int wrap_strncasecmp(const char *a, const char *b, size_t n) { return ::strncasecmp(a, b, n); }
char *wrap_strchr(const char *s, int c) { return const_cast<char *>(std::strchr(s, c)); }
char *wrap_strrchr(const char *s, int c) { return const_cast<char *>(std::strrchr(s, c)); }
char *wrap_strstr(const char *haystack, const char *needle) { return const_cast<char *>(std::strstr(haystack, needle)); }
size_t wrap_strspn(const char *s, const char *accept) { return std::strspn(s, accept); }
size_t wrap_strcspn(const char *s, const char *reject) { return std::strcspn(s, reject); }
char *wrap_strpbrk(const char *s, const char *accept) { return const_cast<char *>(std::strpbrk(s, accept)); }
char *wrap_strtok(char *str, const char *delim) { return std::strtok(str, delim); }
char *wrap_strtok_r(char *str, const char *delim, char **saveptr) { return ::strtok_r(str, delim, saveptr); }

char *wrap_strdup(const char *s) {
    char *r = ::strdup(s);
    return r ? r : darwin_fail_ptr<char>();
}

char *wrap_strndup(const char *s, size_t n) {
    char *r = ::strndup(s, n);
    return r ? r : darwin_fail_ptr<char>();
}

size_t wrap_strlen(const char *s) { return std::strlen(s); }
size_t wrap_strnlen(const char *s, size_t max) { return ::strnlen(s, max); }

char *wrap_getenv(const char *name) { return std::getenv(name); }

int wrap_setenv(const char *name, const char *value, int overwrite) {
    return ::setenv(name, value, overwrite) != 0 ? darwin_fail() : 0;
}

int wrap_unsetenv(const char *name) {
    return ::unsetenv(name) != 0 ? darwin_fail() : 0;
}

int wrap_putenv(char *string) {
    return ::putenv(string) != 0 ? darwin_fail() : 0;
}

void wrap_qsort(void *base, size_t nmemb, size_t size,
                int (*compar)(const void *, const void *)) {
    std::qsort(base, nmemb, size, compar);
}

void *wrap_bsearch(const void *key, const void *base, size_t nmemb, size_t size,
                   int (*compar)(const void *, const void *)) {
    return const_cast<void *>(std::bsearch(key, base, nmemb, size, compar));
}

int wrap_abs(int x) { return std::abs(x); }
long wrap_labs(long x) { return std::labs(x); }
long long wrap_llabs(long long x) { return std::llabs(x); }

long wrap_strtol(const char *nptr, char **endptr, int base) {
    int saved = errno;
    errno = 0;
    long r = std::strtol(nptr, endptr, base);
    int e = errno;
    errno = e != 0 ? linux_to_darwin_errno(e) : saved;
    return r;
}

long long wrap_strtoll(const char *nptr, char **endptr, int base) {
    int saved = errno;
    errno = 0;
    long long r = std::strtoll(nptr, endptr, base);
    int e = errno;
    errno = e != 0 ? linux_to_darwin_errno(e) : saved;
    return r;
}

unsigned long wrap_strtoul(const char *nptr, char **endptr, int base) {
    int saved = errno;
    errno = 0;
    unsigned long r = std::strtoul(nptr, endptr, base);
    int e = errno;
    errno = e != 0 ? linux_to_darwin_errno(e) : saved;
    return r;
}

unsigned long long wrap_strtoull(const char *nptr, char **endptr, int base) {
    int saved = errno;
    errno = 0;
    unsigned long long r = std::strtoull(nptr, endptr, base);
    int e = errno;
    errno = e != 0 ? linux_to_darwin_errno(e) : saved;
    return r;
}

double wrap_strtod(const char *nptr, char **endptr) {
    int saved = errno;
    errno = 0;
    double r = std::strtod(nptr, endptr);
    int e = errno;
    errno = e != 0 ? linux_to_darwin_errno(e) : saved;
    return r;
}

uint32_t wrap_arc4random() {
    uint32_t v = 0;
    while (::getentropy(&v, sizeof(v)) != 0) {
    }
    return v;
}

void wrap_arc4random_buf(void *buf, size_t n) {
    auto *p = static_cast<char *>(buf);
    while (n > 0) {
        size_t chunk = n > 256 ? 256 : n; // glibc getentropy accepts <= 256 bytes
        if (::getentropy(p, chunk) != 0)
            return;
        p += chunk;
        n -= chunk;
    }
}

uint32_t wrap_arc4random_uniform(uint32_t upper_bound) {
    if (upper_bound < 2)
        return 0;
    uint32_t min = (0u - upper_bound) % upper_bound;
    uint32_t r = 0;
    do {
        r = wrap_arc4random();
    } while (r < min);
    return r % upper_bound;
}

int wrap_getentropy(void *buffer, size_t length) {
    if (length > 256) {
        errno = kDEIO; // Darwin getentropy returns EIO for >256 bytes
        return -1;
    }
    if (::getentropy(buffer, length) != 0)
        return darwin_fail();
    return 0;
}

} // namespace guest_posix
