static int saved_argc, noarg_calls;
static char **saved_argv, **saved_envp, **saved_apple;

__attribute__((constructor)) static void capture(int argc, char **argv, char **envp, char **apple)
{
    saved_argc = argc;
    saved_argv = argv;
    saved_envp = envp;
    saved_apple = apple;
}

__attribute__((constructor)) static void noarg(void)
{
    ++noarg_calls;
}

int same_args(int argc, char **argv, char **envp, char **apple)
{
    return noarg_calls == 1 && saved_argc == argc && saved_argv == argv &&
           saved_envp == envp && saved_apple == apple;
}
