/*
 * sha256.h - SHA-256 (FIPS 180-4) in one small C file.
 *
 * Public domain. Written for WinBolo and dedicated to the public domain;
 * anyone may use, copy, change and distribute it for any purpose, with or
 * without this notice. There is no warranty. See NOTICE in this directory.
 */
#ifndef WB_SHA256_H
#define WB_SHA256_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHA256_DIGEST_LEN 32

typedef struct {
    uint32_t state[8];
    uint64_t bytes;      /* message length so far */
    uint8_t  block[64];  /* the part block not yet compressed */
    size_t   used;       /* bytes in block */
} Sha256Ctx;

void sha256Init(Sha256Ctx *ctx);
void sha256Update(Sha256Ctx *ctx, const void *data, size_t len);
void sha256Final(Sha256Ctx *ctx, uint8_t digest[SHA256_DIGEST_LEN]);

/* The digest as 64 lower-case hex characters and a terminating NUL. */
void sha256Hex(const uint8_t digest[SHA256_DIGEST_LEN], char out[65]);

#ifdef __cplusplus
}
#endif

#endif /* WB_SHA256_H */
