// D11 guest fixture: __cxa_thread_atexit and _tlv_atexit LIFO per-thread dtors.
// Works without Mach-O TLV descriptors (calls both ABI entry points directly),
// so it runs even on runners whose D9.2 TLS module is not integrated yet.
#include "darwin_thread.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "cxa_atexit FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

struct Ctx {
    int order[32];
    int n;
    int objs_freed;
};

struct Item {
    struct Ctx *ctx;
    int id;
    int *heap_val;
};

static struct Ctx *g_ctxs[12]; // one distinct slot per worker thread

static void item_dtor(void *p) {
    struct Item *it = (struct Item *)p;
    struct Ctx *ctx = it->ctx;
    ctx->order[ctx->n++] = it->id;
    if (it->id == 5) {
        // Register another destructor DURING teardown: true LIFO must run it
        // immediately after the current one (before remaining older items).
        struct Item *extra = (struct Item *)malloc(sizeof(struct Item));
        extra->ctx = ctx;
        extra->id = 6;
        extra->heap_val = (int *)malloc(sizeof(int));
        *extra->heap_val = 66;
        __cxa_thread_atexit(item_dtor, extra, 0);
    }
    free(it->heap_val);
    ctx->objs_freed++;
    free(it);
}

static void add_reg(struct Ctx *ctx, int id, int use_tlv) {
    struct Item *it = (struct Item *)malloc(sizeof(struct Item));
    it->ctx = ctx;
    it->id = id;
    it->heap_val = (int *)malloc(sizeof(int));
    *it->heap_val = id * 10;
    if (use_tlv)
        _tlv_atexit(item_dtor, it);
    else
        __cxa_thread_atexit(item_dtor, it, (void *)0x1234);
}

static void *cxa_worker(void *arg) {
    long v = (long)(intptr_t)arg;
    long mode = v / 6;
    long idx = v % 6;
    struct Ctx *ctx = (struct Ctx *)calloc(1, sizeof(struct Ctx));
    g_ctxs[mode * 6 + idx] = ctx;
    // Registration order: 1 (cxa), 2 (tlv), 3 (cxa), 4 (tlv), 5 (cxa).
    // LIFO execution: 5 -> registers 6 during its run -> 6,4,3,2,1.
    add_reg(ctx, 1, 0);
    add_reg(ctx, 2, 1);
    add_reg(ctx, 3, 0);
    add_reg(ctx, 4, 1);
    add_reg(ctx, 5, 0);
    if (mode == 1)
        pthread_exit((void *)(intptr_t)777); // explicit pthread_exit path
    return ctx; // normal return path
}

int main(void) {
    for (long mode = 0; mode < 2; ++mode) {
        pthread_t t[6];
        for (long i = 0; i < 6; ++i)
            CHECK(pthread_create(&t[i], 0, cxa_worker, (void *)(intptr_t)(mode * 6 + i)) == 0, 10);
        for (long i = 0; i < 6; ++i) {
            void *rv = 0;
            CHECK(pthread_join(t[i], &rv) == 0, 11);
            if (mode == 1)
                CHECK(rv == (void *)(intptr_t)777, 12);
            else
                CHECK(rv == (void *)g_ctxs[mode * 6 + i], 13);
        }
    }
    for (int m = 0; m < 2; ++m) {
        for (int i = 0; i < 6; ++i) {
            struct Ctx *ctx = g_ctxs[m * 6 + i];
            int expected[6] = {5, 6, 4, 3, 2, 1};
            if (!ctx || ctx->n != 6) { fprintf(stderr, "ctx n=%d order=%d,%d,%d,%d,%d,%d\n", ctx?ctx->n:-1, ctx?ctx->order[0]:0, ctx?ctx->order[1]:0, ctx?ctx->order[2]:0, ctx?ctx->order[3]:0, ctx?ctx->order[4]:0, ctx?ctx->order[5]:0); return 20; }
            for (int k = 0; k < 6; ++k)
                CHECK(ctx->order[k] == expected[k], 21 + k);
            CHECK(ctx->objs_freed == 6, 27);
            free(ctx);
        }
    }
    CHECK(pthread_getspecific(123456) == 0, 30); // unknown key harmless
    printf("CXA_ATEXIT_OK\n");
    fflush(0);
    return 0;
}
