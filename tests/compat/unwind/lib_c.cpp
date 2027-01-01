#include "eh_fixture.h"

// Event trace state lives in libC (shared dependency of libA, libB and main).
static int g_events[1024];
static int g_event_count = 0;

// Lifetime counters for ErrPayload (verified exact once-only destruction).
extern "C" int g_payload_alive = 0;
extern "C" int g_payload_dtor_calls = 0;
extern "C" int g_payload_copy_calls = 0;

ErrPayload::ErrPayload(int c, int fill)
    : code(c), magic(0x5a5a0000L + fill) {
    for (int i = 0; i < 16; ++i)
        msg[i] = static_cast<char>('a' + ((fill + i) % 26));
    ++g_payload_alive;
}

ErrPayload::ErrPayload(const ErrPayload &o)
    : code(o.code), magic(o.magic) {
    for (int i = 0; i < 16; ++i)
        msg[i] = o.msg[i];
    ++g_payload_copy_calls;
    ++g_payload_alive;
}

ErrPayload::~ErrPayload() {
    --g_payload_alive;
    ++g_payload_dtor_calls;
    c_ev_log(900 + code); // payload dtor marker (900 + payload code)
}

int ErrPayload::check() const {
    if (magic != 0x5a5a0000L + (code & 0xff))
        return 0;
    for (int i = 0; i < 16; ++i) {
        char want = static_cast<char>('a' + (((code & 0xff) + i) % 26));
        if (msg[i] != want)
            return 0;
    }
    return 1;
}

extern "C" void c_ev_reset() {
    g_event_count = 0;
    for (int i = 0; i < 1024; ++i)
        g_events[i] = 0;
}

extern "C" void c_ev_log(int code) {
    if (g_event_count < 1024)
        g_events[g_event_count++] = code;
}

extern "C" int c_ev_count() { return g_event_count; }

extern "C" int c_ev_get(int index) {
    return (index >= 0 && index < g_event_count) ? g_events[index] : -999999;
}

namespace {
struct LocalCleanupC {
    int id;
    explicit LocalCleanupC(int i) : id(i) { c_ev_log(1300 + id); }
    ~LocalCleanupC() { c_ev_log(2300 + id); }
};
} // namespace

extern "C" void c_throw_deep_payload(int code) {
    LocalCleanupC obj(61);
    c_ev_log(610);
    ErrPayload p(code, code & 0xff);
    throw p;
}
