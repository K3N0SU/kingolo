#ifndef SEC_SEC_H
#define SEC_SEC_H
#include "kernel.h"

typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } Sha256;
void sha256_init(Sha256 *s);
void sha256_update(Sha256 *s, const void *data, size_t len);
void sha256_final(Sha256 *s, uint8_t out[32]);
void hmac_sha256(const void *key, size_t klen, const void *msg, size_t mlen, uint8_t out[32]);
void pbkdf2_sha256(const char *pass, const uint8_t *salt, size_t slen, uint32_t iters, uint8_t out[32]);
int ct_equal(const void *a, const void *b, size_t n);

void random_bytes(void *out, size_t n);
const char *random_source(void);

typedef struct { int wx, nx, wp, text_kb, ro_kb, nx_mb; } Hardening;
void harden_kernel(void);
const Hardening *hardening(void);

int password_set(const char *pass);
int password_check(const char *pass);
int password_is_set(void);
const char *password_record(void);
void password_load_record(const char *rec);

#endif
