/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"

#include <string.h>

static uint32_t read_le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static div_status_t read_ascii_string(const uint8_t *buf, size_t end,
                                      size_t *offset, uint32_t capacity,
                                      uint32_t *length)
{
    const size_t start = *offset;
    for (size_t pos = start; pos < end; ++pos) {
        const uint8_t byte = buf[pos];
        if (byte == 0) {
            if (pos == start) {
                return DIV_ERR_INVALID;
            }
            *length = (uint32_t)(pos - start);
            *offset = pos + 1u;
            return DIV_OK;
        }
        if (pos - start >= capacity - 1u) {
            return DIV_ERR_BOUNDS;
        }
        if (byte < 0x20u || byte > 0x7eu) {
            return DIV_ERR_INVALID;
        }
    }
    return DIV_ERR_BOUNDS;
}

static div_status_t scan_identifiers(const uint8_t *buf, size_t len, size_t offset,
                                     uint32_t count, div_osiris_string_t *strings,
                                     uint32_t capacity)
{
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *start = buf + offset;
        const uint8_t *end = memchr(start, DIV_OSIRIS_XOR_KEY, len - offset);
        if (end == NULL) {
            return DIV_ERR_BOUNDS;
        }
        const size_t length = (size_t)(end - start);
        if (length >= DIV_OSIRIS_MAX_STRING_LEN) {
            return DIV_ERR_BOUNDS;
        }
        offset += length + 1u;
        if (len - offset < 17u) {
            return DIV_ERR_BOUNDS;
        }
        if (i < capacity) {
            div_osiris_string_t entry = { .id = i, .length = (uint32_t)length };
            for (size_t pos = 0; pos < length; ++pos) {
                entry.text[pos] = start[pos] ^ DIV_OSIRIS_XOR_KEY;
            }
            strings[i] = entry;
        }
        offset += 17u;
    }
    return DIV_OK;
}

void div_osiris_ir_init(div_osiris_ir_t *ir)
{
    if (ir != NULL) {
        memset(ir, 0, sizeof(*ir));
        ir->header.magic = DIV_OSIRIS_IR_MAGIC;
        ir->header.version = DIV_OSIRIS_IR_VERSION;
    }
}

div_status_t div_story000_parse(const uint8_t *buf, size_t len,
                                div_osiris_story_info_t *out_info,
                                div_osiris_string_t *out_strings,
                                uint32_t max_strings)
{
    const size_t section = DIV_OSIRIS_STORY_HEADER_END;
    if (buf == NULL || out_info == NULL ||
        (out_strings == NULL && max_strings > 0u) ||
        len < section + 8u || len > DIV_OSIRIS_MAX_STORY_FILE_BYTES) {
        return DIV_ERR_BOUNDS;
    }
    memset(out_info, 0, sizeof(*out_info));
    if (buf[0] != 0u) {
        return DIV_ERR_INVALID;
    }

    size_t offset = 1u;
    uint32_t banner_len;
    div_status_t status = read_ascii_string(buf, section, &offset,
                                            DIV_OSIRIS_BANNER_LEN, &banner_len);
    if (status != DIV_OK) {
        return status;
    }
    const size_t prefix_len = sizeof("Osiris") - 1u;
    if (banner_len < prefix_len || memcmp(buf + 1u, "Osiris", prefix_len) != 0) {
        return DIV_ERR_INVALID;
    }
    if (section - offset < 4u) {
        return DIV_ERR_BOUNDS;
    }
    const uint8_t major = buf[offset];
    const uint8_t minor = buf[offset + 1u];
    if (major < 1u || major > 16u || buf[offset + 2u] != 0u ||
        buf[offset + 3u] != 0u) {
        return DIV_ERR_VERSION;
    }
    offset += 4u;

    const size_t runtime_start = offset;
    uint32_t runtime_len;
    status = read_ascii_string(buf, section, &offset, DIV_OSIRIS_RUNTIME_LEN,
                               &runtime_len);
    if (status != DIV_OK) {
        return status;
    }
    for (; offset < section; ++offset) {
        if (buf[offset] != 0u) {
            return DIV_ERR_INVALID;
        }
    }

    out_info->format = DIV_OSIRIS_FMT_DD1_STORY000;
    out_info->major = major;
    out_info->minor = minor;
    out_info->section_offset = DIV_OSIRIS_STORY_HEADER_END;
    out_info->section_word0 = read_le32(buf + section);
    out_info->section_word1 = read_le32(buf + section + 4u);
    out_info->banner_len = banner_len;
    out_info->runtime_len = runtime_len;
    memcpy(out_info->banner, buf + 1u, banner_len);
    memcpy(out_info->runtime, buf + runtime_start, runtime_len);
    status = scan_identifiers(buf, len, section + 8u, out_info->section_word1,
                              out_strings, max_strings);
    if (status == DIV_OK) {
        out_info->string_count = out_info->section_word1 < max_strings
                                     ? out_info->section_word1 : max_strings;
    }
    return status;
}

static div_status_t osinames000_parse_impl(const uint8_t *buf, size_t len,
                                           div_osiris_story_info_t *out_info,
                                           div_osiris_string_t *out_strings,
                                           uint32_t max_strings, bool reject_overflow)
{
    if (buf == NULL || out_info == NULL ||
        (out_strings == NULL && max_strings > 0u) ||
        len < 4u || len > DIV_OSIRIS_MAX_STORY_FILE_BYTES) {
        return DIV_ERR_BOUNDS;
    }
    memset(out_info, 0, sizeof(*out_info));
    const uint32_t count = read_le32(buf);
    if ((len - 4u) % 36u != 0u || (size_t)count != (len - 4u) / 36u) {
        return DIV_ERR_BOUNDS;
    }

    uint32_t stored = 0;
    for (uint32_t id = 0; id < count; ++id) {
        const size_t offset = 4u + (size_t)id * 36u;
        size_t start = offset + 4u;
        size_t name_offset = start;
        uint32_t length;
        const div_status_t status = read_ascii_string(buf, start + 32u, &name_offset,
                                                       DIV_OSIRIS_MAX_STRING_LEN,
                                                       &length);
        if (status == DIV_ERR_BOUNDS) {
            return DIV_ERR_BOUNDS;
        }
        if (status != DIV_OK) {
            /* Real BD osinames.000 has empty (leading NUL) and non-ASCII uninitialized slots. */
            continue;
        }
        if (stored < max_strings) {
            div_osiris_string_t entry = { .id = read_le32(buf + offset), .length = length };
            memcpy(entry.text, buf + start, length);
            out_strings[stored++] = entry;
        } else if (reject_overflow) {
            return DIV_ERR_BOUNDS;
        }
    }
    out_info->format = DIV_OSIRIS_FMT_BD_OSINAMES000;
    out_info->string_count = stored;
    return DIV_OK;
}

div_status_t div_osinames000_parse(const uint8_t *buf, size_t len,
                                   div_osiris_story_info_t *out_info,
                                   div_osiris_string_t *out_strings,
                                   uint32_t max_strings)
{
    return osinames000_parse_impl(buf, len, out_info, out_strings, max_strings, false);
}

div_status_t div_osiris_ir_from_story(const div_osiris_story_info_t *info,
                                     const div_osiris_string_t *strings,
                                     uint32_t string_count, div_osiris_ir_t *out_ir)
{
    if (info == NULL || out_ir == NULL || (strings == NULL && string_count > 0u)) {
        return DIV_ERR_INVALID;
    }
    if (string_count > DIV_OSIRIS_MAX_STRINGS) {
        return DIV_ERR_BOUNDS;
    }

    const div_osiris_story_info_t info_copy = *info;
    if (string_count > 0u) {
        memmove(out_ir->strings, strings, sizeof(*strings) * string_count);
    }
    memset(out_ir->strings + string_count, 0,
           sizeof(*out_ir->strings) * (DIV_OSIRIS_MAX_STRINGS - string_count));
    memset(&out_ir->header, 0, sizeof(out_ir->header));
    memset(out_ir->facts, 0, sizeof(out_ir->facts));
    memset(out_ir->rules, 0, sizeof(out_ir->rules));
    memset(out_ir->goals, 0, sizeof(out_ir->goals));
    memset(out_ir->events, 0, sizeof(out_ir->events));
    out_ir->story_info = info_copy;
    out_ir->story_info.string_count = string_count;
    out_ir->header.magic = DIV_OSIRIS_IR_MAGIC;
    out_ir->header.version = DIV_OSIRIS_IR_VERSION;
    out_ir->header.string_count = string_count;
    return DIV_OK;
}

div_status_t div_story000_to_ir(const uint8_t *buf, size_t len, div_osiris_ir_t *out_ir)
{
    /* Real GOG DD1 story.000 has 14,322 identifiers; the fixed-size IR holds
     * only DIV_OSIRIS_MAX_STRINGS (1024). The parser validates all section_word1
     * identifiers for framing and length bounds, retains the first
     * min(section_word1, DIV_OSIRIS_MAX_STRINGS), and still returns DIV_OK.
     * story_info.section_word1 records the on-disk count; story_info.string_count
     * and header.string_count record the retained count. */
    if (out_ir == NULL) {
        return DIV_ERR_INVALID;
    }
    div_osiris_ir_init(out_ir);
    const div_status_t status = div_story000_parse(buf, len, &out_ir->story_info,
                                                   out_ir->strings, DIV_OSIRIS_MAX_STRINGS);
    if (status == DIV_OK) {
        out_ir->header.string_count = out_ir->story_info.string_count;
    }
    return status;
}

div_status_t div_osinames000_to_ir(const uint8_t *buf, size_t len, div_osiris_ir_t *out_ir)
{
    /* Reject overflow strictly: real BD osinames.000 has 19 strings, well
     * below DIV_OSIRIS_MAX_STRINGS. */
    if (out_ir == NULL) {
        return DIV_ERR_INVALID;
    }
    div_osiris_ir_init(out_ir);
    const div_status_t status = osinames000_parse_impl(buf, len, &out_ir->story_info,
                                                       out_ir->strings, DIV_OSIRIS_MAX_STRINGS,
                                                       true);
    if (status == DIV_OK) {
        out_ir->header.string_count = out_ir->story_info.string_count;
    }
    return status;
}
