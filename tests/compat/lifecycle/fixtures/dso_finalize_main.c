#include <stdio.h>

extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);
extern void __cxa_finalize(void *dso);

extern int dso_a_global1, dso_a_global2, dso_b_global1;

static void tagged(void *arg) {
    long v = (long)arg;
    const char *name = "?";
    switch (v) {
    case 1: name = "A1"; break;
    case 2: name = "A2"; break;
    case 3: name = "A3"; break;
    case 10: name = "B1"; break;
    case 11: name = "B2"; break;
    case 20: name = "AX"; break;
    case 30: name = "NUL"; break;
    }
    printf("%s\n", name);
}

int main(void) {
    void *da = (void *)&dso_a_global1;
    void *da2 = (void *)&dso_a_global2; // same image, different exact token
    void *db = (void *)&dso_b_global1;

    __cxa_atexit(tagged, (void *)1, da);   // A1
    __cxa_atexit(tagged, (void *)10, db);  // B1
    __cxa_atexit(tagged, (void *)2, da);   // A2
    __cxa_atexit(tagged, (void *)11, db);  // B2
    __cxa_atexit(tagged, (void *)3, da);   // A3
    __cxa_atexit(tagged, (void *)20, da2); // AX (different dso pointer)
    __cxa_atexit(tagged, (void *)30, 0);   // NUL (NULL dso)

    printf("PRE\n");
    __cxa_finalize(da);
    printf("MID\n");
    __cxa_finalize(da); // repeated finalize must not repeat
    __cxa_finalize(db); // selective on B now; da already empty
    printf("END_MAIN\n");
    return 0;
}
