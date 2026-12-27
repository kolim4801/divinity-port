#include "divinity/abi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Reference checks and live Wave 4 C ABI checks. */
_Static_assert(DIV_CAMPAIGN_RIFT == 4u, "rift campaign");
_Static_assert(DIV_RULE_RANDOMIZER == 2u, "randomizer flag");
_Static_assert(DIV_RULE_ENDLESS_RIFT == 4u, "endless rift flag");
_Static_assert(DIV_MAX_PLAYERS == 4u, "party limit");

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #expr); \
    return EXIT_FAILURE; \
} } while (0)

static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

static uint16_t crc16(const uint8_t *data, size_t size)
{
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < size; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned j = 0; j < 8; ++j)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

static bool encode(uint64_t seed, unsigned floor, unsigned party, char code[25])
{
    if (!floor || floor > UINT16_MAX || !party || party > DIV_MAX_PLAYERS)
        return false;
    uint8_t data[15] = {1};
    for (unsigned i = 0; i < 8; ++i)
        data[8 - i] = (uint8_t)(seed >> (8 * i));
    data[9] = (uint8_t)(floor >> 8);
    data[10] = (uint8_t)floor;
    data[11] = (uint8_t)party;
    uint16_t crc = crc16(data, 13);
    data[13] = (uint8_t)(crc >> 8);
    data[14] = (uint8_t)crc;
    unsigned bits = 0, acc = 0, n = 0;
    for (unsigned i = 0; i < 15; ++i) {
        acc = (acc << 8) | data[i];
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            code[n++] = alphabet[(acc >> bits) & 31];
        }
    }
    code[n] = '\0';
    return true;
}

enum result { OK, INVALID, CHECKSUM };

static enum result decode(const char *code, uint64_t *seed, unsigned *floor, unsigned *party)
{
    uint8_t data[15] = {0};
    if (strlen(code) != 24)
        return INVALID;
    for (unsigned i = 0; i < 24; ++i) {
        char ch = code[i];
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        const char *digit = strchr(alphabet, ch);
        if (!digit)
            return INVALID;
        for (unsigned j = 0; j < 5; ++j) {
            unsigned bit = i * 5 + j;
            data[bit / 8] |= (((unsigned)(digit - alphabet) >> (4 - j)) & 1u) << (7 - bit % 8);
        }
    }
    if (crc16(data, 13) != ((data[13] << 8) | data[14]))
        return CHECKSUM;
    if (data[0] != 1 || data[12] || !data[11] || data[11] > DIV_MAX_PLAYERS ||
        (!data[9] && !data[10]))
        return INVALID;
    *seed = 0;
    for (unsigned i = 1; i <= 8; ++i)
        *seed = (*seed << 8) | data[i];
    *floor = (data[9] << 8) | data[10];
    *party = data[11];
    return OK;
}

static int normalize(int raw, bool bd, int minimum)
{
    int64_t value = bd ? (int64_t)raw * 2 / 3 : raw;
    return value < minimum ? minimum : value > 100000 ? 100000 : (int)value;
}

static uint64_t next_random(uint64_t *cursor)
{
    uint64_t x = (*cursor += UINT64_C(0x9e3779b97f4a7c15));
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

enum kind { KEY, GATE, LOOT };
static const struct { enum kind kind; unsigned original; bool critical; } items[] = {
    {KEY, 7, false}, {KEY, 8, true}, {GATE, 9, false}, {GATE, 11, true},
    {LOOT, 3, true}, {LOOT, 2, false}, {LOOT, 4, false}, {LOOT, 5, false}
};
enum { ITEM_COUNT = sizeof items / sizeof items[0] };

static void shuffle(uint64_t seed, unsigned out[ITEM_COUNT])
{
    unsigned nodes[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    unsigned remaining = 10;
    uint64_t cursor = seed ^ (UINT64_C(1) << 32);
    for (unsigned i = 0; i < ITEM_COUNT; ++i) {
        if (items[i].critical || items[i].kind == KEY || items[i].kind == GATE) {
            out[i] = items[i].original;
        } else {
            unsigned pick = next_random(&cursor) % remaining;
            out[i] = nodes[pick];
            nodes[pick] = nodes[--remaining];
        }
    }
}

enum { STACK = 99, LOADOUTS = 4, NOTES = 32 };

static bool reserve(bool *used, unsigned limit, unsigned slot)
{
    if (!slot || slot > limit || used[slot - 1])
        return false;
    used[slot - 1] = true;
    return true;
}

/* Two destination slots for the same potion, zero denotes an empty slot. */
static bool transfer(unsigned *src, unsigned dst[2], unsigned qty)
{
    if (!qty || qty > *src || qty > 2 * STACK - dst[0] - dst[1])
        return false;
    unsigned first = dst[0] ? 0 : 1;
    unsigned room = STACK - dst[first];
    unsigned moved = qty < room ? qty : room;
    dst[first] += moved;
    dst[1 - first] += qty - moved;
    *src -= qty;
    return true;
}

int main(void)
{
    char code[25];
    uint64_t seed;
    unsigned floor, party;
    CHECK(crc16((const uint8_t *)"123456789", 9) == 0x29b1);
    CHECK(encode(UINT64_C(0x0123456789abcdef), 0x1234, 4, code));
    CHECK(strcmp(code, "040J6HB7H6NWVVRJ6G201RHY") == 0);
    CHECK(decode("040j6hb7h6nwvvrj6g201rhy", &seed, &floor, &party) == OK);
    CHECK(seed == UINT64_C(0x0123456789abcdef) && floor == 0x1234 && party == 4);
    code[3] = 'K';
    CHECK(decode(code, &seed, &floor, &party) == CHECKSUM);
    code[3] = 'I';
    CHECK(decode(code, &seed, &floor, &party) == INVALID);
    for (unsigned p = 1; p <= 4; ++p) {
        uint64_t input = p == 1 ? 0 : UINT64_MAX;
        unsigned level = p == 1 ? 1 : 65535;
        CHECK(encode(input, level, p, code));
        CHECK(decode(code, &seed, &floor, &party) == OK);
        CHECK(seed == input && floor == level && party == p);
    }
    CHECK(!encode(1, 1, 0, code) && !encode(1, 1, 5, code));
    CHECK(!encode(1, 0, 1, code) && !encode(1, 65536, 1, code));
    CHECK(normalize(100, false, 1) == normalize(150, true, 1));
    CHECK(normalize(151, true, 0) == 100 && normalize(-1, false, 1) == 1);
    CHECK(normalize(INT32_MAX, true, 0) == 100000);

    unsigned a[ITEM_COUNT], b[ITEM_COUNT], c[ITEM_COUNT];
    shuffle(42, a);
    shuffle(42, b);
    shuffle(43, c);
    CHECK(memcmp(a, b, sizeof a) == 0 && memcmp(a, c, sizeof a) != 0);
    CHECK(a[0] == 7 && a[1] == 8 && a[2] == 9 && a[3] == 11 && a[4] == 3);
    for (unsigned i = 0; i < ITEM_COUNT; ++i) {
        CHECK(a[i] >= 2 && a[i] <= 11);
        if (items[i].kind != LOOT || items[i].critical)
            CHECK(c[i] == items[i].original);
    }

    bool presets[LOADOUTS] = {false}, notes[NOTES] = {false};
    for (unsigned i = 1; i <= 4; ++i)
        CHECK(reserve(presets, LOADOUTS, i));
    CHECK(!reserve(presets, LOADOUTS, 5));
    for (unsigned i = 1; i <= 32; ++i)
        CHECK(reserve(notes, NOTES, i));
    CHECK(!reserve(notes, NOTES, 0) && !reserve(notes, NOTES, 33));
    CHECK(!reserve(notes, NOTES, 32));

    for (unsigned x = 0; x <= 99; ++x) {
        for (unsigned y = 0; y <= 99; ++y) {
            for (unsigned qty = 0; qty <= 100; ++qty) {
                unsigned src = 99, dst[2] = {x, y};
                bool ok = transfer(&src, dst, qty);
                CHECK(ok == (qty > 0 && qty <= 99 && x + y + qty <= 198));
                CHECK(src + dst[0] + dst[1] == 99 + x + y);
                CHECK(dst[0] <= 99 && dst[1] <= 99);
                if (ok) {
                    CHECK(src == 99 - qty);
                    if (!x && y && y + qty <= 99)
                        CHECK(!dst[0] && dst[1] == y + qty);
                } else {
                    CHECK(src == 99 && dst[0] == x && dst[1] == y);
                }
            }
        }
    }
    divinity_init();
    div_sha256_t first, second, zero = {{0}};
    uint32_t rooms = 0, waves = 0, reachable = 0, count = 0;
    div_ada_rifts_reset(12345);
    CHECK(div_ada_rifts_generate_floor(12345, 1, &rooms, &waves) == DIV_OK);
    CHECK(rooms > 0 && waves > 0);
    CHECK(div_ada_rifts_digest(&first) == DIV_OK);
    div_ada_rifts_reset(12345);
    CHECK(div_ada_rifts_generate_floor(12345, 1, &rooms, &waves) == DIV_OK);
    CHECK(div_ada_rifts_digest(&second) == DIV_OK);
    CHECK(memcmp(&first, &second, sizeof first) == 0);

    div_ada_randomizer_reset();
    CHECK(div_ada_randomizer_commit_default(42, &reachable) == DIV_OK && reachable == 1);
    CHECK(div_ada_randomizer_digest(&first) == DIV_OK);
    div_ada_randomizer_reset();
    CHECK(div_ada_randomizer_commit_default(42, &reachable) == DIV_OK && reachable == 1);
    CHECK(div_ada_randomizer_digest(&second) == DIV_OK);
    CHECK(memcmp(&first, &second, sizeof first) == 0);

    div_ada_qol_reset();
    CHECK(div_ada_qol_add_map_note(1, 10, 5, 6, 2) == DIV_OK);
    CHECK(div_ada_qol_map_note_count(&count) == DIV_OK && count == 1);
    CHECK(div_ada_qol_add_map_note(1, 10, 5, 6, 2) != DIV_OK);
    CHECK(div_ada_qol_digest(&first) == DIV_OK);
    CHECK(memcmp(&first, &zero, sizeof first) != 0);

    uint32_t looted, remaining;
    div_sha256_t low_pan_digest, high_pan_digest;
    div_ada_qol_reset();
    CHECK(div_ada_qol_digest(&first) == DIV_OK);
    CHECK(div_ada_qol_loot_all(1, 150, &looted, &remaining) == DIV_OK);
    CHECK(looted == 150 && remaining == 0);
    CHECK(div_ada_qol_loot_all(1, 3200, &looted, &remaining) == DIV_OK);
    CHECK(looted == 3018 && remaining == 182 && looted + remaining == 3200);
    CHECK(div_ada_qol_loot_all(1, 25, &looted, &remaining) == DIV_OK);
    CHECK(looted == 0 && remaining == 25);
    div_ada_qol_set_controls(1, 0, 150);
    CHECK(div_ada_qol_loot_all(1, 10, &looted, &remaining) == DIV_ERR_UNSUPPORTED);
    CHECK(looted == 0 && remaining == 10);
    CHECK(div_ada_qol_digest(&second) == DIV_OK);
    CHECK(memcmp(&first, &second, sizeof first) != 0);

    div_ada_qol_set_controls(0, 1, 10);
    CHECK(div_ada_qol_digest(&low_pan_digest) == DIV_OK);
    div_ada_qol_set_controls(0, 1, 999);
    CHECK(div_ada_qol_digest(&high_pan_digest) == DIV_OK);
    CHECK(memcmp(&low_pan_digest, &high_pan_digest, sizeof low_pan_digest) != 0);
    div_ada_qol_set_controls(0, 1, 50);
    CHECK(div_ada_qol_digest(&second) == DIV_OK);
    CHECK(memcmp(&low_pan_digest, &second, sizeof low_pan_digest) == 0);
    div_ada_qol_set_controls(0, 1, 300);
    CHECK(div_ada_qol_digest(&second) == DIV_OK);
    CHECK(memcmp(&high_pan_digest, &second, sizeof high_pan_digest) == 0);
    CHECK(div_ada_qol_loot_all(2, 0, &looted, &remaining) == DIV_OK);
    CHECK(looted == 0 && remaining == 0);
    CHECK(div_ada_qol_loot_all(0, 1, &looted, &remaining) == DIV_ERR_BOUNDS);
    CHECK(div_ada_qol_loot_all(5, 1, &looted, &remaining) == DIV_ERR_BOUNDS);
    CHECK(div_ada_qol_loot_all(1, 1, NULL, &remaining) == DIV_ERR_INVALID);
    CHECK(div_ada_qol_loot_all(1, 1, &looted, NULL) == DIV_ERR_INVALID);
    divinity_final();
    puts("PASS: Wave 4C C reference and live ABI checks");
    return EXIT_SUCCESS;
}
