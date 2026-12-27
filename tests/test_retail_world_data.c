/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/formats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "CHECK failed at line %d: %s\n", __LINE__, #expr); abort(); } } while (0)

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void)
{
    /* 1. telpstates.000 */
    uint8_t ts[4 + 2 * 8] = {0};
    put32(ts, 2u);
    put32(ts + 4, 696u); put32(ts + 8, 1u);
    put32(ts + 12, 697u); put32(ts + 16, 0u);
    div_telpstate_table_t tt = {0};
    CHECK(div_telpstates_parse(ts, sizeof ts, &tt) == DIV_OK);
    CHECK(tt.count == 2u && tt.entries[0].id == 696u && tt.entries[0].state == 1u);
    div_telpstates_free(&tt);

    /* 2. quest_log.000 (ML3ID\0 + ver + 2x30B) */
    uint8_t ql[10 + 2 * 30] = {0};
    memcpy(ql, "ML3ID\0", 6u);
    put32(ql + 6, 1u);
    put32(ql + 10, 1u); put32(ql + 14, 2u);
    put32(ql + 40, 2u); put32(ql + 44, 1u);
    div_quest_log_table_t qt = {0};
    CHECK(div_quest_log_parse_full(ql, sizeof ql, &qt) == DIV_OK);
    CHECK(qt.version == 1u && qt.count == 2u && qt.entries[0].state == 2u && qt.entries[1].id == 2u);
    div_quest_log_free(&qt);
    CHECK(div_quest_log_parse_full(ql, sizeof ql - 3u, &qt) != DIV_OK);

    /* 3. props.000 */
    uint8_t pr[4 + 4 + 10 + 4 + 3 * 4] = {0};
    put32(pr, 1u);
    put32(pr + 4, 10u);
    memcpy(pr + 8, "TestSkill", 10u);
    put32(pr + 18, 3u);
    put32(pr + 22, 5u); put32(pr + 26, 10u); put32(pr + 30, 15u);
    div_skill_prop_table_t pt = {0};
    CHECK(div_props_parse(pr, sizeof pr, &pt) == DIV_OK);
    const div_skill_prop_entry_t *pe = div_props_find(&pt, "testskill");
    CHECK(pe != NULL && pe->value_count == 3u && pe->values[2] == 15);
    div_props_free(&pt);

    /* 4. osiobjects.000 */
    uint8_t oo[4 + 2 * 8] = {0};
    put32(oo, 2u);
    put32(oo + 4, 0u); put32(oo + 8, 17u);
    put32(oo + 12, 1u); put32(oo + 16, 42u);
    div_osiobject_table_t ot = {0};
    CHECK(div_osiobjects_parse(oo, sizeof oo, &ot) == DIV_OK);
    CHECK(ot.count == 2u && ot.entries[1].object_id == 42u);
    div_osiobjects_free(&ot);

    /* 5. location.000 */
    uint8_t loc[128] = {0};
    size_t p = 0;
    memcpy(loc + p, "Divinity LocationsV1.0", 23u); p += 23u;
    put32(loc + p, 10u); p += 4u;
    memcpy(loc + p, "StoryV1.0", 10u); p += 10u;
    put32(loc + p, 1u); p += 4u;
    put32(loc + p, 11072u); put32(loc + p + 4, 37552u); put32(loc + p + 8, 0xFFFFFFFFu);
    put32(loc + p + 12, 10u); p += 16u;
    memcpy(loc + p, "stps_hero", 10u); p += 10u;
    div_location_table_t lt = {0};
    CHECK(div_locations_parse(loc, p, &lt) == DIV_OK);
    const div_location_entry_t *le = div_locations_find(&lt, "STPS_HERO");
    CHECK(le != NULL && le->x == 11072 && le->y == 37552 && le->z == -1);
    div_locations_free(&lt);

    /* 6. Traps.dat */
    const char *traps = "// comment\ntrap 7\n1 frames\nframe 0\nteleport to \"arena_exit\"\n";
    div_trap_table_t trt = {0};
    CHECK(div_traps_dat_parse(traps, strlen(traps), &trt) == DIV_OK);
    CHECK(trt.count == 1u && trt.entries[0].trap_id == 7u && strcmp(trt.entries[0].teleport_target, "arena_exit") == 0);
    div_traps_free(&trt);

    /* 7. itemgen.txt */
    const char *ig = "new entry\nStrength\nMin level 2\nChance 50\nPrefix \"Iron\"\nmin value 1\nmax value 3\ngold 120\nuse on weapons\nuse on rings\nUniqueID 9\n";
    div_itemgen_table_t it = {0};
    CHECK(div_itemgen_parse(ig, strlen(ig), &it) == DIV_OK);
    CHECK(it.count == 1u && strcmp(it.entries[0].affix, "Iron") == 0 && it.entries[0].slot_mask == 5u && it.entries[0].gold == 120);
    div_itemgen_free(&it);

    /* 8. books.txt */
    const char *bk = "[bookentry] 1 -1 0\nA Short Tome\n[Some lore text here]\n";
    div_book_table_t bt = {0};
    CHECK(div_books_parse(bk, strlen(bk), &bt) == DIV_OK);
    CHECK(bt.count == 1u && bt.entries[0].id == 1 && strcmp(bt.entries[0].title, "A Short Tome") == 0);
    div_books_free(&bt);

    puts("test_retail_world_data: OK");
    return 0;
}
