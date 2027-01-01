// D11 guest fixture: Blocks capture, Block_copy/release, __block, nested blocks,
// global blocks, concurrent refcount stress, and UTF-8/malloc lifetime.
#include "darwin_thread.h"
#include "Block.h"
#include "Block_private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "blocks FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

typedef int (^IntBlock)(int);
typedef int (^ZeroIntBlock)(void);
typedef void (^VoidBlock)(void);

static IntBlock make_adder(int base) {
    int captured = base * 3; // stack local, captured by value
    return Block_copy(^(int v) { return captured + v; }); // survives stack frame
}

static IntBlock make_nested(int seed) {
    __block int counter = seed;
    IntBlock inner = Block_copy(^(int v) { counter += v; return counter; });
    IntBlock outer = Block_copy(^(int v) { return inner(v) + inner(v + 1); });
    Block_release(inner); // outer holds its own copy/reference to inner
    return outer;
}

static IntBlock g_shared_block = 0;

static pthread_mutex_t cb_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cb_cv = PTHREAD_COND_INITIALIZER;
static int cb_arrived = 0;
static int cb_go = 0;
static int cb_errors = 0;

static void *blk_stress_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&cb_mu);
    cb_arrived++;
    pthread_cond_broadcast(&cb_cv);
    while (!cb_go)
        pthread_cond_wait(&cb_cv, &cb_mu);
    pthread_mutex_unlock(&cb_mu);

    for (int i = 0; i < 3000; ++i) {
        IntBlock c = Block_copy(g_shared_block); // concurrent atomic retain
        int v = c(i & 7);
        if (v != (i & 7) * 5 + 1) {
            __sync_add_and_fetch(&cb_errors, 1);
        }
        Block_release(c); // concurrent atomic release (not last ref overall)
    }
    return 0;
}

static int g_stack_helper_val = 0;

int main(void) {
    // 1. Stack block captures local int value and is directly callable
    int x = 40;
    int (^stack_b)(void) = ^{ return x + 2; };
    CHECK(stack_b() == 42, 10);

    // 2. Block_copy of stack block remains valid after defining function returns
    IntBlock add7 = make_adder(7); // base*3 = 21, + v
    x = 0; // clobber caller stack area
    volatile int pad[256];
    for (int i = 0; i < 256; ++i) pad[i] = i; // overwrite former stack bytes
    (void)pad;
    CHECK(add7(5) == 26, 11);
    CHECK(add7(0) == 21, 12);
    Block_release(add7);

    // 3. __block shared storage: two copied blocks share the same byref storage
    __block int shared = 10;
    VoidBlock inc = Block_copy(^{ shared += 5; });
    ZeroIntBlock get = Block_copy(^{ return shared * 2; });
    inc();
    inc();
    CHECK(get() == 40, 13); // inc saw shared=20 (10->15->20), not stale snapshot
    shared = 100; // direct mutation of __block variable visible to blocks
    CHECK(get() == 200, 14);
    Block_release(inc);
    Block_release(get);

    // 4. Nested block capture (Block_object_assign/dispose for BLOCK_FIELD_IS_BLOCK)
    IntBlock nested = make_nested(10);
    // counter starts 10. call1 inner(1)->11, inner(2)->13 => 24
    CHECK(nested(1) == 24, 15);
    // counter now 13. call2 inner(2)->15, inner(3)->18 => 33
    CHECK(nested(2) == 33, 16);
    Block_release(nested);

    // 5. Global block: Block_copy returns identical pointer, release safe
    IntBlock g = ^(int v) { return v * 2 + 1; }; // non-capturing -> global block
    struct Block_layout *gl = (struct Block_layout *)g;
    CHECK((gl->flags & BLOCK_IS_GLOBAL) != 0, 17);
    void *gc = Block_copy(g);
    CHECK(gc == (void *)g, 18);
    Block_release(g);
    CHECK(g(20) == 41, 19);

    // 6. Concurrent Block_copy / Block_release / invoke on one shared heap block
    g_shared_block = Block_copy(^(int v) { return v * 5 + 1; });
    CHECK(g_shared_block != 0, 20);
    pthread_t ts[8];
    for (int i = 0; i < 8; ++i)
        CHECK(pthread_create(&ts[i], 0, blk_stress_worker, (void *)(intptr_t)i) == 0, 21);
    pthread_mutex_lock(&cb_mu);
    while (cb_arrived < 8)
        pthread_cond_wait(&cb_cv, &cb_mu);
    cb_go = 1;
    pthread_cond_broadcast(&cb_cv);
    pthread_mutex_unlock(&cb_mu);
    for (int i = 0; i < 8; ++i)
        CHECK(pthread_join(ts[i], 0) == 0, 22);
    CHECK(cb_errors == 0, 23);
    CHECK(g_shared_block(4) == 21, 24); // original reference still intact
    Block_release(g_shared_block);
    g_shared_block = 0;

    // 7. UTF-8 Chinese capture + malloc'd buffer lifetime across Block_copy
    const char *zh = "线程安全 Blocks 捕获测试：中文与堆对象";
    char *heap = (char *)malloc(32);
    memset(heap, 0, 32);
    memcpy(heap, "heap-payload", 12);
    IntBlock utf_blk = Block_copy(^(int bias) {
        if (strcmp(zh, "线程安全 Blocks 捕获测试：中文与堆对象") != 0)
            return -1;
        return strcmp(heap, "heap-payload") == 0 ? 1000 + bias : -2;
    });
    IntBlock utf_copy = Block_copy(utf_blk); // retain same block to heap
    Block_release(utf_blk);
    // Run inside a fresh helper frame to ensure copy survives original context.
    g_stack_helper_val = utf_copy(23);
    Block_release(utf_copy);
    CHECK(g_stack_helper_val == 1023, 25);
    free(heap);

    // 8. Many heap block allocations/releases churn (memory reuse integrity)
    for (int r = 0; r < 200; ++r) {
        int base = r;
        IntBlock b = Block_copy(^(int v) { return base + v; });
        CHECK(b(r) == 2 * r, 26);
        Block_release(b);
    }

    printf("BLOCKS_OK\n");
    fflush(0);
    return 0;
}
