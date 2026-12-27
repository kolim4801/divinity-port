/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Synthetic unit tests for retail world population, Osiris name lookup, and BD creature mapping. */
#include "divinity/formats.h"
#include "div_world_sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void)
{
    /* Verify BD creature directory mapping covers all major retail classes. */
    CHECK(strcmp(div_bd_creature_dir_for_name("Wild Boar"), "boar") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("Air Elemental"), "ElementalAir") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("LavaCrawler"), "LavaCrawler") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("RaanSkeleton"), "RaanSkeleton") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("Ghost Watcher"), "Samuel") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("Cave Spider"), "Spider") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("StoneBiter"), "StoneBiter") == 0);
    CHECK(strcmp(div_bd_creature_dir_for_name("Imp Jailer"), "Imp") == 0);

    /* Build a minimal synthetic DD1 data.000 buffer with Agents + Osirisobjects + Osirisnames. */
    uint8_t *buf = calloc(1, 8192u);
    CHECK(buf != NULL);
    size_t pos = 0u;
    const char *ag_hdr = "AgentsV0.935 25-02-2002";
    memcpy(buf + pos, ag_hdr, strlen(ag_hdr) + 1u); pos += strlen(ag_hdr) + 1u;

    /* Synthetic NPC 1: Town Healer */
    put32(buf + pos, 8u); pos += 4u;
    memcpy(buf + pos, "new npc", 8u); pos += 8u;
    size_t rec = pos;
    put32(buf + rec, 1u);
    put32(buf + rec + 4u, 6000u);
    put32(buf + rec + 8u, 4800u);
    put32(buf + rec + 0x35cu, 120u);
    put32(buf + rec + 0x360u, 5u);
    put32(buf + rec + 0x368u, 11u);
    memcpy(buf + rec + 0x36cu, "TownHealer", 11u);
    put32(buf + rec + 0x36cu + 11u, 12u);
    memcpy(buf + rec + 0x36cu + 15u, "Town Healer", 12u);
    pos = rec + 0x400u;

    /* Synthetic NPC 2: Orc Raider */
    put32(buf + pos, 8u); pos += 4u;
    memcpy(buf + pos, "new npc", 8u); pos += 8u;
    rec = pos;
    put32(buf + rec, 1u);
    put32(buf + rec + 4u, 6200u);
    put32(buf + rec + 8u, 4900u);
    put32(buf + rec + 0x35cu, 80u);
    put32(buf + rec + 0x360u, 3u);
    put32(buf + rec + 0x368u, 11u);
    memcpy(buf + rec + 0x36cu, "Orc_Raider", 11u);
    put32(buf + rec + 0x36cu + 11u, 11u);
    memcpy(buf + rec + 0x36cu + 15u, "Orc Raider", 11u);
    pos = rec + 0x400u;

    const char *eg_hdr = "EggsV0.935 25-02-2002";
    memcpy(buf + pos, eg_hdr, strlen(eg_hdr) + 1u); pos += strlen(eg_hdr) + 1u;

    const char *oo_hdr = "OsirisobjectsV0.935 25-02-2002";
    memcpy(buf + pos, oo_hdr, strlen(oo_hdr) + 1u); pos += strlen(oo_hdr) + 1u;
    put32(buf + pos, 1u); pos += 4u;
    put32(buf + pos, 7u); put32(buf + pos + 4u, 1234u); pos += 8u;

    const char *on_hdr = "OsirisnamesV0.935 25-02-2002";
    memcpy(buf + pos, on_hdr, strlen(on_hdr) + 1u); pos += strlen(on_hdr) + 1u;
    put32(buf + pos, 1u); pos += 4u;
    put32(buf + pos, 7u);
    memcpy(buf + pos + 4u, "test_portal_a", 14u);
    pos += 36u;

    const char *pi_hdr = "PlayerInfoV0.935 25-02-2002";
    memcpy(buf + pos, pi_hdr, strlen(pi_hdr) + 1u); pos += strlen(pi_hdr) + 1u;

    div_retail_world_pop_t pop = {0};
    CHECK(div_retail_world_pop_parse_data000(buf, pos, false, &pop) == DIV_OK);
    CHECK(pop.agent_count == 2u);
    CHECK(pop.agents[0].is_merchant);
    CHECK(!pop.agents[0].is_hostile);
    CHECK(pop.agents[1].is_hostile);
    CHECK(strcmp(pop.agents[1].display_name, "Orc Raider") == 0);
    CHECK(pop.osiris_obj_count == 1u);
    CHECK(pop.osiris_name_count == 1u);
    const char *onm = div_retail_world_pop_find_osiris_name(&pop, 1234u);
    CHECK(onm && strcmp(onm, "test_portal_a") == 0);
    CHECK(div_retail_world_pop_find_osiris_name(&pop, 9999u) == NULL);

    /* Verify streaming into div_world_sim_t deduplicates properly. */
    div_world_sim_t sim;
    div_world_sim_init(&sim, false, false, 6000.0, 4800.0);
    size_t added1 = div_world_sim_stream_retail_population(&sim, &pop, 1024.0);
    CHECK(added1 == 2u);
    size_t added2 = div_world_sim_stream_retail_population(&sim, &pop, 1024.0);
    CHECK(added2 == 0u);
    div_world_sim_free(&sim);

    /* Verify synthetic items.000 scan. */
    uint8_t ibuf[64] = {0};
    put32(ibuf + 4u, 11u);
    memcpy(ibuf + 8u, "Iron Dagger", 11u);
    put32(ibuf + 19u, 0xFFFFFFFFu);
    CHECK(div_retail_world_pop_parse_items000(ibuf, sizeof ibuf, &pop) == DIV_OK);
    CHECK(pop.item_count == 1u);
    CHECK(pop.items[0].kind == DIV_ITEM_WEAPON);

    div_retail_world_pop_free(&pop);
    free(buf);
    puts("test_retail_world_pop: PASS");
    return 0;
}
