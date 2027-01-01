#ifdef TINY_DECOY
int delta = 900;
#else
int delta = 7;
#endif
static int *volatile ptr = &delta; // pointer rebased inside the dylib

#ifdef MISSING_IMPORT
extern int optional(void);
int unused(void)
{
    return optional();
}
#endif

int plus(int x)
{
    return x + *ptr;
}
