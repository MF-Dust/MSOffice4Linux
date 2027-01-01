#include <stdio.h>

#ifdef VALUE
#ifdef STRONG
#define DEF
#else
#define DEF __attribute__((weak))
#endif
DEF int state[2] = {VALUE, VALUE + 1};
DEF int pick(void) { return VALUE; }
#else
extern int state[2], pick(void);
#endif

// Force pointer fixups as well as GOT accesses and calls through stubs.
static int (*volatile saved_fn)(void) = pick;
static int *volatile saved_data = &state[1];

#ifdef PROBE
__attribute__((constructor)) static void init(void)
{
    fprintf(stderr, "CTOR_RAN %d %d %d\n", pick(), saved_fn(), *saved_data);
    ++*saved_data;
}

int PROBE(int (*fn)(void), int *data)
{
    return fn == pick && fn == saved_fn && data == state && data + 1 == saved_data;
}
#else
extern int probe_a(int (*)(void), int *), probe_b(int (*)(void), int *);

int main(void)
{
#ifdef ABSENT
    fprintf(stderr, "MAIN_RAN absent\n");
    return saved_fn != 0 || saved_data != 0;
#else
    fprintf(stderr, "MAIN_RAN %d %d %d\n", pick(), state[0], state[1]);
    return saved_fn != pick || saved_data != state + 1 ||
           !probe_a(pick, state) || !probe_b(pick, state);
#endif
}
#endif
