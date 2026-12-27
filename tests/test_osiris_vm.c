/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"

#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __func__, __LINE__, #expr); \
        return false; \
    } \
} while (0)

static const char banner[] = "Osiris save file dd. 08/19/02 23:48:01. Version 1.4.";
static const char runtime[] = "2.7.68";
static const char *const dd_names[] = {"NPC_CLASS_HERO", "OBJECT_CLASS_DOOR", "QUEST_MAIN_INTRO"};
static const char *const bd_names[] = {"ACT1_START", "NPC_BELLEGAR", "DOOR_CRYPT_01"};
static uint8_t names[4 + 5 * 36];
static uint8_t story[512];
static div_osiris_string_t strings[4];
static div_osiris_ir_t ir;

enum { VERSION_OFFSET = 1 + sizeof(banner), RUNTIME_OFFSET = VERSION_OFFSET + 4 };

static void put_le32(uint8_t *dst, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        dst[i] = (uint8_t)(value >> (8u * i));
    }
}

static size_t make_story(void)
{
    memset(story, 0, sizeof(story));
    memcpy(story + 1, banner, sizeof(banner));
    story[VERSION_OFFSET] = 1;
    story[VERSION_OFFSET + 1] = 4;
    memcpy(story + RUNTIME_OFFSET, runtime, sizeof(runtime));
    put_le32(story + 0xba, 128);
    put_le32(story + 0xbe, 3);

    size_t pos = 0xc2;
    for (size_t i = 0; i < 3; ++i) {
        const char *name = dd_names[i];
        do {
            story[pos++] = (uint8_t)*name ^ 0xad;
        } while (*name++ != '\0');
        memset(story + pos, 0, 17);
        pos += 17;
    }
    return pos;
}

static void make_names(void)
{
    memset(names, 0, sizeof(names));
    put_le32(names, 5);
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t slot = i == 0 ? 0 : i + 2;
        put_le32(names + 4 + slot * 36, i);
        memcpy(names + 8 + slot * 36, bd_names[i], strlen(bd_names[i]) + 1);
    }
    names[8 + 2 * 36] = 0x80;
}

static bool check_strings(const div_osiris_string_t *actual,
                          const char *const *expected, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const size_t length = strlen(expected[i]);
        CHECK(actual[i].id == i);
        CHECK(actual[i].length == length);
        CHECK(memcmp(actual[i].text, expected[i], length + 1u) == 0);
    }
    return true;
}

typedef div_status_t (*parser_t)(const uint8_t *, size_t, div_osiris_story_info_t *,
                                 div_osiris_string_t *, uint32_t);
typedef div_status_t (*converter_t)(const uint8_t *, size_t, div_osiris_ir_t *);

static bool check_format(parser_t parse, converter_t convert, const uint8_t *data,
                         size_t len, uint32_t format, const char *const *expected)
{
    div_osiris_story_info_t info;
    memset(strings, 0xff, sizeof(strings));
    CHECK(parse(data, len, &info, strings, 4) == DIV_OK);
    CHECK(info.format == format);
    CHECK(info.string_count == 3);
    CHECK(check_strings(strings, expected, 3));
    if (format == DIV_OSIRIS_FMT_DD1_STORY000) {
        CHECK(info.banner_len == sizeof(banner) - 1);
        CHECK(memcmp(info.banner, banner, sizeof(banner)) == 0);
        CHECK(info.major == 1 && info.minor == 4);
        CHECK(info.runtime_len == sizeof(runtime) - 1);
        CHECK(memcmp(info.runtime, runtime, sizeof(runtime)) == 0);
        CHECK(info.section_offset == 0xba);
        CHECK(info.section_word0 == 128 && info.section_word1 == 3);
    }

    CHECK(parse(data, len, &info, NULL, 0) == DIV_OK);
    CHECK(info.format == format && info.string_count == 0);
    memset(strings, 0xff, sizeof(strings));
    CHECK(parse(data, len, &info, strings, 2) == DIV_OK);
    CHECK(info.string_count == 2);
    CHECK(check_strings(strings, expected, 2));
    CHECK(strings[2].id == UINT32_MAX);

    CHECK(convert(data, len, &ir) == DIV_OK);
    CHECK(ir.header.magic == DIV_OSIRIS_IR_MAGIC);
    CHECK(ir.header.version == DIV_OSIRIS_IR_VERSION);
    CHECK(ir.header.string_count == 3);
    CHECK(ir.story_info.format == format && ir.story_info.string_count == 3);
    CHECK(check_strings(ir.strings, expected, 3));
    CHECK(div_osiris_ir_from_story(&info, strings, DIV_OSIRIS_MAX_STRINGS + 1u,
                                   &ir) == DIV_ERR_BOUNDS);

    CHECK(parse(NULL, len, &info, strings, 4) == DIV_ERR_BOUNDS);
    CHECK(parse(data, len, NULL, strings, 4) == DIV_ERR_BOUNDS);
    CHECK(parse(data, len, &info, NULL, 1) == DIV_ERR_BOUNDS);
    CHECK(parse(data, DIV_OSIRIS_MAX_STORY_FILE_BYTES + 1u, &info, strings, 4)
          == DIV_ERR_BOUNDS);
    return true;
}

static bool check_bad_story(size_t len)
{
    static uint8_t bad[sizeof(story)];
    static const struct {
        size_t offset;
        uint8_t value;
        div_status_t error;
    } cases[] = {
        {0, 1, DIV_ERR_INVALID},
        {1, 'X', DIV_ERR_INVALID},
        {VERSION_OFFSET, 0, DIV_ERR_VERSION},
        {VERSION_OFFSET + 2, 1, DIV_ERR_VERSION},
        {VERSION_OFFSET + 3, 1, DIV_ERR_VERSION},
        {0xb9, 1, DIV_ERR_INVALID},
    };
    div_osiris_story_info_t info;
    CHECK(div_story000_parse(story, 0xc1, &info, NULL, 0) == DIV_ERR_BOUNDS);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memcpy(bad, story, len);
        bad[cases[i].offset] = cases[i].value;
        CHECK(div_story000_parse(bad, len, &info, NULL, 0) == cases[i].error);
    }
    memcpy(bad, story, len);
    memset(bad + RUNTIME_OFFSET, '7', 0xba - RUNTIME_OFFSET);
    CHECK(div_story000_parse(bad, len, &info, NULL, 0) == DIV_ERR_BOUNDS);
    CHECK(div_story000_parse(story, len - 1, &info, NULL, 0) == DIV_ERR_BOUNDS);
    story[len] = 0x42;
    CHECK(div_story000_parse(story, len + 1, &info, NULL, 0) == DIV_OK);
    memcpy(bad, story, len);
    put_le32(bad + 0xbe, UINT32_MAX);
    CHECK(div_story000_parse(bad, len, &info, strings, 1) == DIV_ERR_BOUNDS);
    return true;
}

static bool check_bad_names(void)
{
    static uint8_t bad[4 + 36];
    div_osiris_story_info_t info;
    CHECK(div_osinames000_parse(names, 3, &info, NULL, 0) == DIV_ERR_BOUNDS);
    CHECK(div_osinames000_parse(names, 6, &info, NULL, 0) == DIV_ERR_BOUNDS);
    CHECK(div_osinames000_parse(names, sizeof(names) - 1, &info, strings, 2)
          == DIV_ERR_BOUNDS);
    put_le32(bad, 1);
    CHECK(div_osinames000_parse(bad, sizeof(bad), &info, NULL, 0) == DIV_OK);
    bad[8] = 0x1f;
    CHECK(div_osinames000_parse(bad, sizeof(bad), &info, NULL, 0) == DIV_OK);
    memset(bad + 8, 'A', 32);
    CHECK(div_osinames000_parse(bad, sizeof(bad), &info, NULL, 0) == DIV_ERR_BOUNDS);
    put_le32(bad, UINT32_MAX);
    CHECK(div_osinames000_parse(bad, sizeof(bad), &info, NULL, 0) == DIV_ERR_BOUNDS);
    return true;
}

int main(void)
{
    const size_t len = make_story();
    make_names();
    if (!check_format(div_story000_parse, div_story000_to_ir, story, len,
                      DIV_OSIRIS_FMT_DD1_STORY000, dd_names) ||
        !check_format(div_osinames000_parse, div_osinames000_to_ir, names, sizeof(names),
                      DIV_OSIRIS_FMT_BD_OSINAMES000, bd_names) ||
        !check_bad_story(len) || !check_bad_names()) {
        return 1;
    }
    puts("test_osiris_vm: PASS");
    return 0;
}
