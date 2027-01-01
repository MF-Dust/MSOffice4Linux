static __thread int pf_tls_hidden_val = 5;

int tls_dep_value(void) { return pf_tls_hidden_val; }
