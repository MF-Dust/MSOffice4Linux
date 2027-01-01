// Negative fixture: uses real C++ throw/catch, so Clang emits ___cxa_throw.
// Local stand-ins satisfy the non-throwing helper references so that the ONLY
// unresolved libSystem C++ exception import is ___cxa_throw itself. The loader
// must reject with missing import (rc=126) BEFORE any ctor or main instruction runs.
extern "C" int printf(const char *, ...);

extern "C" void *alloc_exc_local(unsigned long) __asm__("___cxa_allocate_exception");
extern "C" void begin_catch_local() __asm__("___cxa_begin_catch");
extern "C" void end_catch_local() __asm__("___cxa_end_catch");
extern "C" int personality_local() __asm__("___gxx_personality_v0");
extern "C" long zti_int_local __asm__("__ZTIi");

extern "C" void *alloc_exc_local(unsigned long) { return 0; }
extern "C" void begin_catch_local() {}
extern "C" void end_catch_local() {}
extern "C" int personality_local() { return 0; }
extern "C" long zti_int_local = 0;

static int ctor_side = 0;
struct GlobalCtor {
    GlobalCtor() {
        ctor_side = 1;
        printf("BAD_CTOR_RAN\n");
    }
} g_ctor;

int main() {
    printf("BAD_MAIN_RAN\n");
    try {
        throw 1;
    } catch (...) {
        return 0;
    }
}
