#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <Security/SecTrust.h>
#include <Security/SecPolicy.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RES_DIR "/System/Library/Security/Certificates.bundle/Contents/Resources"
#define INDEX_RECORD_SIZE 24

static unsigned char *read_all(const char *path, size_t *out_len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) { close(fd); return NULL; }
    unsigned char *buf = malloc((size_t)st.st_size);
    if (!buf) { close(fd); return NULL; }
    ssize_t n = 0, total = 0;
    while (total < st.st_size) {
        n = read(fd, buf + total, (size_t)(st.st_size - total));
        if (n <= 0) break;
        total += n;
    }
    close(fd);
    if (total != st.st_size) { free(buf); return NULL; }
    *out_len = (size_t)total;
    return buf;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    int failures = 0;
    size_t index_len = 0, table_len = 0;
    unsigned char *index = read_all(RES_DIR "/certsIndex.data", &index_len);
    unsigned char *table = read_all(RES_DIR "/certsTable.data", &table_len);
    printf("anchor files: index=%zu table=%zu\n", index_len, table_len);
    if (!index || !table || index_len == 0 || index_len % INDEX_RECORD_SIZE != 0) {
        printf("FAIL anchor files missing or invalid index size\n");
        return 1;
    }
    size_t records = index_len / INDEX_RECORD_SIZE;
    size_t valid_certs = 0;
    SecCertificateRef first_cert = NULL;
    for (size_t i = 0; i < records; i++) {
        const unsigned char *rec = index + i * INDEX_RECORD_SIZE;
        uint32_t off = 0;
        memcpy(&off, rec + 20, sizeof(off));
        if ((size_t)off + 8 > table_len) { failures++; printf("FAIL record %zu offset out of bounds\n", i); continue; }
        uint32_t rec_len = 0, cert_len = 0;
        memcpy(&rec_len, table + off, sizeof(rec_len));
        memcpy(&cert_len, table + off + 4, sizeof(cert_len));
        if (rec_len < 8 || cert_len == 0 || (size_t)off + 8 + cert_len > table_len || (size_t)off + rec_len > table_len) {
            failures++; printf("FAIL record %zu lengths invalid rec=%u cert=%u\n", i, rec_len, cert_len); continue;
        }
        CFDataRef der = CFDataCreate(kCFAllocatorDefault, table + off + 8, cert_len);
        SecCertificateRef cert = der ? SecCertificateCreateWithData(kCFAllocatorDefault, der) : NULL;
        if (der) CFRelease(der);
        if (cert) {
            valid_certs++;
            if (!first_cert) first_cert = (SecCertificateRef)CFRetain(cert);
            CFRelease(cert);
        } else {
            failures++; printf("FAIL record %zu SecCertificateCreateWithData returned NULL\n", i);
        }
    }
    printf("anchor records=%zu valid_certs=%zu failures=%d\n", records, valid_certs, failures);
    if (valid_certs != records) failures++;

    if (first_cert) {
        SecPolicyRef policy = SecPolicyCreateBasicX509();
        SecTrustRef trust = NULL;
        OSStatus st = SecTrustCreateWithCertificates(first_cert, policy, &trust);
        if (policy) CFRelease(policy);
        if (st == errSecSuccess && trust) {
            SecTrustResultType result = kSecTrustResultInvalid;
            st = SecTrustEvaluate(trust, &result);
            printf("SecTrustEvaluate status=%d result=%d\n", (int)st, (int)result);
            if (st != errSecSuccess) failures++;
            CFRelease(trust);
        } else {
            printf("FAIL SecTrustCreateWithCertificates status=%d\n", (int)st);
            failures++;
        }
        CFRelease(first_cert);
    }
    free(index);
    free(table);
    printf("CERT_ANCHOR_TRUST_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
