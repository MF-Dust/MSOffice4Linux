// Minimal zlib ABI declarations matching the macOS SDK (1.2.12 headers) on LP64.
#ifndef COMMONLIB_MIN_ZLIB_H
#define COMMONLIB_MIN_ZLIB_H

#ifndef offsetof
#define offsetof(t, m) __builtin_offsetof(t, m)
#endif

// SDK zlib.h version macros (guests built against the macOS SDK pass these to
// deflateInit_/inflateInit_; zlib only checks version[0] and sizeof(z_stream)).
#define ZLIB_VERSION "1.2.12"
#define ZLIB_VERNUM 0x12c0

#define Z_NO_FLUSH 0
#define Z_PARTIAL_FLUSH 1
#define Z_SYNC_FLUSH 2
#define Z_FULL_FLUSH 3
#define Z_FINISH 4
#define Z_BLOCK 5
#define Z_TREES 6

#define Z_OK 0
#define Z_STREAM_END 1
#define Z_NEED_DICT 2
#define Z_ERRNO (-1)
#define Z_STREAM_ERROR (-2)
#define Z_DATA_ERROR (-3)
#define Z_MEM_ERROR (-4)
#define Z_BUF_ERROR (-5)
#define Z_VERSION_ERROR (-6)

#define Z_NO_COMPRESSION 0
#define Z_BEST_SPEED 1
#define Z_BEST_COMPRESSION 9
#define Z_DEFAULT_COMPRESSION (-1)

#define Z_FILTERED 1
#define Z_HUFFMAN_ONLY 2
#define Z_RLE 3
#define Z_FIXED 4
#define Z_DEFAULT_STRATEGY 0

#define Z_BINARY 0
#define Z_TEXT 1
#define Z_ASCII Z_TEXT
#define Z_UNKNOWN 2
#define Z_DEFLATED 8
#define MAX_WBITS 15
#define DEF_MEM_LEVEL 8
#define MAX_MEM_LEVEL 9

typedef void *(*cl_zalloc_func)(void *, unsigned int, unsigned int);
typedef void (*cl_zfree_func)(void *, void *);

typedef struct z_stream_s {
    const unsigned char *next_in;
    unsigned int avail_in;
    unsigned long total_in;

    unsigned char *next_out;
    unsigned int avail_out;
    unsigned long total_out;

    char *msg;
    void *state;

    cl_zalloc_func zalloc;
    cl_zfree_func zfree;
    void *opaque;

    int data_type;
    unsigned long adler;
    unsigned long reserved;
} z_stream;

_Static_assert(sizeof(z_stream) == 112, "z_stream size");
_Static_assert(offsetof(z_stream, next_in) == 0, "next_in");
_Static_assert(offsetof(z_stream, avail_in) == 8, "avail_in");
_Static_assert(offsetof(z_stream, total_in) == 16, "total_in");
_Static_assert(offsetof(z_stream, next_out) == 24, "next_out");
_Static_assert(offsetof(z_stream, avail_out) == 32, "avail_out");
_Static_assert(offsetof(z_stream, total_out) == 40, "total_out");
_Static_assert(offsetof(z_stream, msg) == 48, "msg");
_Static_assert(offsetof(z_stream, state) == 56, "state");
_Static_assert(offsetof(z_stream, zalloc) == 64, "zalloc");
_Static_assert(offsetof(z_stream, zfree) == 72, "zfree");
_Static_assert(offsetof(z_stream, opaque) == 80, "opaque");
_Static_assert(offsetof(z_stream, data_type) == 88, "data_type");
_Static_assert(offsetof(z_stream, adler) == 96, "adler");
_Static_assert(offsetof(z_stream, reserved) == 104, "reserved");

unsigned long adler32(unsigned long adler, const unsigned char *buf, unsigned int len);
unsigned long crc32(unsigned long crc, const unsigned char *buf, unsigned int len);
int compress(unsigned char *dest, unsigned long *destLen, const unsigned char *source, unsigned long sourceLen);
int compress2(unsigned char *dest, unsigned long *destLen, const unsigned char *source, unsigned long sourceLen, int level);
int uncompress(unsigned char *dest, unsigned long *destLen, const unsigned char *source, unsigned long sourceLen);
unsigned long compressBound(unsigned long sourceLen);
const char *zlibVersion(void);
unsigned long zlibCompileFlags(void);

int deflateInit_(z_stream *strm, int level, const char *version, int stream_size);
int deflateInit2_(z_stream *strm, int level, int method, int windowBits, int memLevel, int strategy, const char *version, int stream_size);
int deflate(z_stream *strm, int flush);
int deflateEnd(z_stream *strm);
int deflateReset(z_stream *strm);
int deflateParams(z_stream *strm, int level, int strategy);
int deflateTune(z_stream *strm, int good_length, int max_lazy, int nice_length, int max_chain);
unsigned long deflateBound(z_stream *strm, unsigned long sourceLen);

int inflateInit_(z_stream *strm, const char *version, int stream_size);
int inflateInit2_(z_stream *strm, int windowBits, const char *version, int stream_size);
int inflate(z_stream *strm, int flush);
int inflateEnd(z_stream *strm);
int inflateReset(z_stream *strm);

void *gzopen(const char *path, const char *mode);
int gzread(void *file, void *buf, unsigned int len);
int gzwrite(void *file, const void *buf, unsigned int len);
int gzclose(void *file);
const char *gzerror(void *file, int *errnum);
int gzflush(void *file, int flush);
int gzeof(void *file);
long gzseek(void *file, long offset, int whence);

#endif
