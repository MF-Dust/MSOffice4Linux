extern int puts(const char *s);

extern __thread int tls_a_value;
__thread int base_tls_init = 77;
__thread int base_tls_zero;

__attribute__((constructor)) static void base_ctor(void) {
    puts("TLS_NEG_SIDE_EFFECT_CTOR");
}

int main(void) {
    puts("TLS_NEG_SIDE_EFFECT_MAIN");
    base_tls_zero = base_tls_init + tls_a_value;
    return base_tls_zero == 178 ? 0 : 1;
}
