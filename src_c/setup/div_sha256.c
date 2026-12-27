#include "div_sha256.h"

#include <stdio.h>
#include <string.h>

static const uint32_t round_constants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static uint32_t rotate_right(uint32_t word, unsigned count)
{
    return (word >> count) | (word << (32 - count));
}

static void compress(div_sha256_ctx_t *ctx)
{
    uint32_t words[64];
    for (size_t i = 0; i < 16; ++i) {
        const uint8_t *p = ctx->block + i * 4;
        words[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
                   (uint32_t)p[2] << 8 | (uint32_t)p[3];
    }
    for (size_t i = 16; i < 64; ++i) {
        uint32_t x = words[i - 15];
        uint32_t y = words[i - 2];
        uint32_t s0 = rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3);
        uint32_t s1 = rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }

    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];

    for (size_t i = 0; i < 64; ++i) {
        uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t choose = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + choose + round_constants[i] + words[i];
        uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + s0 + majority;
    }

    const uint32_t result[] = {a, b, c, d, e, f, g, h};
    for (size_t i = 0; i < 8; ++i)
        ctx->state[i] += result[i];
}

void div_sha256_init(div_sha256_ctx_t *ctx)
{
    *ctx = (div_sha256_ctx_t){
        .state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}
    };
}

void div_sha256_update(div_sha256_ctx_t *ctx, const uint8_t *data, size_t len)
{
    ctx->total += len;
    while (len != 0) {
        size_t count = sizeof(ctx->block) - ctx->used;
        if (count > len)
            count = len;
        memcpy(ctx->block + ctx->used, data, count);
        ctx->used += count;
        data += count;
        len -= count;
        if (ctx->used == sizeof(ctx->block)) {
            compress(ctx);
            ctx->used = 0;
        }
    }
}

void div_sha256_final(div_sha256_ctx_t *ctx, div_sha256_t *out_digest)
{
    uint64_t bits = ctx->total << 3;
    ctx->block[ctx->used++] = 0x80;
    if (ctx->used > 56) {
        memset(ctx->block + ctx->used, 0, sizeof(ctx->block) - ctx->used);
        compress(ctx);
        ctx->used = 0;
    }
    memset(ctx->block + ctx->used, 0, 56 - ctx->used);
    for (unsigned i = 0; i < 8; ++i)
        ctx->block[63 - i] = (uint8_t)(bits >> (i * 8));
    compress(ctx);

    for (size_t i = 0; i < 8; ++i) {
        for (unsigned j = 0; j < 4; ++j)
            out_digest->bytes[i * 4 + j] = (uint8_t)(ctx->state[i] >> (24 - j * 8));
    }
}

void div_sha256_bytes(const uint8_t *data, size_t len, div_sha256_t *out_digest)
{
    div_sha256_ctx_t ctx;
    div_sha256_init(&ctx);
    div_sha256_update(&ctx, data, len);
    div_sha256_final(&ctx, out_digest);
}

int32_t div_sha256_file(const char *path, div_sha256_t *out_digest, uint64_t *out_size)
{
    if (!path || !out_digest)
        return DIV_ERR_INVALID;
    FILE *file = fopen(path, "rb");
    if (!file)
        return DIV_ERR_INVALID;

    div_sha256_ctx_t ctx;
    div_sha256_init(&ctx);
    uint8_t buffer[16384];
    size_t count;
    int32_t status = DIV_OK;
    while ((count = fread(buffer, 1, sizeof(buffer), file)) != 0) {
        if (ctx.total > UINT64_MAX / 8 - count) {
            status = DIV_ERR_BOUNDS;
            break;
        }
        div_sha256_update(&ctx, buffer, count);
    }
    if (ferror(file))
        status = DIV_ERR_INTERNAL;
    if (fclose(file) != 0)
        status = DIV_ERR_INTERNAL;
    if (status == DIV_OK) {
        if (out_size)
            *out_size = ctx.total;
        div_sha256_final(&ctx, out_digest);
    }
    return status;
}

void div_sha256_to_hex(const div_sha256_t *digest, char out_hex[65])
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < 32; ++i) {
        out_hex[i * 2] = digits[digest->bytes[i] >> 4];
        out_hex[i * 2 + 1] = digits[digest->bytes[i] & 15];
    }
    out_hex[64] = '\0';
}

static int hex_value(char digit)
{
    if (digit >= '0' && digit <= '9')
        return digit - '0';
    if (digit >= 'a' && digit <= 'f')
        return digit - 'a' + 10;
    if (digit >= 'A' && digit <= 'F')
        return digit - 'A' + 10;
    return -1;
}

int32_t div_sha256_from_hex(const char *hex, div_sha256_t *out_digest)
{
    if (!hex || !out_digest || strlen(hex) != 64)
        return DIV_ERR_INVALID;
    div_sha256_t digest;
    for (size_t i = 0; i < 32; ++i) {
        int high = hex_value(hex[i * 2]);
        int low = hex_value(hex[i * 2 + 1]);
        if (high < 0 || low < 0)
            return DIV_ERR_INVALID;
        digest.bytes[i] = (uint8_t)((high << 4) | low);
    }
    *out_digest = digest;
    return DIV_OK;
}
