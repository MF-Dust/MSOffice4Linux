#include <stdio.h>
#include <string.h>

extern int same_args(int, char **, char **, char **);
static int checked;

__attribute__((constructor)) static void check(int argc, char **argv, char **envp, char **apple)
{
    if (same_args(argc, argv, envp, apple) && argc == 3 && argv && argv[0] &&
        !strcmp(argv[0], "./launch") && !strcmp(argv[1], "文档 #1") &&
        !strcmp(argv[2], "two words") && !argv[argc] && envp && envp[0] &&
        !strcmp(envp[0], "INIT_TEST=来宾 参数") && !envp[1] &&
        apple && apple[0] == argv[0] && !apple[1])
        ++checked;
}

// Use an explicit LC_MAIN entry: hosted C restricts the signature of main.
int abi_main(int argc, char **argv, char **envp, char **apple)
{
    if (checked != 1 || !same_args(argc, argv, envp, apple))
        return 1;
    printf("INIT_ABI_OK\n");
    return 37;
}
