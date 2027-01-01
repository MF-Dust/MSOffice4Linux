extern int puts(const char *s);
extern int __cxa_thread_atexit(void (*fn)(void *), void *arg, void *dso);
__thread int cxa_tls_var = 5;
void dtor(void *p) { (void)p; }
int main(void) {
    puts("TLS_ATEXIT_CTOR_OR_MAIN_RAN");
    return __cxa_thread_atexit(dtor, 0, 0) == 0 ? 0 : 2;
}
