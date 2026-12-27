#ifndef DIVINITY_SHA256_H
#define DIVINITY_SHA256_H

#include "divinity/abi.h"

#include <stddef.h>

typedef struct {
    uint32_t state[8];
    uint64_t total;
    uint8_t block[64];
    size_t used;
} div_sha256_ctx_t;

void div_sha256_init(div_sha256_ctx_t *ctx);
void div_sha256_update(div_sha256_ctx_t *ctx, const uint8_t *data, size_t len);
void div_sha256_final(div_sha256_ctx_t *ctx, div_sha256_t *out_digest);
void div_sha256_bytes(const uint8_t *data, size_t len, div_sha256_t *out_digest);
int32_t div_sha256_file(const char *path, div_sha256_t *out_digest, uint64_t *out_size);
void div_sha256_to_hex(const div_sha256_t *digest, char out_hex[65]);
int32_t div_sha256_from_hex(const char *hex, div_sha256_t *out_digest);

#endif
