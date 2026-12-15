#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sec/sec.h"
#include "ui/ui.h"

#define ITERS 20000
#define record g_theme.lock_record

static void hex(char *o, const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) snprintf(o + i * 2, 3, "%02x", b[i]);
}

static int unhex(const char *s, uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char c = s[i * 2 + k];
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return -1;
            v = v * 16 + d;
        }
        b[i] = (uint8_t)v;
    }
    return 0;
}

int password_set(const char *pass)
{
    if (!pass || !*pass) { record[0] = 0; return 0; }
    uint8_t salt[16], h[32];
    random_bytes(salt, sizeof salt);
    pbkdf2_sha256(pass, salt, sizeof salt, ITERS, h);
    char sh[33], hh[65];
    hex(sh, salt, 16);
    hex(hh, h, 32);
    snprintf(record, sizeof record, "pbkdf2$%d$%s$%s", ITERS, sh, hh);
    return 0;
}

int password_check(const char *pass)
{
    if (!record[0]) return 1;
    unsigned iters;
    char sh[33], hh[65];
    if (strncmp(record, "pbkdf2$", 7)) return 0;
    const char *p = record + 7;
    iters = (unsigned)strtol(p, NULL, 10);
    p = strchr(p, '$');
    if (!p || strlen(p) < 1 + 32 + 1 + 64) return 0;
    memcpy(sh, p + 1, 32); sh[32] = 0;
    memcpy(hh, p + 34, 64); hh[64] = 0;
    uint8_t salt[16], want[32], got[32];
    if (unhex(sh, salt, 16) || unhex(hh, want, 32) || iters < 1000 || iters > 10000000) return 0;
    pbkdf2_sha256(pass, salt, 16, iters, got);
    return ct_equal(got, want, 32);
}

int password_is_set(void) { return record[0] != 0; }
const char *password_record(void) { return record; }
void password_load_record(const char *rec)
{
    if (rec && !strncmp(rec, "pbkdf2$", 7) && strlen(rec) < sizeof record) strcpy(record, rec);
    else record[0] = 0;
}
#undef record
