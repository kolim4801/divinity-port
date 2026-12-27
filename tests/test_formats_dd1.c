#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#define _POSIX_C_SOURCE 200809L
#include "divinity/formats.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <process.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); return 1; } } while (0)
#define OK(x) CHECK((x) == DIV_OK)
#define FAIL(x) CHECK((x) != DIV_OK)

static void put_u16_le(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_u32_le(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8u * i)); }
static void put_i32_le(uint8_t *p, int32_t v) { put_u32_le(p, (uint32_t)v); }
static void put_f32_le(uint8_t *p, float v) { uint32_t bits; memcpy(&bits, &v, sizeof(bits)); put_u32_le(p, bits); }

static div_status_t name_hook(const char *raw, size_t len, char *out, size_t cap, size_t *size, void *ctx)
{
    (void)ctx;
    if (cap < len) return DIV_ERR_BOUNDS;
    for (size_t i = 0; i < len; ++i) out[i] = raw[len - 1 - i];
    *size = len;
    return DIV_OK;
}

static int test_audio(void)
{
    uint8_t b[256] = {0}, copy[32]; size_t n; char name[16];
    div_cmp_archive_t a;
    put_u32_le(b, 3);
    size_t p = 4;
    for (size_t i = 0; i < 3; ++i) {
        size_t len = i == 1 ? 2 : 1;
        uint32_t offset = (uint32_t)(59 + (i == 0 ? 0 : i == 1 ? 4 : 16));
        uint32_t size = i == 0 ? 4 : i == 1 ? 12 : 3;
        put_u32_le(b + p, (uint32_t)len);
        if (i == 1) memcpy(b + p + 4, "ab", len); else b[p + 4] = (uint8_t)('a' + i);
        b[p + 4 + len] = 0;
        put_u32_le(b + p + 5 + len, offset);
        put_u32_le(b + p + 9 + len, size);
        put_u32_le(b + p + 13 + len, 0);
        p += 17 + len;
    }
    memcpy(b + 59, "OggSRIFFxxxxWAVE???", 19);
    OK(div_cmp_parse(b, 78, &a));
    CHECK(a.count == 3 && a.entries[0].format == DIV_PAYLOAD_OGG && a.entries[1].format == DIV_PAYLOAD_WAV && a.entries[2].format == DIV_PAYLOAD_UNKNOWN);
    OK(div_cmp_read_entry(&a, b, 78, 1, copy, sizeof(copy), &n)); CHECK(n == 12 && memcmp(copy, "RIFFxxxxWAVE", 12) == 0);
    OK(div_cmp_read_name(&a.entries[0], NULL, NULL, name, sizeof(name), &n)); CHECK(n == 1 && name[0] == 'a');
    OK(div_cmp_read_name(&a.entries[1], name_hook, NULL, name, sizeof(name), &n)); CHECK(n == 2 && memcmp(name, "ba", 2) == 0);
    div_cmp_free(&a);
    FAIL(div_cmp_parse(b, 20, &a));
    put_u32_le(b + 29, 60); CHECK(div_cmp_parse(b, 78, &a) == DIV_ERR_DUPLICATE); put_u32_le(b + 29, 63);
    put_u32_le(b + 10, UINT32_MAX - 1u); put_u32_le(b + 14, 4); CHECK(div_cmp_parse(b, 78, &a) == DIV_ERR_BOUNDS); put_u32_le(b + 10, 59);
    put_u32_le(b + 18, 1); FAIL(div_cmp_parse(b, 78, &a)); put_u32_le(b + 18, 0);
    b[9] = 1; FAIL(div_cmp_parse(b, 78, &a)); b[9] = 0;
    put_u32_le(b, DIV_MAX_ARCHIVE_ENTRIES + 1u); FAIL(div_cmp_parse(b, 78, &a));

    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 4); memcpy(b + 8, "cue", 4);
    put_u32_le(b + 12, 4); memcpy(b + 16, "ogg", 4); put_u32_le(b + 20, 7);
    div_music_table_t m; OK(div_music_parse(b, 24, &m)); CHECK(m.count == 1 && strcmp(m.entries[0].cue, "cue") == 0 && m.entries[0].flag == 7); div_music_free(&m);
    b[8] = 0x80; FAIL(div_music_parse(b, 24, &m)); b[8] = 'c'; FAIL(div_music_parse(b, 23, &m));

    memset(b, 0, sizeof(b)); put_u32_le(b, 2); put_u32_le(b + 4, 4); memcpy(b + 8, "hall", 4); put_u32_le(b + 12, 8);
    put_i32_le(b + 16, -808); put_f32_le(b + 20, 2.7f); put_u32_le(b + 64, 1); put_u32_le(b + 68, 4); memcpy(b + 72, "room", 4);
    put_u32_le(b + 76, 4); memcpy(b + 80, "cave", 4); put_u32_le(b + 84, 13); put_u32_le(b + 136, 1); put_u32_le(b + 140, 4); memcpy(b + 144, "den2", 4);
    div_reverbs_t rv; OK(div_reverbs_parse(b, 148, &rv)); CHECK(rv.preset_count == 2 && rv.presets[0].eax_env_id == 8 && rv.presets[0].property_words[0] == (uint32_t)-808 && rv.presets[0].property_words[1] == 0x402ccccdu && rv.region_count == 2 && rv.presets[1].region_offset == 1 && rv.presets[1].region_count == 1 && strcmp(rv.regions[1], "den2") == 0); div_reverbs_free(&rv);
    for (size_t i = 0; i < 148; ++i) FAIL(div_reverbs_parse(b, i, &rv));
    FAIL(div_reverbs_parse(b, 149, &rv)); put_u32_le(b + 136, DIV_MAX_REVERB_REGIONS); FAIL(div_reverbs_parse(b, 148, &rv));
    const char regions[] = " object { Hall, 1, (1, 2, 3, 4) }\r\nobject { Cave, 2, (0.5, -1, 0, 3) } ";
    div_reverb_region_list_t rl; OK(div_reverb_regions_parse(regions, sizeof(regions)-1, &rl)); CHECK(rl.count == 2 && rl.regions[1].index == 2); div_reverb_regions_free(&rl);
    const char dupidx[] = "object{A,1,(1,2,3,4)} object{B,1,(1,2,3,4)}";
    const char dupname[] = "object{A,1,(1,2,3,4)} object{A,2,(1,2,3,4)}";
    OK(div_reverb_regions_parse(dupidx, sizeof(dupidx)-1, &rl)); CHECK(rl.count == 2 && rl.regions[1].index == 1); div_reverb_regions_free(&rl);
    CHECK(div_reverb_regions_parse(dupname, sizeof(dupname)-1, &rl) == DIV_ERR_DUPLICATE);
    FAIL(div_reverb_regions_parse("object{A,1,(1,2)}", 17, &rl));
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 1); b[8] = 'x'; put_u32_le(b + 9, 17); put_u32_le(b + 13, 2);
    div_bd_sav_header_t sav; OK(div_bd_sav_parse_header(b, 19, &sav)); CHECK(sav.entry_count == 1 && sav.payload_offset == 17); div_bd_sav_free(&sav);
    FAIL(div_bd_sav_parse_header(b, 12, &sav)); put_u32_le(b + 9, 19); CHECK(div_bd_sav_parse_header(b, 19, &sav) == DIV_ERR_BOUNDS);
    return 0;
}

static int test_images(void)
{
    uint8_t idx[56] = {0}, blob[32] = {0}; uint32_t count;
    div_cpacked_record_t *r; put_u32_le(idx + 4, 3); put_u32_le(idx + 8, 1); put_i32_le(idx + 16, -1); put_u32_le(idx + 24, 2); put_u32_le(idx + 32, 0xfffe0001u);
    OK(div_cpacked_read_index(idx, sizeof(idx), &r, &count)); CHECK(count == 1 && r[0].x_min == -1);
    put_u32_le(blob, 27); blob[4] = 0x1f; put_u32_le(blob + 5, 6); put_u16_le(blob + 13, 3); put_u16_le(blob + 15, 1);
    blob[25] = 0x81; blob[26] = 1; put_u16_le(blob + 27, 0xf800); blob[29] = 0x81; blob[30] = 0;
    div_cpacked_blob_header_t h; OK(div_cpacked_parse_blob_header(blob, 31, 0, &h)); CHECK(h.pixel_data_offset == 25);
    uint8_t equal_blob[52] = {0}; put_u32_le(equal_blob, 27); equal_blob[4] = 0x1f; put_u32_le(equal_blob + 5, 27);
    OK(div_cpacked_parse_blob_header(equal_blob, sizeof(equal_blob), 0, &h));
    CHECK(div_cpacked_parse_blob_header(equal_blob, sizeof(equal_blob) - 1, 0, &h) == DIV_ERR_BOUNDS);
    put_u32_le(equal_blob + 5, 28); CHECK(div_cpacked_parse_blob_header(equal_blob, sizeof(equal_blob), 0, &h) == DIV_ERR_BOUNDS);
    div_sprite_rgba_t s; OK(div_cpacked_decode_rgba8(r, blob, 31, &s));
    const uint8_t pixels[] = {0,0,0,0, 255,0,0,255, 0,0,0,0};
    CHECK(s.rgba_size == sizeof(pixels) && memcmp(s.rgba, pixels, sizeof(pixels)) == 0 && s.pivot_x == 1 && s.pivot_y == -2); div_sprite_free(&s);
    blob[4] = 0; FAIL(div_cpacked_parse_blob_header(blob, 31, 0, &h)); blob[4] = 0x1f; blob[25] = 0x84; CHECK(div_cpacked_decode_rgba8(r, blob, 31, &s) == DIV_ERR_BOUNDS); free(r);
    FAIL(div_cpacked_read_index(idx, 55, &r, &count)); put_u32_le(idx + 4, DIV_MAX_IMAGE_DIM + 1u); FAIL(div_cpacked_read_index(idx, 56, &r, &count));
    put_u32_le(idx + 4, 3);
    for (unsigned marker = 0; marker < 5; ++marker) {
        uint8_t slot[56]; memcpy(slot, idx, sizeof(slot));
        if (marker == 0) put_u32_le(slot, UINT32_MAX);
        if (marker == 1) put_u32_le(slot + 4, 0);
        if (marker == 2) put_u32_le(slot + 8, 0);
        if (marker == 3) put_i32_le(slot + 16, 3);
        if (marker == 4) put_i32_le(slot + 20, 1);
        OK(div_cpacked_read_index(slot, sizeof(slot), &r, &count));
        CHECK(count == 1);
        if (marker == 0) {
            blob[25] = 0x81; blob[26] = 1; put_u16_le(blob + 27, 0xf800); blob[29] = 0x81; blob[30] = 0;
            r[0].offset = 0;
            OK(div_cpacked_decode_rgba8(r, blob, 31, &s)); div_sprite_free(&s);
            r[0].offset = 31;
            CHECK(div_cpacked_decode_rgba8(r, blob, 31, &s) == DIV_ERR_BOUNDS);
        }
        free(r);
    }
    size_t large_len = (size_t)DIV_MAX_IMGLIST_ENTRIES * 56;
    uint8_t *large_idx = calloc(large_len + 56, 1); CHECK(large_idx != NULL);
    OK(div_cpacked_read_index(large_idx, large_len, &r, &count)); CHECK(count == DIV_MAX_IMGLIST_ENTRIES); free(r);
    put_u32_le(large_idx, DIV_MAX_IMGLIST_ENTRIES + 1u);
    CHECK(div_cpacked_read_index(large_idx, large_len + 56, &r, &count) == DIV_ERR_BOUNDS);
    free(large_idx);
    div_apacked_record_t *ap; OK(div_apacked_read_index(idx, 16, &ap, &count)); CHECK(count == 1); free(ap); FAIL(div_apacked_read_index(idx, 15, &ap, &count));
    uint8_t hi[16] = {0}; put_u32_le(hi, 1); put_u32_le(hi + 4, 2); put_u32_le(hi + 8, 1); put_u32_le(hi + 12, 1);
    div_hero_record_t *hr; const uint8_t *span; size_t n; OK(div_hero_read_index(hi, 16, &hr, &count)); OK(div_hero_read_blob(blob, 31, hr, &span, &n)); CHECK(span == blob + 1 && n == 2); hr->offset = 31; CHECK(div_hero_read_blob(blob, 31, hr, &span, &n) == DIV_ERR_BOUNDS); free(hr);
    uint8_t box[24] = {0}; put_u32_le(box, 9); put_i32_le(box + 4, -2); put_u32_le(box + 12, 2); put_u32_le(box + 16, 3);
    div_collide_box_t *boxes; OK(div_collide_read(box, 24, &boxes, &count)); CHECK(count == 1 && boxes[0].x_min == -2); free(boxes); put_u32_le(box + 4, 3); FAIL(div_collide_read(box, 24, &boxes, &count));
    uint8_t roof[14] = {0}; put_u32_le(roof, 1); put_u32_le(roof + 4, 12); put_u32_le(roof + 8, 2); div_roof_index_t ri;
    OK(div_roofs_parse_index(roof, sizeof(roof), 1, &ri)); CHECK(ri.count == 1 && ri.sizes[0] == 2); div_roofs_free(&ri); put_u32_le(roof + 8, 3); CHECK(div_roofs_parse_index(roof, sizeof(roof), 1, &ri) == DIV_ERR_BOUNDS);
    return 0;
}

static int test_text(void)
{
    uint8_t b[128] = {0}; div_text_cmp_t t;
    put_u32_le(b, 2); put_u32_le(b + 4, 4); put_u32_le(b + 8, 1); put_u32_le(b + 12, 42); put_u32_le(b + 16, 2); memcpy(b + 20, "Hi", 2); b[22] = 9;
    put_u32_le(b + 23, 3); memcpy(b + 27, "abc", 3); b[30] = 0;
    put_u32_le(b + 31, 5); put_u32_le(b + 35, 1); put_u32_le(b + 39, 43); put_u32_le(b + 43, 1); b[47] = 'X'; b[48] = 7;
    OK(div_text_cmp_parse(b, 53, &t)); CHECK(t.version == 0 && t.section_count == 2 && t.sections[0].section_id == 4 && t.sections[1].section_id == 5 && strcmp(div_text_cmp_lookup(&t, 4, 42), "Hi") == 0 && strcmp(div_text_cmp_lookup(&t, 5, 43), "X") == 0 && t.sections[0].entries[0].meta_len == 8 && t.sections[0].entries[0].meta[0] == 9 && memcmp(t.sections[0].entries[0].meta + 5, "abc", 3) == 0 && t.sections[1].entries[0].meta_len == 5 && t.sections[1].entries[0].meta[0] == 7); div_text_cmp_free(&t);
    for (size_t i = 0; i < 53; ++i) FAIL(div_text_cmp_parse(b, i, &t));
    FAIL(div_text_cmp_parse(b, 54, &t)); b[30] = 1; FAIL(div_text_cmp_parse(b, 53, &t)); b[30] = 0;
    put_u32_le(b + 23, DIV_MAX_STRING_LEN + 1u); CHECK(div_text_cmp_parse(b, 53, &t) == DIV_ERR_BOUNDS); put_u32_le(b + 23, 3);
    put_u32_le(b, DIV_MAX_TEXT_SECTIONS + 1u); FAIL(div_text_cmp_parse(b, 53, &t));
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 4); put_u32_le(b + 8, 2); put_u32_le(b + 12, 42); put_u32_le(b + 16, 2); memcpy(b + 20, "Hi", 2); b[22] = 9;
    put_u32_le(b + 23, 3); memcpy(b + 27, "abc", 3); b[30] = 0; put_u32_le(b + 31, 0x0100); put_u32_le(b + 35, 1); b[39] = 'X'; b[40] = 7;
    OK(div_text_cmp_parse(b, 45, &t)); CHECK(strcmp(div_text_cmp_lookup(&t, 4, 0x0100), "X") == 0); div_text_cmp_free(&t);
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 4); put_u32_le(b + 8, 2); put_u32_le(b + 12, 5); put_u32_le(b + 25, 5);
    CHECK(div_text_cmp_parse(b, 38, &t) == DIV_ERR_DUPLICATE);
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 2); put_u32_le(b + 8, 7); put_u32_le(b + 12, 1); put_u32_le(b + 16, 3); put_u32_le(b + 24, 8);
    div_dialog_ids_t ids; OK(div_dialog_ids_parse(b, 40, &ids)); CHECK(ids.count == 2 && ids.entries[0].text_len == 3); div_dialog_ids_free(&ids);
    put_u32_le(b + 24, 7); CHECK(div_dialog_ids_parse(b, 40, &ids) == DIV_ERR_DUPLICATE);
    char out[8]; OK(div_dialog_txt_read((const uint8_t *)" hello", 6, 1, 5, out, sizeof(out))); CHECK(strcmp(out, "hello") == 0); CHECK(div_dialog_txt_read(b, 4, 3, 2, out, sizeof(out)) == DIV_ERR_BOUNDS);
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 2); put_u32_le(b + 8, 3); put_u32_le(b + 12, 16); div_dialogs_div_header_t dh;
    OK(div_dialogs_div_parse_header(b, 16, &dh)); CHECK(dh.node_count == 2 && dh.payload_offset == 16); put_u32_le(b + 12, 17); CHECK(div_dialogs_div_parse_header(b, 16, &dh) == DIV_ERR_BOUNDS);
    const char quest[] = "quest id: 12\r\nquest name: Name\r\nquest status: open\r\nquest title: Title\r\nquest description: Desc\r\ndeed morality: -2\r\nquest reward: Gold\r\n";
    div_qst_quest_t q; OK(div_qst_parse(quest, sizeof(quest)-1, &q)); CHECK(q.quest_id == 12 && q.has_name && q.has_status && q.has_title && q.has_description && q.has_morality && q.has_reward && q.deed_morality == -2 && strcmp(q.reward, "Gold") == 0);
    const char *morality[] = {"quest id 1\ndeed morality \"bad\" visibility \"local\"", "quest id 1\ndeed morality \"good\"", "quest id 1\ndeed morality \"neutral\" visibility \"global\"", "quest id 1\ndeed morality \"none\" visibility \"none\"", "quest id 1\ndeed morality +2 visibility \"local\""};
    const int32_t values[] = {-1, 1, 0, 0, 2};
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) { OK(div_qst_parse(morality[i], strlen(morality[i]), &q)); CHECK(q.has_morality && q.deed_morality == values[i]); }
    const char bad_morality[] = "quest id 1\ndeed morality \"bad\" visibility \"local"; FAIL(div_qst_parse(bad_morality, sizeof(bad_morality)-1, &q));
    const char repeated[] = "quest id 1\r\nquest description 0 123\r\nquest description 7 456\r\nquest reward 10\r\nquest reward 20\r\n";
    OK(div_qst_parse(repeated, sizeof(repeated)-1, &q)); CHECK(q.has_description && q.has_reward && strcmp(q.description, "0 123\n7 456") == 0 && strcmp(q.reward, "10\n20") == 0);
    const char missing[] = "quest name: X"; FAIL(div_qst_parse(missing, sizeof(missing)-1, &q));
    const char dq[] = "quest id: 1\nquest id: 2"; CHECK(div_qst_parse(dq, sizeof(dq)-1, &q) == DIV_ERR_DUPLICATE);
    const char badq[] = "quest id: abc"; FAIL(div_qst_parse(badq, sizeof(badq)-1, &q));
    const char csv[] = "1,2,\"hello, \"\"world\"\"\"\r\n3,4,\"line one\nline two\"\r\n";
    div_gsm_table_t g; OK(div_gsm_parse(csv, sizeof(csv)-1, &g)); CHECK(g.count == 2 && strcmp(g.rows[0].text, "hello, \"world\"") == 0 && strcmp(g.rows[1].text, "line one\nline two") == 0); div_gsm_free(&g);
    const char unclosed[] = "1,2,\"oops"; FAIL(div_gsm_parse(unclosed, sizeof(unclosed)-1, &g)); const char badcsv[] = "1,x,text"; FAIL(div_gsm_parse(badcsv, sizeof(badcsv)-1, &g));
    CHECK(strcmp(div_text_fallback(DIV_LANG_EN, "Deutsch", "English"), "English") == 0);
    CHECK(strcmp(div_text_fallback(DIV_LANG_DE, "Deutsch", "English"), "Deutsch") == 0);
    CHECK(strcmp(div_text_fallback(DIV_LANG_DE, "", "English"), "English") == 0);
    CHECK(strcmp(div_text_fallback(DIV_LANG_DE, NULL, "English"), "English") == 0);
    return 0;
}

static int test_world(void)
{
    uint8_t b[128] = {0}; div_data000_header_t d;
    memcpy(b, "Divinity Save Game", 18); put_u32_le(b + 64, 1); put_u32_le(b + 68, 76); put_u32_le(b + 72, 2);
    OK(div_data000_parse_header(b, 78, &d)); CHECK(d.version == 1 && d.payload_size == 2); b[0] = 'X'; FAIL(div_data000_parse_header(b, 78, &d)); b[0] = 'D'; put_u32_le(b + 72, 3); CHECK(div_data000_parse_header(b, 78, &d) == DIV_ERR_BOUNDS);
    memset(b, 0, sizeof(b)); put_u32_le(b + 4, 16); put_u32_le(b + 8, 18); put_u32_le(b + 12, 20); div_sector_table_t st;
    OK(div_world_parse_sector_table(b, 22, 2, 2, &st)); CHECK(st.sector_count == 4 && st.offsets[0] == 0 && st.sizes[1] == 2); div_sector_table_free(&st);
    put_u32_le(b + 4, 23); CHECK(div_world_parse_sector_table(b, 22, 2, 2, &st) == DIV_ERR_BOUNDS); CHECK(div_world_parse_sector_table(b, 22, UINT32_MAX, 2, &st) == DIV_ERR_BOUNDS);
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_u32_le(b + 4, 9); put_i32_le(b + 8, -3); put_u32_le(b + 20, 28); put_u32_le(b + 24, 2); div_object_index_t oi;
    OK(div_objects_parse_index(b, 30, &oi)); CHECK(oi.count == 1 && oi.entries[0].x == -3); div_object_index_free(&oi); put_u32_le(b + 24, 3); CHECK(div_objects_parse_index(b, 30, &oi) == DIV_ERR_BOUNDS);
    memset(b, 0, sizeof(b)); put_u32_le(b, 9); put_u32_le(b + 4, 2); put_u32_le(b + 8, 2); div_shroud_header_t sh;
    OK(div_shroud_parse_header(b, 16, &sh)); CHECK(sh.data_size == 4); put_u32_le(b + 8, 1); FAIL(div_shroud_parse_header(b, 16, &sh)); put_u32_le(b + 8, 2); CHECK(div_shroud_parse_header(b, 15, &sh) == DIV_ERR_BOUNDS);
    memset(b, 0, sizeof(b)); put_u32_le(b, 1); put_i32_le(b + 4, -1); put_u32_le(b + 16, 3); memcpy(b + 20, "abc", 3); div_mapflag_list_t mf;
    OK(div_mapflags_parse(b, 23, &mf)); CHECK(mf.count == 1 && mf.entries[0].x == -1 && strcmp(mf.entries[0].note, "abc") == 0); div_mapflags_free(&mf); put_u32_le(b + 16, DIV_MAX_NAME_LEN); CHECK(div_mapflags_parse(b, 23, &mf) == DIV_ERR_BOUNDS);
    memset(b, 0, sizeof(b)); memcpy(b, "ML3ID", 5); put_u32_le(b + 6, 1); put_u32_le(b + 10, 2); div_quest_log_header_t qh;
    OK(div_quest_log_parse_header(b, 14, &qh)); CHECK(qh.entry_count == 2); b[5] = 'X'; FAIL(div_quest_log_parse_header(b, 14, &qh));
    memset(b, 0, sizeof(b)); put_u32_le(b, 3); put_u32_le(b + 4, 2); put_u32_le(b + 8, 7); div_world_meta_header_t wh;
    OK(div_world_meta_parse_header(b, 13, &wh)); CHECK(wh.version == 3 && wh.payload_size == 1); CHECK(div_world_meta_parse_header(b, 11, &wh) == DIV_ERR_BOUNDS);
    div_sector_cache_t c; uint32_t slot, evicted; bool was; div_sector_cache_init(&c);
    for (uint32_t i = 0; i < 16; ++i) { OK(div_sector_cache_touch(&c, 1, 2, i, 10, false, &slot, &was, &evicted)); CHECK(!was); }
    OK(div_sector_cache_touch(&c, 1, 2, 0, 20, false, &slot, &was, &evicted)); CHECK(!was && c.slots[slot].byte_size == 20);
    OK(div_sector_cache_touch(&c, 1, 2, 16, 10, false, &slot, &was, &evicted)); CHECK(was && evicted == 1 && c.count == 16);
    for (uint32_t i = 0; i < 16; ++i) { uint32_t id = c.slots[i].sector_index; OK(div_sector_cache_touch(&c, 1, 2, id, 10, true, NULL, NULL, NULL)); }
    CHECK(div_sector_cache_touch(&c, 1, 2, 17, 10, false, &slot, &was, &evicted) == DIV_ERR_BOUNDS);
    OK(div_sector_cache_unpin(&c, 1, 2, 0)); OK(div_sector_cache_touch(&c, 1, 2, 17, 10, false, &slot, &was, &evicted)); CHECK(was && evicted == 0);
    return 0;
}

static int test_tga_lzb(void)
{
    uint8_t tga[32] = {0}; div_tga_image_t image;
    tga[2] = 2; put_u16_le(tga + 12, 2); put_u16_le(tga + 14, 1); tga[16] = 24;
    tga[18] = 255; tga[23] = 255;
    const uint8_t rgb24[] = {0, 0, 255, 255, 255, 0, 0, 255};
    OK(div_tga_decode_rgba8(tga, 24, &image));
    CHECK(image.width == 2 && image.height == 1 && image.bpp == 24 && !image.top_origin);
    CHECK(image.rgba_size == sizeof(rgb24) && memcmp(image.rgba, rgb24, sizeof(rgb24)) == 0);
    div_tga_free(&image);
    CHECK(div_tga_decode_rgba8(tga, 23, &image) == DIV_ERR_BOUNDS);
    tga[2] = 1; FAIL(div_tga_decode_rgba8(tga, 24, &image));
    tga[2] = 2; tga[1] = 1; FAIL(div_tga_decode_rgba8(tga, 24, &image)); tga[1] = 0;
    tga[2] = 10; tga[16] = 32; tga[17] = 0x28;
    tga[18] = 0x81; tga[19] = 3; tga[20] = 4; tga[21] = 5; tga[22] = 6;
    const uint8_t rgba32[] = {5, 4, 3, 6, 5, 4, 3, 6};
    OK(div_tga_decode_rgba8(tga, 23, &image));
    CHECK(image.width == 2 && image.height == 1 && image.bpp == 32 && image.top_origin);
    CHECK(image.rgba_size == sizeof(rgba32) && memcmp(image.rgba, rgba32, sizeof(rgba32)) == 0);
    div_tga_free(&image);
    tga[17] = 0x20; tga[22] = 0;
    OK(div_tga_decode_rgba8(tga, 23, &image));
    CHECK(image.rgba[3] == 255 && image.rgba[7] == 255);
    div_tga_free(&image);
    CHECK(div_tga_decode_rgba8(tga, 22, &image) == DIV_ERR_BOUNDS);
    tga[18] = 0x82; CHECK(div_tga_decode_rgba8(tga, 23, &image) == DIV_ERR_BOUNDS);

    uint8_t lzi[20] = {0}, lzb[16] = {0}, out[16]; size_t n; bool compressed;
    div_lzi_index_t index;
    put_u32_le(lzi, 2); put_u32_le(lzi + 4, 0); put_u32_le(lzi + 8, 3);
    put_u32_le(lzi + 12, 3); put_u32_le(lzi + 16, 13);
    memcpy(lzb, "rawLZBR", 7); put_u32_le(lzb + 7, 5);
    lzb[11] = 0x82; lzb[12] = 'A'; lzb[13] = 1; lzb[14] = 'B'; lzb[15] = 'C';
    OK(div_lzi_parse_index(lzi, sizeof(lzi), sizeof(lzb), &index)); CHECK(index.count == 2);
    OK(div_lzb_read_tile(&index, lzb, sizeof(lzb), 0, out, sizeof(out), &n, &compressed));
    /* out_compressed describes whether returned output bytes remain compressed. */
    CHECK(compressed && n == 3 && memcmp(out, "raw", 3) == 0);
    OK(div_lzb_read_tile(&index, lzb, sizeof(lzb), 1, out, sizeof(out), &n, &compressed));
    CHECK(!compressed && n == 5 && memcmp(out, "AAABC", 5) == 0);
    lzb[11] = 0x85;
    CHECK(div_lzb_read_tile(&index, lzb, sizeof(lzb), 1, out, sizeof(out), &n, &compressed) == DIV_ERR_BOUNDS);
    lzb[11] = 0x82; put_u32_le(lzb + 7, DIV_MAX_LZB_OUTPUT + 1u);
    CHECK(div_lzb_read_tile(&index, lzb, sizeof(lzb), 1, out, sizeof(out), &n, &compressed) == DIV_ERR_BOUNDS);
    div_lzi_free(&index);
    put_u32_le(lzi + 12, sizeof(lzb) + 1u);
    CHECK(div_lzi_parse_index(lzi, sizeof(lzi), sizeof(lzb), &index) == DIV_ERR_BOUNDS);
    return 0;
}

static size_t literal_frame(uint8_t *dst, const uint8_t *data, size_t len)
{
    size_t p = 4;
    put_u32_le(dst, (uint32_t)len);
    if (len <= 238) dst[p++] = (uint8_t)(17 + len);
    else {
        size_t n = len - 18;
        dst[p++] = 0;
        while (n > 255) { dst[p++] = 0; n -= 255; }
        dst[p++] = (uint8_t)n;
    }
    memcpy(dst + p, data, len); p += len;
    dst[p++] = 17; dst[p++] = 0; dst[p++] = 0;
    return p;
}

static void sprite_data(uint8_t data[34])
{
    memset(data, 0, 34);
    put_u32_le(data, 34); put_u32_le(data + 4, 32);
    put_u16_le(data + 8, 2); put_u16_le(data + 10, 2);
    put_u16_le(data + 12, 1); put_u16_le(data + 20, 1);
    put_u16_le(data + 32, 0xf800);
}

static int test_lzo_synthetic(void)
{
    const uint8_t raw[] = {0, 0xf8, 0xe0, 7, 0x1f, 0, 0xff, 0xff};
    const uint8_t expected[] = {255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255};
    const uint8_t sprite_expected[] = {255,0,0,255, 0,0,0,0, 0,0,0,0, 0,0,0,0};
    uint8_t frame[128], decoded[16], spans[34]; size_t written;
    size_t len = literal_frame(frame, raw, sizeof(raw));
    OK(div_lzo1x_decompress(frame + 4, len - 4, decoded, sizeof(decoded), &written));
    CHECK(written == sizeof(raw) && memcmp(decoded, raw, sizeof(raw)) == 0);
    div_cpacked_record_t rec = {.width = 2, .height = 2};
    div_sprite_rgba_t sprite;
    OK(div_cpacked_decode_lzo_rgba8(&rec, frame, len, len, &sprite));
    CHECK(sprite.rgba_size == sizeof(expected) && memcmp(sprite.rgba, expected, sizeof(expected)) == 0);
    div_sprite_free(&sprite);
    sprite_data(spans); len = literal_frame(frame, spans, sizeof(spans)); rec.flags = 1;
    OK(div_cpacked_decode_lzo_rgba8(&rec, frame, len, len, &sprite));
    CHECK(sprite.rgba_size == sizeof(sprite_expected) && memcmp(sprite.rgba, sprite_expected, sizeof(sprite_expected)) == 0);
    div_sprite_free(&sprite);
    return 0;
}

static int write_fixture(const char *path, const uint8_t *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, len, f) == len;
    return fclose(f) == 0 && ok;
}

static int test_world_scene_synthetic(void)
{
    char root[1024], path[1200], dir[1100];
#ifdef _WIN32
    const char *tmp = getenv("TEMP") ? getenv("TEMP") : ".";
    CHECK(snprintf(root, sizeof(root), "%s/div-scene-%d-%d", tmp, _getpid(), rand()) < (int)sizeof(root));
    CHECK(_mkdir(root) == 0);
    CHECK(snprintf(dir, sizeof(dir), "%s/static", root) < (int)sizeof(dir)); CHECK(_mkdir(dir) == 0);
    CHECK(snprintf(dir, sizeof(dir), "%s/static/imagelists", root) < (int)sizeof(dir)); CHECK(_mkdir(dir) == 0);
#else
    const char *tmp = getenv("TMPDIR");
    if (!tmp) tmp = "/tmp";
    CHECK(snprintf(root, sizeof(root), "%s/div-scene-XXXXXX", tmp) < (int)sizeof(root));
    CHECK(mkdtemp(root) != NULL);
    CHECK(snprintf(dir, sizeof(dir), "%s/static", root) < (int)sizeof(dir)); CHECK(mkdir(dir, 0700) == 0);
    CHECK(snprintf(dir, sizeof(dir), "%s/static/imagelists", root) < (int)sizeof(dir)); CHECK(mkdir(dir, 0700) == 0);
#endif
    uint8_t world[4096 + 1024 + 32] = {0};
    put_u32_le(world, 4096);
    uint8_t *tile = world + 4096 + 1024;
    put_u16_le(tile + 2, 0xffff); tile[6] = 2;
    put_u32_le(tile + 16, 10u | (10u << 6)); put_u32_le(tile + 20, 1u << 10);
    put_u32_le(tile + 24, 20u | (10u << 6)); put_u32_le(tile + 28, (1u << 10) | 0x20000000u);
    CHECK(snprintf(path, sizeof(path), "%s/world.x0", root) < (int)sizeof(path)); CHECK(write_fixture(path, world, sizeof(world)));
    uint8_t *shroud = malloc(525826); CHECK(shroud != NULL);
    memset(shroud, 0x2f, 525826); shroud[0] = 1;
    shroud[1] = shroud[2] = shroud[1 + 513] = shroud[2 + 513] = 0x20;
    CHECK(snprintf(path, sizeof(path), "%s/shroud.x0", root) < (int)sizeof(path)); CHECK(write_fixture(path, shroud, 525826)); free(shroud);
    static const unsigned banks[] = {0, 2, 3, 8, 12};
    uint8_t idx[112], frame[8300], data[8192];
    for (size_t i = 0; i < sizeof(banks) / sizeof(banks[0]); ++i) {
        size_t ilen = 0, blen = 0; memset(idx, 0, sizeof(idx));
        if (banks[i] == 0) {
            put_u32_le(idx, UINT32_MAX); put_u32_le(idx + 56 + 4, 2); put_u32_le(idx + 56 + 8, 2); put_u32_le(idx + 56 + 12, 1);
            uint8_t spans[34]; sprite_data(spans); blen = literal_frame(frame, spans, sizeof(spans)); ilen = sizeof(idx);
        } else if (banks[i] == 2) {
            put_u32_le(idx + 4, 64); put_u32_le(idx + 8, 64); ilen = 56;
            memset(data, 0, sizeof(data)); blen = literal_frame(frame, data, sizeof(data));
        }
        CHECK(snprintf(path, sizeof(path), "%s/CPackedi.%uc", dir, banks[i]) < (int)sizeof(path)); CHECK(write_fixture(path, idx, ilen));
        CHECK(snprintf(path, sizeof(path), "%s/CPackedb.%uc", dir, banks[i]) < (int)sizeof(path)); CHECK(write_fixture(path, frame, blen));
    }
    div_world_scene_t scene = {0}; int32_t x, y;
    OK(div_world_scene_open(&scene, root, true, root));
    CHECK(div_world_scene_find_shroud_center(&scene, &x, &y) && x == 0 && y == 0);
    const div_world_sector_t *sector = div_world_scene_get_sector(&scene, 0, 0);
    CHECK(sector && sector->tiles[0].obj_count == 2 && sector->tiles[0].objs[0].sprite_id == 1);
    uint8_t fb[64 * 64 * 4];
    OK(div_world_scene_render(&scene, fb, 64, 64, 64 * 4, 0, 0, false, false, true));
    CHECK(fb[(42 * 64 + 42) * 4] > 200 && fb[(42 * 64 + 52) * 4] == 0);
    div_world_scene_close(&scene);
    for (size_t i = 0; i < sizeof(banks) / sizeof(banks[0]); ++i) {
        CHECK(snprintf(path, sizeof(path), "%s/CPackedi.%uc", dir, banks[i]) < (int)sizeof(path)); CHECK(remove(path) == 0);
        CHECK(snprintf(path, sizeof(path), "%s/CPackedb.%uc", dir, banks[i]) < (int)sizeof(path)); CHECK(remove(path) == 0);
    }
#ifdef _WIN32
    CHECK(_rmdir(dir) == 0); CHECK(snprintf(dir, sizeof(dir), "%s/static", root) < (int)sizeof(dir)); CHECK(_rmdir(dir) == 0);
#else
    CHECK(rmdir(dir) == 0); CHECK(snprintf(dir, sizeof(dir), "%s/static", root) < (int)sizeof(dir)); CHECK(rmdir(dir) == 0);
#endif
    CHECK(snprintf(path, sizeof(path), "%s/world.x0", root) < (int)sizeof(path)); CHECK(remove(path) == 0);
    CHECK(snprintf(path, sizeof(path), "%s/shroud.x0", root) < (int)sizeof(path)); CHECK(remove(path) == 0);
#ifdef _WIN32
    CHECK(_rmdir(root) == 0);
#else
    CHECK(rmdir(root) == 0);
#endif
    return 0;
}

int main(void)
{
    if (test_lzo_synthetic() || test_world_scene_synthetic() || test_audio() || test_images() || test_text() || test_world() || test_tga_lzb()) return 1;
    printf("ALL DD1/BD FORMAT TESTS PASSED\n");
    return 0;
}
