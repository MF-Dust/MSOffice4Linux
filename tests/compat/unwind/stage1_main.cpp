// Stage 1 minimal closed loop: single-module throw 42 / catch (int) with local
// non-trivial destructor running on the unwind path.
extern "C" int printf(const char *, ...);

namespace {
struct StepGuard {
    int *steps;
    explicit StepGuard(int *s) : steps(s) { *steps += 1; }
    ~StepGuard() { *steps += 10; }
};
} // namespace

int main() {
    int steps = 0;
    try {
        StepGuard g(&steps);
        printf("STAGE1_BEFORE_THROW steps=%d\n", steps);
        throw 42;
    } catch (int v) {
        printf("STAGE1_CAUGHT=%d steps=%d\n", v, steps);
        return (v == 42 && steps == 11) ? 0 : 3;
    }
    return 2;
}
