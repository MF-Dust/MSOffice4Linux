/* Throwing function chain with non-trivial scope cleanup for Mach-O __eh_frame analysis. */
struct Cleanup {
    int id;
    static int destroyed;
    Cleanup(int i) : id(i) {}
    ~Cleanup() { destroyed++; }
};
int Cleanup::destroyed = 0;

struct ChainErr {
    int code;
    ChainErr(int c) : code(c) {}
};

__attribute__((noinline)) int inner_leaf(int trigger) {
    if (trigger > 0) throw ChainErr(0x1234);
    return trigger;
}

__attribute__((noinline)) int mid_frame(int x) {
    Cleanup c(1);
    int r = inner_leaf(x) + 10;
    return r + c.id;
}

__attribute__((noinline)) int outer_frame(int x) {
    Cleanup c2(2);
    return mid_frame(x) + 20;
}
