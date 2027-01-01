#include <stdint.h>
extern int puts(const char *s);
extern __thread int tls_a_value;

int pure_import_bump(int d);
uint64_t pure_import_addr(void);

int main(void) {
    int v0 = tls_a_value;
    if (v0 != 101)
        return 1;
    int v1 = pure_import_bump(25); // dylib with only extern __thread writes main's imported var
    if (v1 != 126 || tls_a_value != 126)
        return 2;
    tls_a_value = 500;
    if (pure_import_bump(1) != 501 || pure_import_addr() != (uint64_t)(uintptr_t)&tls_a_value)
        return 3;
    puts("TLS_PURE_IMPORT_OK");
    return 0;
}
