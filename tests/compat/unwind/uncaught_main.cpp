// Negative fixture: an exception escapes guest main() without any catch block.
// The runner MUST terminate the process with a non-zero exit status (never a
// silent 0 return to host shell).
extern "C" int puts(const char *);

struct UncaughtErr {
    int code;
};

int main() {
    puts("UNCATCHED_BEFORE_THROW");
    try {
        throw UncaughtErr{123};
    } catch (int) {
        // Wrong type catch: must not match UncaughtErr.
        puts("UNCATCHED_WRONG_CATCH_RAN");
        return 0;
    }
}
