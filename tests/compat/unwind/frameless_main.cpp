extern "C" int printf(const char *, ...);
extern "C" long fl_saved_regs_throw(int a, int *dtors);
extern "C" long fl_big_stack_throw(int a, int *dtors);

int main() {
    int failures = 0;
    for (int round = 0; round < 30; ++round) {
        int dtors1 = 0;
        try {
            fl_saved_regs_throw(100 + round, &dtors1);
            ++failures;
        } catch (int v) {
            if (v != 100 + round || dtors1 != 1)
                ++failures;
        } catch (...) {
            ++failures;
        }

        int dtors2 = 0;
        try {
            fl_big_stack_throw(500 + round, &dtors2);
            ++failures;
        } catch (int v) {
            if (v != 501 + round || dtors2 != 1)
                ++failures;
        } catch (...) {
            ++failures;
        }
    }
    if (failures == 0)
        printf("FRAMELESS_STACK_IMMD_IND_OK\n");
    else
        printf("FRAMELESS_FAIL failures=%d\n", failures);
    return failures ? 1 : 0;
}
