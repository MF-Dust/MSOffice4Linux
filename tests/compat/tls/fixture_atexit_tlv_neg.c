extern int puts(const char *s);
extern void _tlv_atexit(void (*fn)(void *), void *arg);
__thread int tlv_tls_var = 6;
void tlv_dtor(void *p) { (void)p; }
int main(void) {
    puts("TLS_TLV_ATEXIT_MAIN_RAN");
    _tlv_atexit(tlv_dtor, 0);
    return 0;
}
