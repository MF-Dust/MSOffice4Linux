#include <stdio.h>
#include <string.h>

static const char *volatile message = "rebased"; // pointer in __DATA
static unsigned char zeroes[8192];              // zero-fill beyond the file
extern int optional(void) __attribute__((weak_import));

int main(int argc, char **argv, char **envp)
{
    if (argc != 2 || strcmp(argv[1], "文档 #1") || argv[argc] || !envp || optional)
        return 1;
    for (unsigned i = 0; i < sizeof(zeroes); ++i)
        if (zeroes[i])
            return 2;
    printf("ENTRY_OK %s\n", message);
    return 37;
}
