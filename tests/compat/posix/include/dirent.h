#pragma once
#include <sys/types.h>
#include <darwin_constants.h>

struct dirent {
    uint64_t d_ino;
    uint64_t d_seekoff;
    uint16_t d_reclen;
    uint16_t d_namlen;
    uint8_t d_type;
    char d_name[1024];
};

typedef struct guest_test_dir DIR;
DIR *opendir(const char *);
DIR *fdopendir(int);
struct dirent *readdir(DIR *);
int closedir(DIR *);
void rewinddir(DIR *);

struct dirent *readdir_inode64_symbol(DIR *) __asm__("_readdir$INODE64");
DIR *opendir_inode64_symbol(const char *) __asm__("_opendir$INODE64");
