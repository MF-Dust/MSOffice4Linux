#include <stdio.h>
#include <dlfcn.h>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    dlerror();
    void *h = dlopen(argv[1], RTLD_NOW);
    const char *err = h ? NULL : dlerror();
    printf("dlopen_handle_nonnull=%d\n", h != NULL);
    printf("dlerror=%s\n", err ? err : "(none)");
    fflush(stdout);
    if (h) dlclose(h);
    return h ? 0 : 1;
}
