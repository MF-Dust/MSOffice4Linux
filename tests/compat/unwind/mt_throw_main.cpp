#include "eh_fixture.h"

extern "C" int pthread_create(unsigned long *thread, const void *attr,
                              void *(*start_routine)(void *), void *arg);
extern "C" int pthread_join(unsigned long thread, void **value_ptr);

namespace {
struct MTLC {
    int *dtors;
    explicit MTLC(int *d) : dtors(d) {}
    ~MTLC() { ++(*dtors); }
};

__attribute__((noinline)) void mt_leaf_throw(int worker_id, int iter, int *dtors) {
    MTLC obj(dtors);
    if (iter % 2 == 0)
        throw worker_id * 10000 + iter; // int throw
    else
        throw SubErr(worker_id * 10000 + iter); // custom class throw
}

void *mt_worker(void *arg) {
    long wid = reinterpret_cast<long>(arg);
    for (int it = 0; it < 200; ++it) {
        int local_dtors = 0;
        try {
            mt_leaf_throw(static_cast<int>(wid), it, &local_dtors);
        } catch (const SubErr &s) {
            int want = static_cast<int>(wid) * 10000 + it;
            if (s.base_code != want || s.tag() != 22 || local_dtors != 1)
                return reinterpret_cast<void *>(-2L);
            continue;
        } catch (int &v) {
            int want = static_cast<int>(wid) * 10000 + it;
            if (v != want || (it % 2) != 0 || local_dtors != 1)
                return reinterpret_cast<void *>(-3L);
            continue;
        }
        return reinterpret_cast<void *>(-4L); // no exception thrown
    }
    return reinterpret_cast<void *>(77L);
}
} // namespace

int main() {
    unsigned long tids[6] = {};
    for (long i = 0; i < 6; ++i) {
        if (pthread_create(&tids[i], nullptr, mt_worker, reinterpret_cast<void *>(i)) != 0) {
            puts("MT_PTHREAD_CREATE_FAIL");
            return 1;
        }
    }
    int ok = 1;
    for (int i = 0; i < 6; ++i) {
        void *res = nullptr;
        if (pthread_join(tids[i], &res) != 0 || res != reinterpret_cast<void *>(77L)) {
            printf("MT_JOIN_FAIL i=%d res=%p\n", i, res);
            ok = 0;
        }
    }
    if (ok)
        printf("MT_THROW_STRESS_OK threads=6 iters_each=200 total=%d\n", 6 * 200);
    return ok ? 0 : 1;
}
