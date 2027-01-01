/* libc++ object layout static assertions (works cross-target without linking). */
#include <string>
#include <vector>
#include <memory>
#include <wchar.h>

static_assert(sizeof(std::string) == 24, "std::string must be 24 bytes on LP64");
static_assert(sizeof(std::vector<int>) == 24, "std::vector<int> must be 24 bytes on LP64");
static_assert(sizeof(std::shared_ptr<int>) == 16, "std::shared_ptr<int> must be 16 bytes on LP64");

extern "C" {
char d9_sz_string[sizeof(std::string)] = {1};
char d9_sz_vector_int[sizeof(std::vector<int>)] = {1};
char d9_sz_shared_ptr[sizeof(std::shared_ptr<int>)] = {1};
char d9_sz_mbstate[sizeof(mbstate_t)] = {1};
char d9_sz_wchar_t[sizeof(wchar_t)] = {1};
}

#ifndef CROSS_COMPILE_ONLY
#include <cstdio>
#include <cstring>

int main() {
    std::string s = "abc";
    unsigned char raw[24];
    std::memcpy(raw, &s, 24);
    printf("runtime_sizeof_string=%zu\n", sizeof(std::string));
    printf("runtime_sizeof_vector_int=%zu\n", sizeof(std::vector<int>));
    printf("runtime_sizeof_shared_ptr=%zu\n", sizeof(std::shared_ptr<int>));
    printf("runtime_sizeof_mbstate_t=%zu\n", sizeof(mbstate_t));
    printf("runtime_sizeof_wchar_t=%zu\n", sizeof(wchar_t));
    printf("libcxx_VERSION=%d\n", _LIBCPP_VERSION);
#ifdef _LIBCPP_ABI_VERSION
    printf("libcxx_ABI_VERSION=%d\n", _LIBCPP_ABI_VERSION);
#else
    printf("libcxx_ABI_VERSION=0\n");
#endif
#ifdef _LIBCPP_ABI_ALTERNATE_STRING_LAYOUT
    printf("libcxx_alternate_string_layout=1\n");
#else
    printf("libcxx_alternate_string_layout=0\n");
#endif
    char hex[24 * 2 + 1];
    for (int i = 0; i < 24; i++) std::snprintf(hex + i * 2, 3, "%02x", raw[i]);
    printf("short_string_abc_raw24_hex=%s\n", hex);
    printf("short_string_data_offset_from_obj=%ld\n", (long)(s.data() - reinterpret_cast<const char *>(&s)));
    std::string ls(100, 'x');
    std::memcpy(raw, &ls, 24);
    for (int i = 0; i < 24; i++) std::snprintf(hex + i * 2, 3, "%02x", raw[i]);
    printf("long_string_raw24_hex=%s\n", hex);
    fflush(stdout);
    return 0;
}
#endif
