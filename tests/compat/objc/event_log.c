// Separate C translation unit for event log so LLVM cannot evaluate constructors
// calling rec_event at compile time during per-TU GlobalOpt.
int g_events[256];
int g_nevents = 0;
int g_event_overflow = 0;

void rec_event(int e) {
    if (g_nevents < (int)(sizeof(g_events) / sizeof(g_events[0])))
        g_events[g_nevents++] = e;
    else
        ++g_event_overflow;
}

int event_count(void) { return g_nevents; }
int event_at(int idx) { return (idx >= 0 && idx < g_nevents) ? g_events[idx] : -1; }
int count_event(int e) {
    int n = 0;
    for (int i = 0; i < g_nevents; ++i)
        if (g_events[i] == e)
            ++n;
    return n;
}
