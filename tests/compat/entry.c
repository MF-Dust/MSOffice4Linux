#include <stdio.h>
#include <string.h>

static const char *volatile message = "rebased"; // pointer in __DATA
static unsigned char zeroes[8192];              // zero-fill beyond the file
extern int optional(void) __attribute__((weak_import));
extern void bzero(void *, size_t);
extern void __bzero(void *, size_t);

int main(int argc, char **argv, char **envp)
{
    if (argc != 2 || strcmp(argv[1], "文档 #1") || argv[argc] || !envp || optional)
        return 1;
    for (unsigned i = 0; i < sizeof(zeroes); ++i)
        if (zeroes[i])
            return 2;
    memset(zeroes, 42, sizeof(zeroes));
    bzero(zeroes + 1, 13);
    __bzero(zeroes + 15, 648);
    // A zero count must leave the leading guard byte untouched.
    size_t empty = 0;
    bzero(zeroes, empty);
    __bzero(zeroes, empty);
    for (unsigned i = 0; i < sizeof(zeroes); ++i)
        if (zeroes[i] != ((i >= 1 && i < 14) || (i >= 15 && i < 663) ? 0 : 42))
            return 3;
    printf("ENTRY_OK %s\n", message);
    return 37;
}
