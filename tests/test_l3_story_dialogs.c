/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#endif
#include "divinity/osiris.h"
#include "divinity/formats.h"
#include "div_story_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
typedef struct { uint8_t b[1024]; size_t n; } writer_t;
static void u32(writer_t *w, uint32_t v) { CHECK(w->n + 4 <= sizeof w->b); for (unsigned i = 0; i < 4; ++i) w->b[w->n++] = (uint8_t)(v >> (8u * i)); }
static void bytes(writer_t *w, const void *p, size_t n) { CHECK(n <= sizeof w->b - w->n); memcpy(w->b + w->n, p, n); w->n += n; }
static void zeros(writer_t *w, size_t n) { CHECK(n <= sizeof w->b - w->n); memset(w->b + w->n, 0, n); w->n += n; }
static void encoded(writer_t *w, const char *s) { while (*s) { CHECK(w->n < sizeof w->b); w->b[w->n++] = (uint8_t)*s++ ^ DIV_OSIRIS_XOR_KEY; } CHECK(w->n < sizeof w->b); w->b[w->n++] = DIV_OSIRIS_XOR_KEY; }
static bool all_zero(const void *p, size_t n) { const unsigned char *b = p; for (size_t i = 0; i < n; ++i) if (b[i]) return false; return true; }

static void test_story000_compiled(void)
{
    writer_t w = {0};
    const char header[] = "\0Osiris v1\0\x01\x00\x00\x00rt\0";
    bytes(&w, header, sizeof header - 1); zeros(&w, 0xba - w.n);
    u32(&w, 0); u32(&w, 1); encoded(&w, "Ident"); zeros(&w, 17);
    u32(&w, 2); u32(&w, 7); zeros(&w, 29); encoded(&w, "Alpha"); u32(&w, 0);
    zeros(&w, 34); encoded(&w, "Beta"); u32(&w, 0);
    div_osiris_compiled_story_t story = {0}; uint32_t loaded = 0, present = 0;
    CHECK(div_story000_parse_compiled(w.b, w.n, &story) == DIV_OK);
    CHECK(story.func_count == 2 && story.rete_node_count == 7);
    CHECK(strcmp(story.funcs[0].name, "Alpha") == 0 && strcmp(story.funcs[1].name, "Beta") == 0);
    CHECK(div_story000_load_into_ada(&story, &loaded) == DIV_OK && loaded == 2);
    CHECK(div_ada_osiris_has_fact(1, &present) == DIV_OK && present);
    story.stored_func_count = DIV_OSIRIS_MAX_FACTS + 1u;
    CHECK(div_story000_load_into_ada(&story, &loaded) == DIV_ERR_BOUNDS && loaded == 0);
    CHECK(div_ada_osiris_has_fact(1, &present) == DIV_OK && present);
    CHECK(div_ada_osiris_has_fact(2, &present) == DIV_OK && present);
    div_story000_compiled_free(&story);
    memset(&story, 0xa5, sizeof story);
    CHECK(div_story000_parse_compiled(w.b, w.n - 1, &story) != DIV_OK && all_zero(&story, sizeof story));
    div_story000_compiled_free(&story);
}

static void test_dd1_dialog_ids(void)
{
    writer_t w = {0}; u32(&w, 1); u32(&w, 1); u32(&w, 9); size_t name = w.n;
    bytes(&w, "test_flag", 9); u32(&w, 7); u32(&w, 1); u32(&w, 7); bytes(&w, "TestNpc", 7); u32(&w, 42);
    div_dd1_dialog_ids_t ids = {0};
    CHECK(div_dd1_dialog_ids_parse(w.b, w.n, &ids) == DIV_OK);
    CHECK(strcmp(div_dd1_dialog_ids_find_flag(&ids, 7), "test_flag") == 0);
    CHECK(strcmp(div_dd1_dialog_ids_find_dialog(&ids, 42), "TestNpc") == 0);
    CHECK(!div_dd1_dialog_ids_find_flag(&ids, 8) && !div_dd1_dialog_ids_find_dialog(&ids, 43));
    div_dd1_dialog_ids_free(&ids);
    w.b[w.n] = 1; CHECK(div_dd1_dialog_ids_parse(w.b, w.n + 1, &ids) != DIV_OK && all_zero(&ids, sizeof ids));
    w.b[name + 2] = 0; CHECK(div_dd1_dialog_ids_parse(w.b, w.n, &ids) != DIV_OK && all_zero(&ids, sizeof ids));
    div_dd1_dialog_ids_free(&ids);
}

static void test_dd1_dialog_txt(void)
{
    writer_t w = {0}; u32(&w, 1); u32(&w, 0); u32(&w, 2);
    u32(&w, 0); u32(&w, 10); u32(&w, 10); u32(&w, 4);
    const uint8_t pool[] = { 'I',0, 'f',0, 'm',0, 'm',0, 'p',0, 0x3e,0xd8, 0x01,0xde };
    bytes(&w, pool, sizeof pool);
    div_dd1_dialog_txt_t txt = {0}; char out[16];
    CHECK(div_dd1_dialog_txt_parse(w.b, w.n, &txt) == DIV_OK);
    CHECK(div_dd1_dialog_txt_get(&txt, 0, out, sizeof out) == DIV_OK && strcmp(out, "Hello") == 0);
    CHECK(div_dd1_dialog_txt_get(&txt, 1, out, sizeof out) == DIV_OK && strcmp(out, "\xf0\x9f\x98\x80") == 0);
    for (size_t cap = 1; cap <= 4; ++cap) { memset(out, 0xa5, sizeof out); CHECK(div_dd1_dialog_txt_get(&txt, 1, out, cap) == DIV_ERR_BOUNDS && out[0] == 0); }
    CHECK(div_dd1_dialog_txt_get(&txt, 2, out, sizeof out) == DIV_ERR_BOUNDS);
    div_dd1_dialog_txt_free(&txt);
}

static void test_dd1_dialogs_div(void)
{
    writer_t w = {0}; u32(&w, 1); u32(&w, 0); u32(&w, 0); u32(&w, 1); u32(&w, 42); u32(&w, 2);
    size_t tag = w.n, label = 0;
    for (uint32_t i = 0; i < 2; ++i) {
        u32(&w, (42u << 16) | i); u32(&w, i); u32(&w, i == 0); if (i == 0) label = w.n;
        u32(&w, 0xcdcdcdcdu); u32(&w, 0xcdcdcdcdu); u32(&w, 0xcdcdcdcdu);
        u32(&w, i == 0 ? 1 : 0); if (i == 0) u32(&w, 7);
        u32(&w, i == 0 ? 1 : 0); if (i == 0) u32(&w, 9);
        u32(&w, 0xcdcdcdcdu); u32(&w, 0xcdcdcdcdu);
        u32(&w, 0); u32(&w, 0); u32(&w, 0); u32(&w, i == 0 ? 123 : 0); u32(&w, 0);
        u32(&w, i == 0 ? 1 : 0); if (i == 0) { u32(&w, 0); u32(&w, (42u << 16) | 1u); }
    }
    div_dd1_dialogs_div_t d = {0};
    CHECK(div_dd1_dialogs_div_parse(w.b, w.n, &d) == DIV_OK);
    CHECK(d.dialog_count == 1 && d.node_count == 2 && d.link_count == 1 && d.flag_pool_count == 2);
    CHECK(d.flag_pool[d.nodes[0].cond_flags.offset] == 7 && d.flag_pool[d.nodes[0].set_flags.offset] == 9 && d.nodes[0].text_or_voice_id == 123);
    div_dd1_dialogs_div_free(&d);
    w.b[tag + 2] = 43; CHECK(div_dd1_dialogs_div_parse(w.b, w.n, &d) != DIV_OK && all_zero(&d, sizeof d)); w.b[tag + 2] = 42;
    w.b[label] = 16; w.b[label + 1] = w.b[label + 2] = w.b[label + 3] = 0;
    CHECK(div_dd1_dialogs_div_parse(w.b, w.n, &d) != DIV_OK && all_zero(&d, sizeof d));
    div_dd1_dialogs_div_free(&d);
}

static void test_dd1_runtime_gating(void)
{
    uint32_t flags[] = {7};
    div_dd1_dialog_tree_t tree = {.dialog_id = 42, .node_count = 1};
    div_dd1_dialog_node_t node = {.global_index = 0, .is_root = 1, .cond_flags = {0, 1}};
    div_dd1_named_id_t name = {.id = 42, .name = "TestNpc"};
    div_dd1_dialog_txt_entry_t entry = {.byte_length = 10};
    uint8_t pool[] = {'I', 0, 'f', 0, 'm', 0, 'm', 0, 'p', 0};
    div_story_runtime_t rt = {0};
    rt.has_dd1_dialogs = true;
    rt.dd1_div.dialog_count = 1; rt.dd1_div.dialogs = &tree;
    rt.dd1_div.node_count = 1; rt.dd1_div.nodes = &node;
    rt.dd1_div.flag_pool_count = 1; rt.dd1_div.flag_pool = flags;
    rt.dd1_ids.dialog_count = 1; rt.dd1_ids.dialogs = &name;
    rt.dd1_txt.count = 1; rt.dd1_txt.entries = &entry;
    rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = sizeof pool;
    div_story_dialog_t d;
    memset(&d, 0xa5, sizeof d);
    CHECK(!div_story_runtime_build_dd1_tree(&rt, 42, UINT32_MAX, &d) && all_zero(&d, sizeof d));
    memset(&d, 0xa5, sizeof d);
    CHECK(!div_story_runtime_build_dd1_tree(&rt, 42, 99, &d) && all_zero(&d, sizeof d));
    div_story_runtime_build_dialog(&rt, false, 0, 0, &d);
    CHECK(d.dialog_id == 42 && strcmp(d.speaker, "TestNpc") == 0);
    CHECK(strcmp(d.body, "No dialogue available.") == 0 && d.choice_count == 1);
    CHECK(strcmp(d.choices[0].text, "Farewell") == 0 && d.choices[0].effect == DIV_DLG_EFF_CLOSE);
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    div_story_runtime_build_dialog(&rt, false, 0, 0, &d);
    CHECK(d.dialog_id == 42 && strcmp(d.speaker, "TestNpc") == 0 && strcmp(d.body, "Hello") == 0);
}

static void test_dd1_runtime_navigation(void)
{
    uint32_t flags[] = {7, 8, 9};
    div_dd1_dialog_tree_t tree = {.dialog_id = 42, .node_count = 3};
    div_dd1_dialog_node_t nodes[] = {
        {.global_index = 0, .is_root = 1, .link_count = 2, .text_or_voice_id = 10},
        {.global_index = 42, .tag = 123, .set_flags = {1, 1}, .clear_flags = {2, 1}, .text_or_voice_id = 20},
        {.global_index = 7, .tag = 124, .cond_flags = {0, 1}, .clear_flags = {2, 1}}
    };
    div_dd1_dialog_link_t links[] = {{.target_tag = 123}, {.target_tag = 124}};
    div_dd1_dialog_txt_entry_t entries[43] = {0}; uint8_t pool[1] = {0};
    div_story_runtime_t rt = {0};
    rt.has_dd1_dialogs = true;
    rt.dd1_div.dialog_count = 1; rt.dd1_div.dialogs = &tree;
    rt.dd1_div.node_count = 3; rt.dd1_div.nodes = nodes;
    rt.dd1_div.link_count = 2; rt.dd1_div.links = links;
    rt.dd1_div.flag_pool_count = 3; rt.dd1_div.flag_pool = flags;
    rt.dd1_txt.count = 43; rt.dd1_txt.entries = entries; rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = sizeof pool;
    div_story_dialog_t d, child;
    memset(&d, 0xa5, sizeof d);
    CHECK(!div_story_runtime_build_dd1_tree(&rt, 42, 99, &d) && all_zero(&d, sizeof d));
    memset(&d, 0xa5, sizeof d);
    CHECK(!div_story_runtime_build_dd1_tree(&rt, 42, 7, &d) && all_zero(&d, sizeof d));
    div_story_runtime_build_dialog(&rt, false, 0, 0, &d);
    CHECK(d.voice_cue_id == 10 && d.choice_count == 1);
    CHECK(d.choices[0].node_gidx == 42 && d.choices[0].next_stage == 43);
    div_story_runtime_set_dd1_flag(&rt, 9, true);
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    nodes[2].global_index = 43;
    div_story_runtime_build_dialog(&rt, false, 0, 0, &child);
    CHECK(child.choice_count == 2 && child.choices[0].node_gidx == 42 && strcmp(child.choices[0].text, "Continue") == 0);
    CHECK(child.choices[1].node_gidx == 43 && strcmp(child.choices[1].text, "Continue") == 0);
    nodes[2].global_index = 7;
    div_story_runtime_set_dd1_flag(&rt, 7, false);
    div_story_dialog_choice_t unlinked = d.choices[0]; unlinked.node_gidx = 7;
    CHECK(div_story_runtime_choose(&rt, &unlinked, NULL, 0) == DIV_ERR_INVALID);
    CHECK(div_story_runtime_get_dd1_flag(&rt, 9));
    rt.quest_count = 1; rt.quests[0].id = 1;
    div_story_dialog_choice_t unsupported = d.choices[0]; unsupported.effect = DIV_DLG_EFF_COMPLETE_QUEST; unsupported.quest_id = 1;
    CHECK(div_story_runtime_choose(&rt, &unsupported, NULL, 0) == DIV_ERR_INVALID && !div_story_runtime_get_dd1_flag(&rt, 8) && div_story_runtime_get_dd1_flag(&rt, 9) && rt.current_dd1_open && rt.quests[0].state != DIV_QUEST_COMPLETED);
    CHECK(div_story_runtime_choose(&rt, &d.choices[0], NULL, 0) == DIV_OK);
    CHECK(div_story_runtime_get_dd1_flag(&rt, 8) && !div_story_runtime_get_dd1_flag(&rt, 9));
    div_story_runtime_build_dialog(&rt, false, 0, d.choices[0].next_stage, &child);
    CHECK(child.voice_cue_id == 20);
    CHECK(child.choices[0].effect == DIV_DLG_EFF_CLOSE && strcmp(child.choices[0].text, "Farewell") == 0);
    CHECK(child.choices[0].is_dd1 && child.choices[0].dialog_id == 42 && child.choices[0].node_gidx == 42);
    div_story_dialog_choice_t stale = child.choices[0]; stale.dialog_id = 43;
    CHECK(div_story_runtime_choose(&rt, &stale, NULL, 0) == DIV_ERR_INVALID && rt.current_dd1_open);
    stale = child.choices[0]; stale.node_gidx = 0;
    CHECK(div_story_runtime_choose(&rt, &stale, NULL, 0) == DIV_ERR_INVALID && rt.current_dd1_open);
    stale = child.choices[0]; stale.is_dd1 = false;
    CHECK(div_story_runtime_choose(&rt, &stale, NULL, 0) == DIV_OK && rt.current_dd1_open);
    CHECK(div_story_runtime_choose(&rt, &child.choices[0], NULL, 0) == DIV_OK);
    CHECK(!rt.current_dd1_open);
    div_story_runtime_set_dd1_flag(&rt, 8, false); div_story_runtime_set_dd1_flag(&rt, 9, true);
    CHECK(div_story_runtime_choose(&rt, &d.choices[0], NULL, 0) == DIV_ERR_INVALID);
    CHECK(!div_story_runtime_get_dd1_flag(&rt, 8) && div_story_runtime_get_dd1_flag(&rt, 9));
    div_story_runtime_build_dialog(&rt, false, 0, 0, &child);
    CHECK(child.voice_cue_id == 10);
}

static void test_dd1_root_refresh_and_invalid_queries(void)
{
    uint32_t flags[] = {7, 8, 9};
    div_dd1_dialog_tree_t tree = {.dialog_id = 42, .node_count = 3};
    div_dd1_dialog_node_t nodes[] = {
        {.global_index = 0, .is_root = 1, .cond_flags = {0, 1}, .clear_flags = {0, 1}, .link_count = 1},
        {.global_index = 1, .tag = 11},
        {.global_index = 2, .tag = 12, .set_flags = {1, 1}, .clear_flags = {2, 1}}
    };
    div_dd1_dialog_link_t link = {.target_tag = 11};
    div_dd1_dialog_txt_entry_t entries[3] = {0}; uint8_t pool[1] = {0};
    div_story_runtime_t rt = {0};
    rt.has_dd1_dialogs = true; rt.dd1_div.dialogs = &tree; rt.dd1_div.dialog_count = 1;
    rt.dd1_div.nodes = nodes; rt.dd1_div.node_count = 3; rt.dd1_div.links = &link; rt.dd1_div.link_count = 1;
    rt.dd1_div.flag_pool = flags; rt.dd1_div.flag_pool_count = 3;
    rt.dd1_txt.entries = entries; rt.dd1_txt.count = 3; rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = sizeof pool;
    div_story_dialog_t d, other;
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    div_story_runtime_build_dialog(&rt, false, 0, 0, &d);
    CHECK(rt.current_dd1_open && !div_story_runtime_get_dd1_flag(&rt, 7));
    CHECK(d.choice_count == 1 && d.choices[0].node_gidx == 1 && d.choices[0].is_dd1);
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    rt.dd1_choice_page = 3;
    div_story_runtime_build_dialog(&rt, false, 0, 0, &d);
    CHECK(rt.current_dd1_open && rt.current_dd1_dialog_id == 42 && rt.current_dd1_node_gidx == 0);
    CHECK(div_story_runtime_get_dd1_flag(&rt, 7) && rt.dd1_choice_page == 3);
    CHECK(d.choice_count == 1 && d.choices[0].node_gidx == 1 && d.choices[0].is_dd1);
    div_story_runtime_set_dd1_flag(&rt, 7, false);
    div_story_runtime_set_dd1_flag(&rt, 9, true);
    CHECK(!div_story_runtime_build_dd1_tree(&rt, 42, 2, &other) && all_zero(&other, sizeof other));
    CHECK(rt.current_dd1_open && rt.current_dd1_dialog_id == 42 && rt.current_dd1_node_gidx == 0 && rt.dd1_choice_page == 3);
    CHECK(!div_story_runtime_get_dd1_flag(&rt, 7) && !div_story_runtime_get_dd1_flag(&rt, 8) && div_story_runtime_get_dd1_flag(&rt, 9));
    div_story_runtime_build_dialog(&rt, false, 0, 3, &other);
    CHECK(strcmp(other.body, "No dialogue available.") == 0 && other.choice_count == 1);
    CHECK(strcmp(other.choices[0].text, "Farewell") == 0 && !rt.current_dd1_open && rt.dd1_choice_page == 0);
    CHECK(div_story_runtime_choose(&rt, &d.choices[0], NULL, 0) == DIV_ERR_INVALID);
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    div_story_runtime_build_dialog(&rt, false, 0, 0, &other);
    CHECK(other.choice_count == 1 && other.choices[0].node_gidx == 1 && other.choices[0].is_dd1);
    CHECK(div_story_runtime_choose(&rt, &other.choices[0], NULL, 0) == DIV_OK);
}

static void test_dd1_runtime_flag_transitions(void)
{
    uint32_t flags[] = {7, 8};
    div_dd1_dialog_tree_t tree = {.dialog_id = 0, .node_count = 4};
    div_dd1_dialog_node_t nodes[] = {
        {.global_index = 0, .is_root = 1, .set_flags = {0, 1}, .clear_flags = {1, 1}, .link_count = 2},
        {.global_index = 1, .tag = 11, .cond_flags = {0, 1}, .clear_flags = {0, 1}, .text_or_voice_id = 20, .link_offset = 2, .link_count = 1},
        {.global_index = 2, .tag = 12, .set_flags = {1, 1}},
        {.global_index = 3, .tag = 13}
    };
    div_dd1_dialog_link_t links[] = {{.target_tag = 11}, {.target_tag = 12}, {.target_tag = 13}};
    div_dd1_dialog_txt_entry_t entries[4] = {0}; uint8_t pool[1] = {0};
    div_story_runtime_t rt = {0};
    rt.has_dd1_dialogs = true;
    rt.dd1_div.dialog_count = 1; rt.dd1_div.dialogs = &tree;
    rt.dd1_div.node_count = 4; rt.dd1_div.nodes = nodes;
    rt.dd1_div.link_count = 3; rt.dd1_div.links = links;
    rt.dd1_div.flag_pool_count = 2; rt.dd1_div.flag_pool = flags;
    rt.dd1_txt.entries = entries; rt.dd1_txt.count = 4; rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = sizeof pool;
    div_story_runtime_set_dd1_flag(&rt, 8, true);
    div_story_dialog_t d, child;
    CHECK(div_story_runtime_build_dd1_tree(&rt, 0, UINT32_MAX, &d));
    CHECK(div_story_runtime_get_dd1_flag(&rt, 7) && !div_story_runtime_get_dd1_flag(&rt, 8));
    CHECK(d.choice_count == 2 && d.choices[0].is_dd1 && d.choices[0].dialog_id == 0 && d.choices[0].node_gidx == 1);
    div_story_runtime_set_dd1_flag(&rt, 7, false);
    CHECK(div_story_runtime_choose(&rt, &d.choices[0], NULL, 0) == DIV_ERR_INVALID);
    CHECK(!div_story_runtime_get_dd1_flag(&rt, 7));
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    CHECK(div_story_runtime_choose(&rt, &d.choices[0], NULL, 0) == DIV_OK);
    CHECK(rt.current_dd1_open && rt.current_dd1_node_gidx == 1);
    CHECK(div_story_runtime_choose(&rt, &d.choices[1], NULL, 0) == DIV_ERR_INVALID);
    CHECK(!div_story_runtime_get_dd1_flag(&rt, 8));
    CHECK(!div_story_runtime_get_dd1_flag(&rt, 7));
    div_story_runtime_build_dialog(&rt, false, 0, d.choices[0].next_stage, &child);
    CHECK(child.voice_cue_id == 20);
    div_story_runtime_build_dialog(&rt, false, 0, d.choices[0].next_stage, &child);
    CHECK(child.voice_cue_id == 20 && strcmp(child.body, "No dialogue available.") != 0 &&
          strcmp(child.choices[0].text, "Farewell") != 0);
    div_story_runtime_build_dialog(&rt, false, 0, d.choices[0].next_stage, &child);
    CHECK(child.voice_cue_id == 20 && strcmp(child.choices[0].text, "Farewell") != 0);
    div_story_runtime_build_dialog(&rt, true, 0, 0, &child);
    CHECK(!div_story_runtime_build_dd1_tree(&rt, 0, 1, &child));
}

static void test_dd1_long_choice(void)
{
    div_dd1_dialog_tree_t tree = {.dialog_id = 42, .node_count = 2};
    div_dd1_dialog_node_t nodes[] = {{.global_index = 0, .is_root = 1, .link_count = 1}, {.global_index = 1, .tag = 1}};
    div_dd1_dialog_link_t link = {.target_tag = 1};
    div_dd1_dialog_txt_entry_t entries[] = {{0}, {.byte_length = 300}};
    uint8_t pool[300];
    for (size_t i = 0; i < sizeof pool; i += 2) { pool[i] = 'A' + 1; pool[i + 1] = 0; }
    div_story_runtime_t rt = {0};
    rt.has_dd1_dialogs = true; rt.dd1_div.dialogs = &tree; rt.dd1_div.dialog_count = 1;
    rt.dd1_div.nodes = nodes; rt.dd1_div.node_count = 2; rt.dd1_div.links = &link; rt.dd1_div.link_count = 1;
    rt.dd1_txt.entries = entries; rt.dd1_txt.count = 2; rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = sizeof pool;
    div_story_dialog_t d;
    CHECK(div_story_runtime_build_dd1_tree(&rt, 42, UINT32_MAX, &d));
    CHECK(d.choice_count == 1 && strlen(d.choices[0].text) == 127);
    for (size_t i = 0; i < strlen(d.choices[0].text); ++i) CHECK(d.choices[0].text[i] == 'A');
}

static void test_dd1_pagination_and_invalid_choices(void)
{
    uint32_t flags[] = {7};
    div_dd1_dialog_tree_t tree = {.dialog_id = 42, .node_count = 8};
    div_dd1_dialog_node_t nodes[8] = {0};
    div_dd1_dialog_link_t links[7] = {0};
    div_dd1_dialog_txt_entry_t entries[8] = {0};
    uint8_t pool[12];
    nodes[0] = (div_dd1_dialog_node_t){.global_index = 0, .is_root = 1, .link_count = 1};
    nodes[1] = (div_dd1_dialog_node_t){.global_index = 1, .tag = 1, .cond_flags = {0, 1}, .clear_flags = {0, 1}, .link_offset = 1, .link_count = 6};
    links[0].target_tag = 1;
    for (uint32_t i = 0; i < 6; ++i) {
        nodes[i + 2] = (div_dd1_dialog_node_t){.global_index = i + 2, .tag = i + 2};
        links[i + 1].target_tag = i + 2;
        entries[i + 2].byte_offset = i * 2u; entries[i + 2].byte_length = 2;
        pool[i * 2u] = (uint8_t)('2' + i); pool[i * 2u + 1u] = 0;
    }
    div_story_runtime_t rt = {0};
    rt.has_dd1_dialogs = true; rt.dd1_div.dialogs = &tree; rt.dd1_div.dialog_count = 1;
    rt.dd1_div.nodes = nodes; rt.dd1_div.node_count = 8; rt.dd1_div.links = links; rt.dd1_div.link_count = 7;
    rt.dd1_div.flag_pool = flags; rt.dd1_div.flag_pool_count = 1;
    rt.dd1_txt.entries = entries; rt.dd1_txt.count = 8; rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = sizeof pool;
    div_story_dialog_t d, next;
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    div_story_runtime_build_dialog(&rt, false, 0, 0, &d);
    CHECK(div_story_runtime_choose(&rt, &d.choices[0], NULL, 0) == DIV_OK);
    div_story_runtime_build_dialog(&rt, false, 0, 2, &d);
    CHECK(d.choice_count == 5 && strcmp(d.choices[0].text, "1") == 0 && strcmp(d.choices[3].text, "4") == 0);
    CHECK(strcmp(d.choices[4].text, "More options...") == 0 && d.choices[4].is_page_turn);
    div_story_runtime_set_dd1_flag(&rt, 7, true);
    char msg[32];
    CHECK(div_story_runtime_choose(&rt, &d.choices[4], msg, sizeof msg) == DIV_OK && strcmp(msg, "Showing more options.") == 0);
    CHECK(div_story_runtime_get_dd1_flag(&rt, 7));
    div_story_runtime_set_dd1_flag(&rt, 7, false);
    div_story_runtime_build_dialog(&rt, false, 0, d.choices[4].next_stage, &next);
    CHECK(next.choice_count == 3 && strcmp(next.choices[0].text, "5") == 0 && strcmp(next.choices[1].text, "6") == 0);
    CHECK(strcmp(next.choices[2].text, "First options...") == 0);
    CHECK(div_story_runtime_choose(&rt, &next.choices[1], NULL, 0) == DIV_OK);
    div_story_dialog_choice_t bad = {.is_dd1 = true, .dialog_id = 43, .node_gidx = 1};
    CHECK(div_story_runtime_choose(&rt, &bad, NULL, 0) == DIV_ERR_INVALID);
    bad.dialog_id = 42; bad.node_gidx = 99;
    CHECK(div_story_runtime_choose(&rt, &bad, NULL, 0) == DIV_ERR_INVALID);
    bad.node_gidx = 2; bad.is_page_turn = true;
    CHECK(div_story_runtime_choose(&rt, &bad, NULL, 0) == DIV_ERR_INVALID);
    rt.has_dd1_dialogs = false;
    CHECK(div_story_runtime_choose(&rt, &bad, NULL, 0) == DIV_ERR_INVALID);
}

static void join(char *out, size_t cap, const char *base, const char *part) { int n = snprintf(out, cap, "%s/%s", base, part); CHECK(n > 0 && (size_t)n < cap); }
static void make_dir(const char *p) {
#ifdef _WIN32
    CHECK(CreateDirectoryA(p, NULL));
#else
    CHECK(mkdir(p, 0700) == 0);
#endif
}
static void remove_dir(const char *p) {
#ifdef _WIN32
    CHECK(RemoveDirectoryA(p));
#else
    CHECK(rmdir(p) == 0);
#endif
}
static void test_story_runtime_dd1_and_bd_recursive(void)
{
    char root[4096], path[4096];
#ifdef _WIN32
    char base[MAX_PATH]; DWORD n = GetTempPathA(MAX_PATH, base); CHECK(n > 0 && n < MAX_PATH);
    bool made = false;
    for (unsigned i = 0; i < 1000; ++i) { int k = snprintf(root, sizeof root, "%sdiv-l3-%lu-%u", base, (unsigned long)GetCurrentProcessId(), i); CHECK(k > 0 && (size_t)k < sizeof root); if (CreateDirectoryA(root, NULL)) { made = true; break; } CHECK(GetLastError() == ERROR_ALREADY_EXISTS); }
    CHECK(made);
#else
    const char *base = getenv("TMPDIR"); if (!base || !*base) base = ".";
    int n = snprintf(root, sizeof root, "%s/div-l3-XXXXXX", base); CHECK(n > 0 && (size_t)n < sizeof root && mkdtemp(root));
#endif
    const char *dirs[] = {"Acts", "Acts/Act1", "Acts/Act1/Quests", "Acts/Act1/Quests/Sub", "Acts/Act1/Dialogs", "Acts/Act1/Dialogs/00 Early", "Acts/Act1/Dialogs/01 Torture Level", "Acts/Act2", "Acts/Act2/Quests", "Acts/Act2/Quests/Sub", "Acts/Act2/Dialogs", "Acts/Act2/Dialogs/Sub"};
    const char *files[] = {"Acts/Act1/Quests/Sub/q1.qst", "Acts/Act2/Quests/Sub/q2.qst", "Acts/Act2/Dialogs/Sub/d1.dlg", "Acts/Act2/Dialogs/Sub/d1.gsm", "Acts/Act1/Dialogs/00 Early/early.dlg"};
    const char *contents[] = {"quest id 1\n", "quest id 2\n", "name \"Synthetic\"\nnode TEXT_NPC 1,0,0,0\ntext 1,0,0,0\nnode TEXT_HERO 2,0,0,0\ntext 2,0,0,0\n", "0,1,0,0,0,\"Synthetic line\"\n0,2,0,0,0,\"Choice\"\n", "name \"Early\"\n"};
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i) { join(path, sizeof path, root, dirs[i]); make_dir(path); }
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) { join(path, sizeof path, root, files[i]); FILE *f = fopen(path, "wb"); CHECK(f && fputs(contents[i], f) >= 0 && fclose(f) == 0); }
    for (unsigned i = 0; i < 8; ++i) {
        char rel[64]; int k = snprintf(rel, sizeof rel, "Acts/Act1/Dialogs/01 Torture Level/d%u.dlg", i);
        CHECK(k > 0 && (size_t)k < sizeof rel); join(path, sizeof path, root, rel);
        FILE *f = fopen(path, "wb"); CHECK(f && fputs("name \"Act1\"\n", f) >= 0 && fclose(f) == 0);
    }
    for (unsigned i = 0; i < 13; ++i) {
        char rel[64]; int k = snprintf(rel, sizeof rel, "Acts/Act2/Quests/Sub/extra%u.qst", i);
        CHECK(k > 0 && (size_t)k < sizeof rel); join(path, sizeof path, root, rel);
        FILE *f = fopen(path, "wb"); CHECK(f && fputs("quest id 1\n", f) >= 0 && fclose(f) == 0);
    }
#ifndef _WIN32
    join(path, sizeof path, root, "Acts/Act1/Quests/linked.qst"); CHECK(symlink("Sub/q1.qst", path) == 0);
    join(path, sizeof path, root, "Acts/Act1/Quests/Sub/loop"); CHECK(symlink("..", path) == 0);
#endif
    join(path, sizeof path, root, "localizations"); make_dir(path);
    join(path, sizeof path, root, "localizations/english"); make_dir(path);
    join(path, sizeof path, root, "localizations/english/dialogids.dat");
    writer_t ids = {0}; u32(&ids, 1); u32(&ids, 0); u32(&ids, 1); u32(&ids, 3); bytes(&ids, "Npc", 3); u32(&ids, 0);
    FILE *id_file = fopen(path, "wb"); CHECK(id_file && fwrite(ids.b, 1, ids.n, id_file) == ids.n && fclose(id_file) == 0);
    div_story_runtime_t rt = {0}; CHECK(div_story_runtime_init(&rt, root, false) == DIV_OK);
    CHECK(rt.dialog_id_count == 1 && !rt.has_dd1_dialogs);
    div_story_runtime_free(&rt);
    CHECK(remove(path) == 0);
    join(path, sizeof path, root, "localizations/english"); remove_dir(path);
    join(path, sizeof path, root, "localizations"); remove_dir(path);
    CHECK(div_story_runtime_init(&rt, root, true) == DIV_OK);
    CHECK(rt.all_quest_count >= 2 && rt.all_bd_dialog_count >= 1);
#ifdef _WIN32
    CHECK(rt.quest_count == 4 && rt.bd_dialog_count == 8 && rt.npc_dlg_count == 8 && rt.dialog_id_count == 10);
#else
    CHECK(rt.quest_count == 5 && rt.bd_dialog_count == 8 && rt.npc_dlg_count == 8 && rt.dialog_id_count == 10);
#endif
    for (uint32_t i = 0; i < rt.bd_dialog_count; ++i)
        CHECK(strcmp(rt.bd_dialogs[i].speaker, "Act1") == 0 && rt.bd_dialogs[i].hero_choice_count == 0);
    CHECK(rt.all_bd_dialog_count == 10 && strcmp(rt.all_bd_dialogs[9].speaker, "Synthetic") == 0 && rt.all_bd_dialogs[9].hero_choice_count == 1);
    unsigned torture_count = 0;
    for (uint32_t i = 0; i < rt.all_bd_dialog_count; ++i) if (strcmp(rt.all_bd_dialogs[i].speaker, "Act1") == 0) ++torture_count;
    CHECK(torture_count == 8);
#ifndef _WIN32
    CHECK(rt.all_quest_count == 16);
#endif
    for (uint32_t i = 0; i < rt.all_quest_count; ++i)
        for (uint32_t j = i + 1; j < rt.all_quest_count; ++j) CHECK(rt.all_quests[i].id != rt.all_quests[j].id);
    div_story_dialog_choice_t complete = {.effect = DIV_DLG_EFF_COMPLETE_QUEST, .quest_id = rt.quests[0].id};
    CHECK(div_story_runtime_choose(&rt, &complete, NULL, 0) == DIV_OK);
    CHECK(rt.quests[0].state == DIV_QUEST_COMPLETED);
    bool matched = false;
    for (uint32_t i = 0; i < rt.all_quest_count; ++i)
        if (rt.all_quests[i].id == rt.quests[0].id) { CHECK(rt.all_quests[i].state == DIV_QUEST_COMPLETED); matched = true; }
    CHECK(matched);
    div_story_runtime_set_dd1_flag(&rt, 0, true); div_story_runtime_set_dd1_flag(&rt, 2047, true); div_story_runtime_set_dd1_flag(&rt, 2048, true);
    CHECK(div_story_runtime_get_dd1_flag(&rt, 0) && div_story_runtime_get_dd1_flag(&rt, 2047) && !div_story_runtime_get_dd1_flag(&rt, 2048));
    div_story_runtime_set_dd1_flag(&rt, 0, false); div_story_runtime_set_dd1_flag(&rt, 2047, false);
    CHECK(!div_story_runtime_get_dd1_flag(&rt, 0) && !div_story_runtime_get_dd1_flag(&rt, 2047));
    div_story_runtime_free(&rt);
#ifndef _WIN32
    join(path, sizeof path, root, "Acts/Act1/Quests/linked.qst"); CHECK(unlink(path) == 0);
    join(path, sizeof path, root, "Acts/Act1/Quests/Sub/loop"); CHECK(unlink(path) == 0);
#endif
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) { join(path, sizeof path, root, files[i]); CHECK(remove(path) == 0); }
    for (unsigned i = 0; i < 8; ++i) {
        char rel[64]; int k = snprintf(rel, sizeof rel, "Acts/Act1/Dialogs/01 Torture Level/d%u.dlg", i);
        CHECK(k > 0 && (size_t)k < sizeof rel); join(path, sizeof path, root, rel); CHECK(remove(path) == 0);
    }
    for (unsigned i = 0; i < 13; ++i) {
        char rel[64]; int k = snprintf(rel, sizeof rel, "Acts/Act2/Quests/Sub/extra%u.qst", i);
        CHECK(k > 0 && (size_t)k < sizeof rel); join(path, sizeof path, root, rel); CHECK(remove(path) == 0);
    }
    for (size_t i = sizeof dirs / sizeof dirs[0]; i > 0; --i) { join(path, sizeof path, root, dirs[i - 1]); remove_dir(path); }
    remove_dir(root);
}
static void test_a3_large_bd_and_dd1_npc_binding(void)
{
    char root[4096], path[4096];
#ifdef _WIN32
    char base[MAX_PATH]; DWORD n = GetTempPathA(MAX_PATH, base); CHECK(n > 0 && n < MAX_PATH);
    bool made = false;
    for (unsigned i = 0; i < 1000; ++i) { int k = snprintf(root, sizeof root, "%sdiv-a3-%lu-%u", base, (unsigned long)GetCurrentProcessId(), i); CHECK(k > 0 && (size_t)k < sizeof root); if (CreateDirectoryA(root, NULL)) { made = true; break; } CHECK(GetLastError() == ERROR_ALREADY_EXISTS); }
    CHECK(made);
#else
    const char *base = getenv("TMPDIR"); if (!base || !*base) base = ".";
    int n = snprintf(root, sizeof root, "%s/div-a3-XXXXXX", base); CHECK(n > 0 && (size_t)n < sizeof root && mkdtemp(root));
#endif
    const char *dirs[] = {"Acts", "Acts/Act1", "Acts/Act1/Dialogs", "Acts/Act1/Dialogs/01 Torture Level"};
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i) { join(path, sizeof path, root, dirs[i]); make_dir(path); }
    /* Write a synthetic BD .dlg/.gsm with 80 nodes (>64), 10 NPC lines (>4), and 6 hero choices (>3). */
    join(path, sizeof path, root, "Acts/Act1/Dialogs/01 Torture Level/big.dlg");
    FILE *fd = fopen(path, "wb"); CHECK(fd);
    fputs("name \"Grand Archivist\"\n", fd);
    for (int i = 0; i < 10; ++i) fprintf(fd, "node TEXT_NPC %d,0,0,0\ntext %d,0,0,0\n", i + 1, i + 1);
    for (int i = 0; i < 6; ++i) fprintf(fd, "node TEXT_HERO %d,0,0,0\ntext %d,0,0,0\nconnected to <%d,0,0,0>\n", 100 + i, 100 + i, (i % 10) + 1);
    for (int i = 0; i < 64; ++i) fprintf(fd, "node BLOCK_NOP %d,0,0,0\n", 200 + i);
    CHECK(fclose(fd) == 0);
    join(path, sizeof path, root, "Acts/Act1/Dialogs/01 Torture Level/big.gsm");
    FILE *fg = fopen(path, "wb"); CHECK(fg);
    for (int i = 0; i < 10; ++i) fprintf(fg, "0,%d,0,0,0,\"NPC line %d\"\n", i + 1, i);
    for (int i = 0; i < 6; ++i) fprintf(fg, "0,%d,0,0,0,\"Hero option %d\"\n", 100 + i, i);
    CHECK(fclose(fg) == 0);

    div_story_runtime_t rt = {0};
    CHECK(div_story_runtime_init(&rt, root, true) == DIV_OK);
    CHECK(rt.all_bd_dialog_count == 1);
    CHECK(rt.all_bd_dialogs[0].npc_line_count == 10);
    CHECK(rt.all_bd_dialogs[0].hero_choice_count == 6);
    div_story_dialog_t d = {0};
    div_story_runtime_build_dialog_for_npc(&rt, true, "Grand Archivist", 0, 0, &d);
    CHECK(strcmp(d.speaker, "Grand Archivist") == 0);
    CHECK(strcmp(d.body, "NPC line 0") == 0);
    CHECK(d.choice_count == 5 && d.choices[2].is_page_turn);
    char msg[64] = {0};
    CHECK(div_story_runtime_choose(&rt, &d.choices[2], msg, sizeof msg) == DIV_OK);
    div_story_runtime_build_dialog_for_npc(&rt, true, "Grand Archivist", 0, 0, &d);
    CHECK(strcmp(d.choices[0].text, "Hero option 2") == 0);
    CHECK(div_story_runtime_journal_count(&rt) >= 4u);
    CHECK(div_story_runtime_journal_get(&rt, 0) != NULL);
    div_story_runtime_free(&rt);

    /* DD1 DefaultDialog binding via story_db.npc_dialogs + quest_events sync. */
    div_osiris_npc_dialog_bind_t bind = {.npc_name = "Elder Healer", .dialog_name = "HealerTree"};
    div_osiris_quest_event_bind_t qe = {.dialog_name = "HealerTree", .quest_name = "Heal Quest", .status = 2};
    div_dd1_named_id_t dnames[] = {{.id = 10, .name = "OtherTree"}, {.id = 99, .name = "HealerTree"}};
    div_dd1_dialog_tree_t trees[] = {{.dialog_id = 10, .node_offset = 0, .node_count = 1}, {.dialog_id = 99, .node_offset = 1, .node_count = 1}};
    div_dd1_dialog_node_t nodes[] = {{.global_index = 0, .is_root = 1}, {.global_index = 1, .is_root = 1}};
    div_dd1_dialog_txt_entry_t ents[2] = {0}; uint8_t pool[1] = {0};
    div_story_quest_t q = {.id = 55, .title = "Heal Quest", .state = DIV_QUEST_ACTIVE};
    memset(&rt, 0, sizeof rt);
    rt.has_story_db = true;
    rt.story_db.npc_dialog_count = 1; rt.story_db.npc_dialogs = &bind;
    rt.story_db.quest_event_count = 1; rt.story_db.quest_events = &qe;
    rt.has_dd1_dialogs = true;
    rt.dd1_ids.dialog_count = 2; rt.dd1_ids.dialogs = dnames;
    rt.dd1_div.dialog_count = 2; rt.dd1_div.dialogs = trees;
    rt.dd1_div.node_count = 2; rt.dd1_div.nodes = nodes;
    rt.dd1_txt.count = 2; rt.dd1_txt.entries = ents; rt.dd1_txt.pool = pool; rt.dd1_txt.pool_size = 1;
    rt.quest_count = 1; rt.quests[0] = q;
    div_story_runtime_build_dialog_for_npc(&rt, false, "Elder Healer", 0, 0, &d);
    CHECK(d.dialog_id == 99 && strcmp(d.speaker, "HealerTree") == 0);
    CHECK(rt.quests[0].state == DIV_QUEST_COMPLETED);

    join(path, sizeof path, root, "Acts/Act1/Dialogs/01 Torture Level/big.dlg"); CHECK(remove(path) == 0);
    join(path, sizeof path, root, "Acts/Act1/Dialogs/01 Torture Level/big.gsm"); CHECK(remove(path) == 0);
    for (size_t i = sizeof dirs / sizeof dirs[0]; i > 0; --i) { join(path, sizeof path, root, dirs[i - 1]); remove_dir(path); }
    remove_dir(root);
}

int main(void)
{
    divinity_init(); CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, 12345) == DIV_OK);
    test_story000_compiled(); test_dd1_dialog_ids(); test_dd1_dialog_txt(); test_dd1_dialogs_div(); test_dd1_runtime_gating(); test_dd1_runtime_navigation(); test_dd1_root_refresh_and_invalid_queries(); test_dd1_runtime_flag_transitions(); test_dd1_long_choice(); test_dd1_pagination_and_invalid_choices(); test_story_runtime_dd1_and_bd_recursive(); test_a3_large_bd_and_dd1_npc_binding();
    puts("test_l3_story_dialogs: PASS"); return 0;
}
