/* C++ symbol mangling, guard, and EH symbol probe for Mach-O vs ELF. */
typedef unsigned long size_t;

struct MyError {
    int code;
    MyError(int c) : code(c) {}
};

extern "C" int external_init_fn();

void *alloc_one(size_t n) { return operator new(n); }
void *alloc_many(size_t n) { return operator new[](n); }
void release_one(void *p) { operator delete(p); }
void release_many(void *p) { operator delete[](p); }

int local_static_counter() {
    static int value = external_init_fn();
    return value;
}

__attribute__((noinline)) void throw_error() {
    throw MyError(77);
}

__attribute__((noinline)) void throw_basic_int() {
    throw 5;
}
