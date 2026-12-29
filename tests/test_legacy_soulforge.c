/* Standalone reference checks for Divinity.Legacy and Divinity.Campaign.
 * Fixtures are synthetic. The ABI header supplies size and offset assertions.
 */
#include "divinity/abi.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

_Static_assert(DIV_ABI_VERSION == 1 && DIV_MAX_PLAYERS == 4, "ABI version and slots");
_Static_assert(DIV_CAMPAIGN_DD1 == 1 && DIV_CAMPAIGN_BD == 2 &&
               DIV_CAMPAIGN_LMK_MUSEUM == 3 && DIV_CAMPAIGN_RIFT == 4, "campaign IDs");
_Static_assert(DIV_OK == 0 && DIV_ERR_INVALID == 1 && DIV_ERR_BOUNDS == 2 &&
               DIV_ERR_VERSION == 3 && DIV_ERR_UNSUPPORTED == 4 &&
               DIV_ERR_CHECKSUM == 5 && DIV_ERR_DUPLICATE == 6 &&
               DIV_ERR_INTERNAL == 7, "status codes");

#define TYPE_IS(expression, type) _Generic((expression), type: 1, default: 0)
#define FIELD_IS(record, field, type) \
    _Static_assert(TYPE_IS(&((record *)0)->field, type *), #record "." #field " type")
typedef uint32_t item_slots_t[3];
typedef uint8_t hero_name_t[16];
typedef uint8_t digest_bytes_t[32];
_Static_assert(TYPE_IS((div_status_t)0, int32_t), "status type");
_Static_assert(TYPE_IS((div_campaign_id_t)0, uint32_t), "campaign ID type");
FIELD_IS(div_sha256_t, bytes, digest_bytes_t);
FIELD_IS(div_legacy_record_t, magic, uint32_t);
FIELD_IS(div_legacy_record_t, schema_version, uint32_t);
FIELD_IS(div_legacy_record_t, mode, uint32_t);
FIELD_IS(div_legacy_record_t, source_build, uint32_t);
FIELD_IS(div_legacy_record_t, import_id, uint64_t);
FIELD_IS(div_legacy_record_t, hero_archetype, uint32_t);
FIELD_IS(div_legacy_record_t, gold_share, uint32_t);
FIELD_IS(div_legacy_record_t, item_ids, item_slots_t);
FIELD_IS(div_legacy_record_t, skill_mask, uint32_t);
FIELD_IS(div_legacy_record_t, hero_name, hero_name_t);
FIELD_IS(div_legacy_record_t, digest, div_sha256_t);
FIELD_IS(div_coop_state_t, connected_mask, uint32_t);
FIELD_IS(div_coop_state_t, soul_forge_active, uint32_t);
FIELD_IS(div_coop_state_t, active_act, uint32_t);
FIELD_IS(div_coop_state_t, paused, uint32_t);
FIELD_IS(div_coop_state_t, shared_hp, uint32_t);
FIELD_IS(div_coop_state_t, shared_max_hp, uint32_t);
FIELD_IS(div_coop_state_t, vote_mask, uint32_t);
FIELD_IS(div_coop_state_t, reserved, uint32_t);
#undef FIELD_IS
#undef TYPE_IS

enum {
    LEGACY_MAGIC = 0x444c4547, RECEIPT_MAGIC = 0x444c5243,
    V1_SIZE = 96, V2_SIZE = 128, RECEIPT_SIZE = 1064, MAX_RECEIPTS = 64,
    HEIRLOOM = 1, CHRONICLE = 2, NG_PLUS = 3,
    MIGRATED = 0x1, OPT_IN = 0x2, SKILL_MASK = 0xffff,
    ITEMS = 3, HASH_SIZE = 32
};

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(value >> (24 - 8 * i));
}

static uint64_t get64(const uint8_t *p)
{
    return (uint64_t)get32(p) << 32 | get32(p + 4);
}

static void put64(uint8_t *p, uint64_t value)
{
    put32(p, (uint32_t)(value >> 32));
    put32(p + 4, (uint32_t)value);
}

static uint32_t min32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static uint32_t rotate_right(uint32_t word, unsigned count)
{
    return (word >> count) | (word << (32 - count));
}

/* FIPS 180-4, sections 4.2.2 and 6.2. */
static void sha_block(uint32_t hash[8], const uint8_t block[64])
{
    static const uint32_t constants[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };
    uint32_t words[64], work[8];
    memcpy(work, hash, sizeof work);
    for (size_t i = 0; i < 16; ++i)
        words[i] = get32(block + 4 * i);
    for (size_t i = 16; i < 64; ++i) {
        uint32_t x = words[i - 15], y = words[i - 2];
        uint32_t low = rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3);
        uint32_t high = rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + low + words[i - 7] + high;
    }
    for (size_t i = 0; i < 64; ++i) {
        uint32_t a = work[0], b = work[1], c = work[2];
        uint32_t e = work[4], f = work[5], g = work[6];
        uint32_t choose = (e & f) ^ (~e & g);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t sum_e = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t sum_a = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t first = work[7] + sum_e + choose + constants[i] + words[i];
        memmove(work + 1, work, 7 * sizeof work[0]);
        work[4] += first;
        work[0] = first + sum_a + majority;
    }
    for (size_t i = 0; i < 8; ++i)
        hash[i] += work[i];
}

static void sha256(const uint8_t *data, size_t length, uint8_t digest[HASH_SIZE])
{
    uint32_t hash[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };
    uint64_t bits = (uint64_t)length * 8;
    while (length >= 64) {
        sha_block(hash, data);
        data += 64;
        length -= 64;
    }
    uint8_t tail[128] = {0};
    memcpy(tail, data, length);
    tail[length] = 0x80;
    size_t padded = length < 56 ? 64 : 128;
    put64(tail + padded - 8, bits);
    sha_block(hash, tail);
    if (padded == 128)
        sha_block(hash, tail + 64);
    for (size_t i = 0; i < 8; ++i)
        put32(digest + 4 * i, hash[i]);
}

static void check_hash(const uint8_t *data, size_t length, const char *expected)
{
    uint8_t digest[HASH_SIZE];
    char hex[2 * HASH_SIZE + 1];
    static const char digits[] = "0123456789abcdef";
    sha256(data, length, digest);
    for (size_t i = 0; i < HASH_SIZE; ++i) {
        hex[2 * i] = digits[digest[i] >> 4];
        hex[2 * i + 1] = digits[digest[i] & 15];
    }
    hex[2 * HASH_SIZE] = '\0';
    CHECK(strcmp(hex, expected) == 0);
}

static void test_sha256(void)
{
    const char *message = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    check_hash((const uint8_t *)"", 0,
               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_hash((const uint8_t *)"abc", 3,
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_hash((const uint8_t *)message, strlen(message),
               "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

static void seal(uint8_t *wire, size_t size)
{
    sha256(wire, size - HASH_SIZE, wire + size - HASH_SIZE);
}

static bool checksum_ok(const uint8_t *wire, size_t size)
{
    uint8_t digest[HASH_SIZE];
    sha256(wire, size - HASH_SIZE, digest);
    return memcmp(digest, wire + size - HASH_SIZE, HASH_SIZE) == 0;
}

typedef struct {
    uint32_t str, dex, intelligence, con;
} stats_t;

typedef struct {
    div_legacy_record_t common;
    uint32_t level;
    stats_t stats;
    uint32_t chronicle, flags, reserved;
} legacy_t;

static stats_t starter_stats(uint32_t archetype, uint32_t bonus)
{
    switch (archetype) {
    case 0: return (stats_t){14 + 2 * bonus, 10 + bonus, 8, 12 + bonus};
    case 1: return (stats_t){10 + bonus, 14 + 2 * bonus, 10 + bonus, 10 + bonus};
    case 2: return (stats_t){8, 10 + bonus, 14 + 2 * bonus, 10 + bonus};
    default: return (stats_t){0};
    }
}

static void encode_legacy(const legacy_t *record, uint8_t *wire, size_t size)
{
    const div_legacy_record_t *common = &record->common;
    put32(wire, common->magic);
    put32(wire + 4, size == V1_SIZE ? 1 : 2);
    put32(wire + 8, common->mode);
    put32(wire + 12, common->source_build);
    put64(wire + 16, common->import_id);
    put32(wire + 24, common->hero_archetype);
    put32(wire + 28, common->gold_share);
    for (size_t i = 0; i < ITEMS; ++i)
        put32(wire + 32 + 4 * i, common->item_ids[i]);
    put32(wire + 44, common->skill_mask);
    memcpy(wire + 48, common->hero_name, sizeof common->hero_name);
    if (size == V2_SIZE) {
        put32(wire + 64, record->level);
        put32(wire + 68, record->stats.str);
        put32(wire + 72, record->stats.dex);
        put32(wire + 76, record->stats.intelligence);
        put32(wire + 80, record->stats.con);
        put32(wire + 84, record->chronicle);
        put32(wire + 88, record->flags);
        put32(wire + 92, record->reserved);
    }
    seal(wire, size);
}

static uint32_t item_count(const div_legacy_record_t *common)
{
    uint32_t count = 0;
    for (size_t i = 0; i < ITEMS; ++i)
        count += common->item_ids[i] != 0;
    return count;
}

static div_status_t validate_legacy(const legacy_t *record)
{
    const div_legacy_record_t *c = &record->common;
    if (c->magic != LEGACY_MAGIC || c->schema_version != 2 || !c->import_id ||
        c->hero_archetype > 2 || (c->skill_mask & ~(uint32_t)SKILL_MASK) ||
        (record->flags & ~(uint32_t)(MIGRATED | OPT_IN)) || record->reserved)
        return DIV_ERR_INVALID;
    bool terminated = false;
    for (size_t i = 0; i < sizeof c->hero_name; ++i) {
        uint8_t ch = c->hero_name[i];
        if (ch == 0)
            terminated = true;
        else if (terminated || ch < 0x20 || ch > 0x7e)
            return DIV_ERR_INVALID;
    }
    for (size_t i = 0; i < ITEMS; ++i)
        if (c->item_ids[i] >= 0x1000)
            return DIV_ERR_UNSUPPORTED;

    uint32_t gold_cap;
    switch (c->mode) {
    case HEIRLOOM:
        if (!item_count(c))
            return DIV_ERR_INVALID;
        gold_cap = 5000;
        break;
    case CHRONICLE:
        if (!c->hero_name[0])
            return DIV_ERR_INVALID;
        gold_cap = 1000;
        break;
    case NG_PLUS:
        if (!(record->flags & OPT_IN))
            return DIV_ERR_UNSUPPORTED;
        gold_cap = 50000;
        break;
    default:
        return DIV_ERR_INVALID;
    }
    const stats_t *s = &record->stats;
    if (c->gold_share > gold_cap || record->level < 1 || record->level > 99 ||
        s->str > 1000 || s->dex > 1000 || s->intelligence > 1000 || s->con > 1000)
        return DIV_ERR_BOUNDS;
    return DIV_OK;
}

static div_status_t decode_legacy(const uint8_t *wire, size_t size, legacy_t *record,
                                  bool *migrated)
{
    *record = (legacy_t){0};
    *migrated = false;
    if (size != V1_SIZE && size != V2_SIZE)
        return DIV_ERR_BOUNDS;
    if (get32(wire) != LEGACY_MAGIC)
        return DIV_ERR_INVALID;
    uint32_t version = get32(wire + 4);
    if (version != 1 && version != 2)
        return DIV_ERR_VERSION;
    if ((version == 1) != (size == V1_SIZE))
        return DIV_ERR_BOUNDS;
    if (!checksum_ok(wire, size))
        return DIV_ERR_CHECKSUM;

    div_legacy_record_t *c = &record->common;
    c->magic = LEGACY_MAGIC;
    c->schema_version = 2;
    c->mode = get32(wire + 8);
    c->source_build = get32(wire + 12);
    c->import_id = get64(wire + 16);
    c->hero_archetype = get32(wire + 24);
    c->gold_share = get32(wire + 28);
    for (size_t i = 0; i < ITEMS; ++i)
        c->item_ids[i] = get32(wire + 32 + 4 * i);
    c->skill_mask = get32(wire + 44);
    memcpy(c->hero_name, wire + 48, sizeof c->hero_name);
    if (version == 1) {
        uint8_t canonical[V2_SIZE];
        record->level = 1;
        record->stats = starter_stats(c->hero_archetype, 0);
        record->chronicle = c->skill_mask & SKILL_MASK;
        record->flags = MIGRATED;
        encode_legacy(record, canonical, sizeof canonical);
        memcpy(c->digest.bytes, canonical + 96, HASH_SIZE);
        *migrated = true;
    } else {
        record->level = get32(wire + 64);
        record->stats = (stats_t){get32(wire + 68), get32(wire + 72),
                                  get32(wire + 76), get32(wire + 80)};
        record->chronicle = get32(wire + 84);
        record->flags = get32(wire + 88);
        record->reserved = get32(wire + 92);
        memcpy(c->digest.bytes, wire + 96, HASH_SIZE);
    }
    return validate_legacy(record);
}

typedef struct { uint64_t id; uint32_t mode, flags; } receipt_entry_t;
typedef struct { uint32_t count; receipt_entry_t entries[MAX_RECEIPTS]; } receipt_t;

static bool has_receipt(const receipt_t *table, uint64_t id)
{
    for (uint32_t i = 0; i < table->count; ++i)
        if (table->entries[i].id == id)
            return true;
    return false;
}

static void encode_receipts(const receipt_t *table, uint8_t wire[RECEIPT_SIZE])
{
    memset(wire, 0, RECEIPT_SIZE);
    put64(wire, (uint64_t)RECEIPT_MAGIC << 32 | table->count);
    for (uint32_t i = 0; i < table->count; ++i) {
        uint8_t *entry = wire + 8 + 16 * i;
        put64(entry, table->entries[i].id);
        put32(entry + 8, table->entries[i].mode);
        put32(entry + 12, table->entries[i].flags);
    }
    seal(wire, RECEIPT_SIZE);
}

static div_status_t decode_receipts(receipt_t *table, const uint8_t *wire, size_t size)
{
    if (size != RECEIPT_SIZE) return DIV_ERR_BOUNDS;
    if (get32(wire) != RECEIPT_MAGIC) return DIV_ERR_INVALID;
    if (!checksum_ok(wire, size)) return DIV_ERR_CHECKSUM;
    uint32_t count = get32(wire + 4);
    if (count > MAX_RECEIPTS) return DIV_ERR_BOUNDS;
    receipt_t staged = {0};
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *entry = wire + 8 + 16 * i;
        uint64_t id = get64(entry);
        if (!id) return DIV_ERR_INVALID;
        if (has_receipt(&staged, id)) return DIV_ERR_DUPLICATE;
        staged.entries[staged.count++] = (receipt_entry_t){id, get32(entry + 8), get32(entry + 12)};
    }
    *table = staged;
    return DIV_OK;
}

typedef struct {
    uint32_t level, gold, trait, recap, books[3], book_count, upscale, items[ITEMS];
    stats_t stats;
} carryover_t;

static div_status_t redeem_legacy(receipt_t *table, const legacy_t *record, carryover_t *out)
{
    *out = (carryover_t){0};
    div_status_t status = validate_legacy(record);
    if (status != DIV_OK) return status;
    const div_legacy_record_t *c = &record->common;
    if (has_receipt(table, c->import_id)) return DIV_ERR_DUPLICATE;
    if (table->count == MAX_RECEIPTS) return DIV_ERR_BOUNDS;
    out->gold = c->gold_share;
    out->upscale = 100;
    static const uint32_t traits[] = {0, 0x100, 0x200, 0x400};
    out->trait = traits[c->mode] + c->hero_archetype;
    for (size_t i = 0; i < ITEMS; ++i) {
        uint32_t id = c->item_ids[i];
        out->items[i] = id >= 0x0800 ? 0x0100 + id % 0x0020 : id;
    }
    if (c->mode == NG_PLUS) {
        out->level = record->level;
        out->stats = record->stats;
        out->recap = record->chronicle;
        out->upscale += min32(300, (record->level - 1) * 5 + item_count(c) * 10);
    } else if (c->mode == HEIRLOOM) {
        out->level = min32(record->level, 5);
        out->stats = starter_stats(c->hero_archetype, out->level);
    } else {
        out->level = 1;
        out->stats = starter_stats(c->hero_archetype, 0);
        out->recap = record->chronicle | (c->skill_mask & SKILL_MASK);
        for (uint32_t bit = 0; bit < 16 && out->book_count < 3; ++bit)
            if (c->skill_mask & (1u << bit)) out->books[out->book_count++] = 0x300 + bit;
    }
    table->entries[table->count++] = (receipt_entry_t){c->import_id, c->mode, record->flags};
    return DIV_OK;
}

static const legacy_t heirloom_fixture = {
    .common = {.magic = LEGACY_MAGIC, .schema_version = 2, .mode = HEIRLOOM,
               .source_build = 1, .import_id = 1, .gold_share = 5000,
               .item_ids = {0x101}, .skill_mask = 0x8015, .hero_name = "Alyssa"},
    .level = 20, .stats = {42, 34, 26, 18}
};
static const legacy_t ng_fixture = {
    .common = {.magic = LEGACY_MAGIC, .schema_version = 2, .mode = NG_PLUS,
               .source_build = 1, .import_id = 3, .hero_archetype = 2,
               .gold_share = 50000, .item_ids = {0x0805, 0x0fff, 0x07ff}},
    .level = 99, .stats = {42, 34, 26, 18}, .flags = OPT_IN
};

static void test_legacy(void)
{
    uint8_t wire[V2_SIZE], saved[RECEIPT_SIZE], restored[RECEIPT_SIZE];
    legacy_t record;
    bool migrated;
    receipt_t table = {0}, reloaded = {0};
    carryover_t out;
    encode_legacy(&heirloom_fixture, wire, V1_SIZE);
    CHECK(decode_legacy(wire, V1_SIZE, &record, &migrated) == DIV_OK);
    CHECK(migrated && record.flags == MIGRATED && record.level == 1);
    encode_legacy(&record, wire, V2_SIZE);
    CHECK(memcmp(wire + 96, record.common.digest.bytes, HASH_SIZE) == 0);
    CHECK(decode_legacy(wire, V2_SIZE, &record, &migrated) == DIV_OK && !migrated);
    record.common.mode = NG_PLUS;
    CHECK(redeem_legacy(&table, &record, &out) == DIV_ERR_UNSUPPORTED);

    for (uint32_t count = 1; count <= ITEMS; ++count) {
        record = heirloom_fixture;
        record.common.import_id = 10 + count;
        for (uint32_t i = 0; i < count; ++i) record.common.item_ids[i] = 0x101 + i;
        CHECK(redeem_legacy(&table, &record, &out) == DIV_OK);
        CHECK(out.gold == 5000 && out.level == 5 && out.items[count - 1] == 0x100 + count);
    }
    record = heirloom_fixture;
    record.common.mode = CHRONICLE;
    record.common.gold_share = 1000;
    record.chronicle = 0x10000;
    CHECK(memcmp(record.common.hero_name, "Alyssa", sizeof "Alyssa") == 0);
    CHECK(redeem_legacy(&table, &record, &out) == DIV_OK);
    CHECK(out.gold == 1000 && out.trait == 0x200 && out.recap == 0x18015);
    CHECK(out.book_count == 3 && out.books[0] == 0x300 && out.books[1] == 0x302 && out.books[2] == 0x304);
    record.common.hero_name[0] = 0;
    CHECK(validate_legacy(&record) == DIV_ERR_INVALID);

    encode_legacy(&ng_fixture, wire, V2_SIZE);
    CHECK(decode_legacy(wire, V2_SIZE, &record, &migrated) == DIV_OK && !migrated);
    CHECK(redeem_legacy(&table, &record, &out) == DIV_OK);
    CHECK(out.level == 99 && out.upscale == 400 && out.gold == 50000);
    CHECK(out.stats.str == 42 && out.stats.dex == 34 && out.stats.intelligence == 26 && out.stats.con == 18);
    CHECK(out.items[0] == 0x0105 && out.items[1] == 0x011f && out.items[2] == 0x07ff);

    static const struct { size_t offset; uint32_t value; div_status_t status; } bad[] = {
        {0, 0, DIV_ERR_INVALID}, {4, 3, DIV_ERR_VERSION}, {28, 5001, DIV_ERR_BOUNDS},
        {32, 0, DIV_ERR_INVALID}, {32, 0x1000, DIV_ERR_UNSUPPORTED},
        {48, 0x41006c79, DIV_ERR_INVALID}, {48, 0x41096c79, DIV_ERR_INVALID}
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        encode_legacy(&heirloom_fixture, wire, V2_SIZE);
        put32(wire + bad[i].offset, bad[i].value);
        seal(wire, V2_SIZE);
        CHECK(decode_legacy(wire, V2_SIZE, &record, &migrated) == bad[i].status);
    }
    encode_legacy(&heirloom_fixture, wire, V2_SIZE);
    wire[V2_SIZE - 1] ^= 1;
    CHECK(decode_legacy(wire, V2_SIZE, &record, &migrated) == DIV_ERR_CHECKSUM);

    encode_receipts(&table, saved);
    CHECK(decode_receipts(&reloaded, saved, sizeof saved) == DIV_OK);
    CHECK(redeem_legacy(&reloaded, &ng_fixture, &out) == DIV_ERR_DUPLICATE);
    encode_receipts(&(receipt_t){0}, restored);
    restored[RECEIPT_SIZE - 1] ^= 1;
    CHECK(decode_receipts(&reloaded, restored, sizeof restored) == DIV_ERR_CHECKSUM);
    encode_receipts(&reloaded, restored);
    CHECK(memcmp(saved, restored, sizeof saved) == 0);
}

enum { ACT, STORY, ZONE, GENERATION, X, Y, ACT_FIELDS };
typedef struct { int32_t committed[ACT_FIELDS], pending[ACT_FIELDS]; bool validated; } transition_t;

static div_status_t commit_act(transition_t *stage)
{
    if (!stage->validated) return DIV_ERR_INVALID;
    stage->pending[GENERATION] = stage->committed[GENERATION] + 1;
    memcpy(stage->committed, stage->pending, sizeof stage->committed);
    stage->validated = false;
    return DIV_OK;
}

static div_status_t summon_doll(div_coop_state_t *state, uint32_t campaign, unsigned slot,
                                bool unlocked, bool allowed, uint32_t alive)
{
    if (campaign != DIV_CAMPAIGN_BD || state->active_act < 2 || !unlocked || !allowed)
        return DIV_ERR_UNSUPPORTED;
    if (!(alive & (1u << (slot - 2)))) return DIV_ERR_INVALID;
    state->connected_mask |= 1u << slot;
    return DIV_OK;
}

static void shared_life(div_coop_state_t *state, uint32_t hp[2], uint32_t value)
{
    hp[0] = hp[1] = state->shared_hp = min32(value, state->shared_max_hp);
    if (!state->shared_hp) state->connected_mask &= 3u;
}

static unsigned dialogue_winner(uint32_t voters, unsigned leader)
{
    unsigned lowest = (voters & 1u) ? 0u : 1u;
    return (voters & (1u << leader)) ? leader : lowest;
}

static void test_soulforge_and_acts(void)
{
    transition_t stage = {.committed = {[ACT] = 1, [GENERATION] = 1}};
    div_coop_state_t state = {.connected_mask = 3, .soul_forge_active = 1,
                              .active_act = 1, .shared_hp = 100, .shared_max_hp = 100};
    CHECK(summon_doll(&state, DIV_CAMPAIGN_BD, 2, true, true, 3) == DIV_ERR_UNSUPPORTED);
    for (int32_t act = 2; act <= 5; ++act) {
        int32_t before[ACT_FIELDS], next[] = {act, 1 << act, act + 10, act, act * 65536, -65536};
        memcpy(before, stage.committed, sizeof before);
        memcpy(stage.pending, next, sizeof next);
        CHECK(commit_act(&stage) == DIV_ERR_INVALID);
        CHECK(memcmp(stage.committed, before, sizeof before) == 0);
        memset(stage.pending, 0, sizeof stage.pending);
        CHECK(commit_act(&stage) == DIV_ERR_INVALID);
        CHECK(memcmp(stage.committed, before, sizeof before) == 0);
        memcpy(stage.pending, next, sizeof next);
        stage.validated = true;
        CHECK(commit_act(&stage) == DIV_OK);
        CHECK(memcmp(stage.committed, next, sizeof next) == 0);
        state.active_act = (uint32_t)stage.committed[ACT];
    }
    CHECK(summon_doll(&state, DIV_CAMPAIGN_DD1, 2, true, true, 3) == DIV_ERR_UNSUPPORTED);
    CHECK(summon_doll(&state, DIV_CAMPAIGN_BD, 2, false, true, 3) == DIV_ERR_UNSUPPORTED);
    CHECK(summon_doll(&state, DIV_CAMPAIGN_BD, 3, true, false, 3) == DIV_ERR_UNSUPPORTED);
    for (unsigned target = 0; target < 2; ++target) {
        uint32_t hp[2] = {state.shared_hp, state.shared_hp};
        for (unsigned owner = 0; owner < 2; ++owner)
            CHECK(summon_doll(&state, DIV_CAMPAIGN_BD, owner + 2, true, true, 3) == DIV_OK);
        CHECK(state.connected_mask == 15);
        shared_life(&state, hp, hp[target] - 25);
        shared_life(&state, hp, hp[1 - target] + 10);
        CHECK(hp[0] == 85 && hp[1] == 85);
        shared_life(&state, hp, hp[target] - min32(100, hp[target]));
        CHECK(!hp[0] && !hp[1] && !state.shared_hp && state.connected_mask == 3);
        CHECK(summon_doll(&state, DIV_CAMPAIGN_BD, target + 2, true, true, 0) == DIV_ERR_INVALID);
        shared_life(&state, hp, 100);
        CHECK(hp[0] == 100 && hp[1] == 100 && state.shared_hp == 100);
    }
    for (uint32_t votes = 1; votes <= 3; ++votes) {
        uint32_t humans = state.connected_mask & 3u;
        state.vote_mask = votes;
        state.paused = humans && (state.vote_mask & humans) == humans;
        CHECK(state.paused == (votes == 3));
    }
    const unsigned choices[] = {2, 1};
    CHECK(choices[dialogue_winner(3, 0)] == 2 && choices[dialogue_winner(3, 1)] == 1);
    CHECK(choices[dialogue_winner(1, 1)] == 2 && choices[dialogue_winner(2, 0)] == 1);
}

static void test_live_ada(void)
{
    div_sha256_t initial, after, zero = {{0}};
    uint32_t act = 0, generation = 0, baseline_generation, lethal = 0, hp = 0;
    uint32_t migrated = 0, gold = 0, substituted = 0, upscale = 0, present = 0;
    uint8_t wire[V1_SIZE];

    div_ada_campaign_reset(DIV_CAMPAIGN_BD);
    CHECK(div_ada_campaign_stage_act(1, 0, 1, 0, 0) == DIV_OK);
    CHECK(div_ada_campaign_validate_and_commit_act(1, 1, 1, &act, &generation) == DIV_OK);
    CHECK(act == 1);
    baseline_generation = generation;
    CHECK(div_ada_campaign_digest(&initial) == DIV_OK);
    CHECK(div_ada_campaign_stage_act(2, 4, 12, 0, 0) == DIV_OK);
    CHECK(div_ada_campaign_validate_and_commit_act(0, 1, 1, &act, &generation) != DIV_OK);
    CHECK(div_ada_campaign_digest(&after) == DIV_OK);
    CHECK(memcmp(&initial, &after, sizeof initial) == 0);
    CHECK(div_ada_campaign_stage_act(2, 4, 12, 0, 0) == DIV_OK);
    CHECK(div_ada_campaign_validate_and_commit_act(1, 1, 1, &act, &generation) == DIV_OK);
    CHECK(act == 2 && generation == baseline_generation + 1);
    CHECK(div_ada_campaign_soulforge_damage(0, UINT32_MAX, &lethal, &hp) == DIV_OK);
    CHECK(lethal == 1 && hp == 0);
    CHECK(div_ada_campaign_digest(&after) == DIV_OK);
    CHECK(memcmp(&after, &zero, sizeof after) != 0);

    CHECK(div_ada_campaign_stage_act(3, 1, 3, 0, 0) == DIV_OK);
    CHECK(div_ada_campaign_digest(&initial) == DIV_OK);
    CHECK(div_ada_campaign_reset_to_act(DIV_CAMPAIGN_BD, 6) == DIV_ERR_BOUNDS);
    CHECK(div_ada_campaign_digest(&after) == DIV_OK);
    CHECK(memcmp(&after, &initial, sizeof after) == 0);
    CHECK(div_ada_campaign_reset_to_act(99, 1) == DIV_ERR_INVALID);
    CHECK(div_ada_campaign_digest(&after) == DIV_OK);
    CHECK(memcmp(&after, &initial, sizeof after) == 0);
    CHECK(div_ada_campaign_reset_to_act(DIV_CAMPAIGN_DD1, 2) == DIV_ERR_BOUNDS);
    CHECK(div_ada_campaign_digest(&after) == DIV_OK);
    CHECK(memcmp(&after, &initial, sizeof after) == 0);
    CHECK(div_ada_campaign_validate_and_commit_act(1, 1, 1, &act, &generation) == DIV_OK && act == 3);
    CHECK(div_ada_campaign_reset_to_act(DIV_CAMPAIGN_BD, 4) == DIV_OK);
    CHECK(div_ada_campaign_stage_act(5, 0, 5, 0, 0) == DIV_OK);
    CHECK(div_ada_campaign_validate_and_commit_act(1, 1, 1, &act, &generation) == DIV_OK && act == 5);

    div_ada_campaign_reset(DIV_CAMPAIGN_DD1);
    CHECK(div_ada_campaign_digest(&initial) == DIV_OK);
    CHECK(div_ada_campaign_soulforge_sync(50, 100) == DIV_ERR_INVALID);
    CHECK(div_ada_campaign_digest(&after) == DIV_OK);
    CHECK(memcmp(&initial, &after, sizeof initial) == 0);

    div_ada_legacy_reset();
    encode_legacy(&heirloom_fixture, wire, sizeof wire);
    CHECK(div_ada_legacy_deserialize_and_redeem(wire, sizeof wire, &migrated, &gold,
                                               &substituted, &upscale) == DIV_OK);
    CHECK(migrated == 1);
    CHECK(div_ada_legacy_has_receipt(heirloom_fixture.common.import_id, &present) == DIV_OK);
    CHECK(present == 1);
    CHECK(div_ada_legacy_deserialize_and_redeem(wire, sizeof wire, &migrated, &gold,
                                               &substituted, &upscale) == DIV_ERR_DUPLICATE);
    CHECK(div_ada_legacy_digest(&after) == DIV_OK);
    CHECK(memcmp(&after, &zero, sizeof after) != 0);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i += 2) {
        bool v1 = strcmp(argv[i], "--dump-v1") == 0;
        if (i + 1 >= argc || (!v1 && strcmp(argv[i], "--dump-v2") != 0)) {
            fprintf(stderr, "usage: %s [--dump-v1 path] [--dump-v2 path]\n", argv[0]);
            return EXIT_FAILURE;
        }
        uint8_t wire[V2_SIZE];
        size_t size = v1 ? V1_SIZE : V2_SIZE;
        encode_legacy(v1 ? &heirloom_fixture : &ng_fixture, wire, size);
        FILE *file = fopen(argv[i + 1], "wb");
        CHECK(file != NULL);
        bool wrote = fwrite(wire, 1, size, file) == size;
        CHECK(fclose(file) == 0 && wrote);
    }
    test_sha256();
    test_legacy();
    test_soulforge_and_acts();
    divinity_init();
    test_live_ada();
    divinity_final();
    puts("PASS: SHA-256, legacy carryover and receipts, Soul Forge and BD Acts");
    return EXIT_SUCCESS;
}
