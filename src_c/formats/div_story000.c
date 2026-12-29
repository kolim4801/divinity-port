/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"

#include <stdlib.h>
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
                                     uint32_t capacity, size_t *out_post_offset)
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
    if (out_post_offset != NULL) {
        *out_post_offset = offset;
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

static div_status_t story000_parse_header_and_idents(const uint8_t *buf, size_t len,
                                div_osiris_story_info_t *out_info,
                                div_osiris_string_t *out_strings,
                                uint32_t max_strings, size_t *post_offset)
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
                              out_strings, max_strings, post_offset);
    if (status == DIV_OK) {
        out_info->string_count = out_info->section_word1 < max_strings
                                     ? out_info->section_word1 : max_strings;
    }
    return status;
}

div_status_t div_story000_parse(const uint8_t *buf, size_t len,
                                div_osiris_story_info_t *out_info,
                                div_osiris_string_t *out_strings,
                                uint32_t max_strings)
{
    return story000_parse_header_and_idents(buf, len, out_info, out_strings,
                                           max_strings, NULL);
}

void div_story000_compiled_free(div_osiris_compiled_story_t *story)
{
    if (story != NULL) {
        free(story->funcs);
        memset(story, 0, sizeof(*story));
    }
}

/* Caller must pass uninitialized/zeroed *out_story; call div_story000_compiled_free() before reusing a populated struct. */
div_status_t div_story000_parse_compiled(const uint8_t *buf, size_t len,
                                         div_osiris_compiled_story_t *out_story)
{
    if (out_story == NULL) return DIV_ERR_INVALID;
    memset(out_story, 0, sizeof(*out_story));
    size_t p;
    div_status_t status = story000_parse_header_and_idents(buf, len, &out_story->info,
                                                           NULL, 0u, &p);
    if (status != DIV_OK) goto error;
    if (len - p < 8u) {
        status = DIV_ERR_BOUNDS;
        goto error;
    }
    const uint32_t func_count = read_le32(buf + p);
    const uint32_t rete_node_count = read_le32(buf + p + 4u);
    p += 8u;
    if (func_count > (len - p) / 34u) {
        status = DIV_ERR_BOUNDS;
        goto error;
    }
    out_story->funcs = func_count ? calloc(func_count, sizeof(*out_story->funcs)) : NULL;
    if (func_count != 0u && out_story->funcs == NULL) {
        status = DIV_ERR_INTERNAL;
        goto error;
    }
    for (uint32_t i = 0; i < func_count; ++i) {
        uint32_t arity;
        size_t ns;
        if (i == 0u) {
            if (len - p <= 29u) {
                status = DIV_ERR_BOUNDS;
                goto error;
            }
            arity = read_le32(buf + p);
            ns = p + 29u;
        } else {
            if (len - p < 34u) {
                status = DIV_ERR_BOUNDS;
                goto error;
            }
            const uint8_t n1 = buf[p];
            if (n1 > 16u || (size_t)n1 * 4u + 34u > len - p) {
                status = DIV_ERR_BOUNDS;
                goto error;
            }
            arity = n1;
            ns = p + 1u + (size_t)n1 * 4u + 33u;
        }
        const uint8_t *end = memchr(buf + ns, DIV_OSIRIS_XOR_KEY, len - ns);
        if (end == NULL) {
            status = DIV_ERR_BOUNDS;
            goto error;
        }
        const size_t name_len = (size_t)(end - (buf + ns));
        if (name_len == 0u || name_len >= DIV_OSIRIS_MAX_STRING_LEN) {
            status = DIV_ERR_INVALID;
            goto error;
        }
        div_osiris_compiled_func_t *f = &out_story->funcs[i];
        for (size_t k = 0; k < name_len; ++k) {
            const uint8_t c = buf[ns + k] ^ DIV_OSIRIS_XOR_KEY;
            if (c < 0x20u || c > 0x7eu) {
                status = DIV_ERR_INVALID;
                goto error;
            }
            f->name[k] = (char)c;
        }
        const size_t end_offset = (size_t)(end - buf);
        if (len - end_offset - 1u < 4u) {
            status = DIV_ERR_BOUNDS;
            goto error;
        }
        const uint32_t tc = read_le32(end + 1u);
        if (tc > len - (end_offset + 5u)) {
            status = DIV_ERR_BOUNDS;
            goto error;
        }
        f->id = i + 1u;
        f->arity = arity;
        f->tail_count = tc;
        f->node_id = read_le32(buf + ns - 21u);
        f->func_type = buf[ns - 17u];
        p = end_offset + 5u + tc;
    }
    out_story->func_count = func_count;
    out_story->rete_node_count = rete_node_count;
    out_story->stored_func_count = func_count;
    out_story->funcs_end_offset = p;
    return DIV_OK;

error:
    div_story000_compiled_free(out_story);
    return status;
}

/* Resets the Ada Osiris VM and loads up to DIV_OSIRIS_MAX_FACTS descriptors as metadata facts.
 * Sets *out_facts_loaded when non-NULL; returns DIV_ERR_BOUNDS if
 * story->stored_func_count > DIV_OSIRIS_MAX_FACTS without modifying the VM. Zero fabricated rules/goals. */
div_status_t div_story000_load_into_ada(const div_osiris_compiled_story_t *story,
                                        uint32_t *out_facts_loaded)
{
    if (out_facts_loaded != NULL) *out_facts_loaded = 0u;
    if (story == NULL || (story->stored_func_count != 0u && story->funcs == NULL))
        return DIV_ERR_INVALID;
    if (story->stored_func_count > DIV_OSIRIS_MAX_FACTS) return DIV_ERR_BOUNDS;
    div_ada_osiris_reset();
    for (uint32_t i = 0; i < story->stored_func_count && i < DIV_OSIRIS_MAX_FACTS; ++i) {
        const div_osiris_compiled_func_t *f = &story->funcs[i];
        const div_status_t status = div_ada_osiris_assert_fact(f->id, f->arity, f->tail_count);
        if (status != DIV_OK) return status;
        if (out_facts_loaded != NULL) ++*out_facts_loaded;
    }
    return story->stored_func_count > DIV_OSIRIS_MAX_FACTS ? DIV_ERR_BOUNDS : DIV_OK;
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

static bool read_xstr_bounded(const uint8_t *b, size_t len, size_t *pos,
                              char *out, size_t cap)
{
    if (*pos >= len) return false;
    const uint8_t *end = memchr(b + *pos, DIV_OSIRIS_XOR_KEY, len - *pos);
    if (!end) return false;
    const size_t n = (size_t)(end - (b + *pos));
    if (n > 1024u) return false;
    if (out && cap > 0u) {
        const size_t copy_n = n < cap - 1u ? n : cap - 1u;
        for (size_t i = 0; i < copy_n; ++i) {
            const uint8_t ch = b[*pos + i] ^ DIV_OSIRIS_XOR_KEY;
            out[i] = (ch >= 0x20u && ch <= 0x7eu) ? (char)ch : ' ';
        }
        out[copy_n] = '\0';
    }
    *pos = (size_t)(end - b) + 1u;
    return true;
}

static bool parse_goal_call_list(const uint8_t *b, size_t len, size_t *pos,
                                 uint32_t goal_id, bool is_exit,
                                 div_osiris_call_t **out_calls,
                                 uint32_t *out_count, uint32_t *out_cap,
                                 uint32_t *out_added)
{
    if (*pos + 4u > len) return false;
    const uint32_t n = read_le32(b + *pos);
    *pos += 4u;
    if (n > 5000u) return false;
    uint32_t added = 0u;
    for (uint32_t i = 0; i < n; ++i) {
        div_osiris_call_t call = {0};
        call.goal_id = goal_id;
        call.is_exit = is_exit ? 1u : 0u;
        if (!read_xstr_bounded(b, len, pos, call.name, sizeof(call.name))) return false;
        if (call.name[0] == '\0' && *pos + 4u <= len &&
            read_le32(b + *pos) == 0xFFFFFFFFu) {
            *pos += 4u;
            call.is_marker = 1u;
        } else {
            if (*pos + 3u > len) return false;
            call.flag = b[*pos];
            call.argc = b[*pos + 1u];
            call.neg = b[*pos + 2u];
            *pos += 3u;
            if (call.argc > 32u) return false;
            for (uint32_t a = 0; a < call.argc; ++a) {
                if (*pos >= len) return false;
                const uint8_t tag = b[(*pos)++];
                if (tag != 0x30u || *pos + 4u > len) return false;
                const uint32_t ty = read_le32(b + *pos);
                *pos += 4u;
                div_osiris_call_arg_t *dst = (a < DIV_OSIRIS_CALL_MAX_ARGS) ? &call.args[a] : NULL;
                if (dst) { dst->tag = tag; dst->type_id = ty; }
                if (ty == 1u) {
                    if (*pos + 4u > len) return false;
                    const int32_t iv = (int32_t)read_le32(b + *pos);
                    *pos += 4u;
                    if (dst) dst->int_val = iv;
                } else if (ty == 2u) {
                    if (*pos + 4u > len) return false;
                    float fv = 0.0f;
                    memcpy(&fv, b + *pos, 4u);
                    *pos += 4u;
                    if (dst) dst->float_val = fv;
                } else if (ty == 3u) {
                    if (*pos >= len) return false;
                    const uint8_t sub = b[(*pos)++];
                    if (dst) dst->str_sub = sub;
                    if (!read_xstr_bounded(b, len, pos,
                                           dst ? dst->str_val : NULL,
                                           dst ? sizeof(dst->str_val) : 0u)) return false;
                } else if (ty >= 4u && ty <= 64u) {
                    if (!read_xstr_bounded(b, len, pos,
                                           dst ? dst->str_val : NULL,
                                           dst ? sizeof(dst->str_val) : 0u)) return false;
                } else {
                    return false;
                }
                if (*pos + 4u > len) return false;
                const uint32_t arg_tr = read_le32(b + *pos);
                *pos += 4u;
                if ((arg_tr & ~0x01000001u) != 0u) return false;
            }
            if (*pos + 4u > len) return false;
            const uint32_t end_mark = read_le32(b + *pos);
            *pos += 4u;
            if (end_mark > 1u) return false;
        }
        if (out_calls) {
            if (*out_count == *out_cap) {
                const uint32_t next_cap = *out_cap ? (*out_cap * 2u) : 256u;
                if (next_cap < *out_cap || next_cap > (1u << 20)) return false;
                div_osiris_call_t *np = realloc(*out_calls, (size_t)next_cap * sizeof(**out_calls));
                if (!np) return false;
                *out_calls = np;
                *out_cap = next_cap;
            }
            (*out_calls)[(*out_count)++] = call;
        }
        ++added;
    }
    if (out_added) *out_added = added;
    return true;
}

static bool try_parse_goals_at(const uint8_t *b, size_t len, size_t start,
                               bool commit, div_osiris_story_db_t *db)
{
    if (start + 4u > len) return false;
    size_t pos = start;
    const uint32_t gc = read_le32(b + pos);
    pos += 4u;
    if (gc == 0u || gc > 4096u) return false;

    div_osiris_goal_record_t *goals = NULL;
    div_osiris_call_t *calls = NULL;
    uint32_t call_count = 0u, call_cap = 0u;
    if (commit) {
        goals = calloc(gc, sizeof(*goals));
        if (!goals) return false;
    }
    for (uint32_t g = 0; g < gc; ++g) {
        if (pos + 4u > len) goto fail;
        const uint32_t gid = read_le32(b + pos);
        pos += 4u;
        char name[96] = {0};
        if (!read_xstr_bounded(b, len, &pos, name, sizeof(name))) goto fail;
        if (pos + 1u + 4u > len) goto fail;
        const uint8_t completed = b[pos++];
        const uint32_t pc = read_le32(b + pos);
        pos += 4u;
        if (pc > 64u || pos + (size_t)pc * 4u + 4u > len) goto fail;
        if (commit) {
            goals[g].id = gid;
            memcpy(goals[g].name, name, sizeof(name));
            goals[g].completed = completed;
            goals[g].parent_count = (uint8_t)(pc < DIV_OSIRIS_GOAL_MAX_LINKS ? pc : DIV_OSIRIS_GOAL_MAX_LINKS);
        }
        for (uint32_t i = 0; i < pc; ++i) {
            const uint32_t pid = read_le32(b + pos);
            pos += 4u;
            if (commit && i < DIV_OSIRIS_GOAL_MAX_LINKS) goals[g].parent_ids[i] = pid;
        }
        const uint32_t sc = read_le32(b + pos);
        pos += 4u;
        if (sc > 64u || pos + (size_t)sc * 4u + 1u > len) goto fail;
        if (commit) {
            goals[g].subgoal_count = (uint8_t)(sc < DIV_OSIRIS_GOAL_MAX_LINKS ? sc : DIV_OSIRIS_GOAL_MAX_LINKS);
        }
        for (uint32_t i = 0; i < sc; ++i) {
            const uint32_t sid = read_le32(b + pos);
            pos += 4u;
            if (commit && i < DIV_OSIRIS_GOAL_MAX_LINKS) goals[g].subgoal_ids[i] = sid;
        }
        const uint8_t state = b[pos++];
        if (commit) {
            goals[g].state = state;
            goals[g].init_offset = call_count;
        }
        uint32_t ni = 0u, ne = 0u;
        if (!parse_goal_call_list(b, len, &pos, gid, false,
                                  commit ? &calls : NULL, &call_count, &call_cap, &ni)) goto fail;
        if (commit) {
            goals[g].init_count = ni;
            goals[g].exit_offset = call_count;
        }
        if (!parse_goal_call_list(b, len, &pos, gid, true,
                                  commit ? &calls : NULL, &call_count, &call_cap, &ne)) goto fail;
        if (commit) goals[g].exit_count = ne;
    }
    if (pos != len && pos + 4u != len) goto fail;
    if (commit) {
        db->goals_start_offset = start;
        db->goals_end_offset = pos;
        db->goal_count = gc;
        db->goals = goals;
        db->call_count = call_count;
        db->calls = calls;
    }
    return true;
fail:
    free(goals);
    free(calls);
    return false;
}

static void copy_cstr(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    size_t i = 0u;
    if (src) while (src[i] && i + 1u < cap) { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
}

static void build_story_indices(div_osiris_story_db_t *db)
{
    uint32_t nd_cap = 0u, tr_cap = 0u, at_cap = 0u, qe_cap = 0u;
    for (uint32_t i = 0; i < db->call_count; ++i) {
        const div_osiris_call_t *c = &db->calls[i];
        if (c->is_marker || c->is_exit) continue;
        if ((strcmp(c->name, "DefaultDialog") == 0 || strcmp(c->name, "DefaultNpcDialog") == 0) &&
            c->argc >= 2u && c->args[0].str_val[0]) {
            if (db->npc_dialog_count == nd_cap) {
                uint32_t nc = nd_cap ? nd_cap * 2u : 128u;
                div_osiris_npc_dialog_bind_t *p = realloc(db->npc_dialogs, (size_t)nc * sizeof(*p));
                if (!p) continue;
                db->npc_dialogs = p; nd_cap = nc;
            }
            div_osiris_npc_dialog_bind_t *b = &db->npc_dialogs[db->npc_dialog_count++];
            copy_cstr(b->npc_name, sizeof(b->npc_name), c->args[0].str_val);
            copy_cstr(b->dialog_name, sizeof(b->dialog_name), c->args[1].str_val);
            copy_cstr(b->quest_name, sizeof(b->quest_name), c->argc >= 3u ? c->args[2].str_val : "");
        } else if ((strcmp(c->name, "Trader") == 0 || strcmp(c->name, "IsTrader") == 0 ||
                    strcmp(c->name, "SetTradeStats") == 0) && c->argc >= 1u && c->args[0].str_val[0]) {
            uint32_t idx = UINT32_MAX;
            for (uint32_t k = 0; k < db->trader_count; ++k) {
                if (strcmp(db->traders[k].npc_name, c->args[0].str_val) == 0) { idx = k; break; }
            }
            if (idx == UINT32_MAX) {
                if (db->trader_count == tr_cap) {
                    uint32_t nc = tr_cap ? tr_cap * 2u : 128u;
                    div_osiris_trade_bind_t *p = realloc(db->traders, (size_t)nc * sizeof(*p));
                    if (!p) continue;
                    db->traders = p; tr_cap = nc;
                }
                idx = db->trader_count++;
                memset(&db->traders[idx], 0, sizeof(db->traders[idx]));
                copy_cstr(db->traders[idx].npc_name, sizeof(db->traders[idx].npc_name), c->args[0].str_val);
                db->traders[idx].buy_pct = 120;
                db->traders[idx].sell_pct = 40;
                db->traders[idx].gold = 500;
            }
            db->traders[idx].is_trader = 1u;
            if (strcmp(c->name, "Trader") == 0 && c->argc >= 2u && c->args[1].str_val[0])
                copy_cstr(db->traders[idx].table_name, sizeof(db->traders[idx].table_name), c->args[1].str_val);
            else if (strcmp(c->name, "SetTradeStats") == 0 && c->argc >= 4u) {
                if (c->args[1].type_id == 1u && c->args[1].int_val > 0) db->traders[idx].gold = c->args[1].int_val;
                if (c->args[2].type_id == 1u && c->args[2].int_val > 0) db->traders[idx].buy_pct = c->args[2].int_val;
                if (c->args[3].type_id == 1u && c->args[3].int_val > 0) db->traders[idx].sell_pct = c->args[3].int_val;
            }
        } else if (strcmp(c->name, "DialogEvent_QuestData") == 0 && c->argc >= 3u) {
            if (db->quest_event_count == qe_cap) {
                uint32_t nc = qe_cap ? qe_cap * 2u : 128u;
                div_osiris_quest_event_bind_t *p = realloc(db->quest_events, (size_t)nc * sizeof(*p));
                if (!p) continue;
                db->quest_events = p; qe_cap = nc;
            }
            div_osiris_quest_event_bind_t *q = &db->quest_events[db->quest_event_count++];
            copy_cstr(q->dialog_name, sizeof(q->dialog_name), c->args[0].str_val);
            copy_cstr(q->event_name, sizeof(q->event_name), c->args[1].str_val);
            copy_cstr(q->quest_name, sizeof(q->quest_name), c->args[2].str_val);
            q->status = (c->argc >= 4u && c->args[3].type_id == 1u) ? c->args[3].int_val : 1;
        } else if ((strcmp(c->name, "GuardTypeNpc") == 0 ||
                    strcmp(c->name, "NpcFollowsAlignment") == 0 ||
                    strcmp(c->name, "SetAlignmentRelation") == 0 ||
                    strcmp(c->name, "SetHitpoints") == 0) && c->argc >= 2u && c->args[0].str_val[0]) {
            if (db->npc_attr_count == at_cap) {
                uint32_t nc = at_cap ? at_cap * 2u : 128u;
                div_osiris_npc_attr_bind_t *p = realloc(db->npc_attrs, (size_t)nc * sizeof(*p));
                if (!p) continue;
                db->npc_attrs = p; at_cap = nc;
            }
            div_osiris_npc_attr_bind_t *a = &db->npc_attrs[db->npc_attr_count++];
            memset(a, 0, sizeof(*a));
            copy_cstr(a->subject, sizeof(a->subject), c->args[0].str_val);
            if (strcmp(c->name, "GuardTypeNpc") == 0) {
                a->kind = 0u;
                copy_cstr(a->target, sizeof(a->target), c->args[1].str_val);
            } else if (strcmp(c->name, "NpcFollowsAlignment") == 0) {
                a->kind = 1u;
                copy_cstr(a->target, sizeof(a->target), c->args[1].str_val);
            } else if (strcmp(c->name, "SetAlignmentRelation") == 0 && c->argc >= 3u) {
                a->kind = 2u;
                copy_cstr(a->target, sizeof(a->target), c->args[1].str_val);
                a->value = c->args[2].int_val;
            } else {
                a->kind = 3u;
                a->value = c->args[1].int_val;
            }
        } else if (strcmp(c->name, "ExpForLevel") == 0 && c->argc >= 2u &&
                   c->args[0].type_id == 1u && c->args[1].type_id == 1u) {
            int32_t lv = c->args[0].int_val;
            if (lv >= 1 && lv < 64 && c->args[1].int_val > 0) {
                db->xp_table[lv] = (uint32_t)c->args[1].int_val;
                if ((uint32_t)lv >= db->xp_table_count) db->xp_table_count = (uint32_t)lv + 1u;
            }
        }
    }
}

void div_story000_db_free(div_osiris_story_db_t *db)
{
    if (!db) return;
    free(db->rete_graph);
    free(db->rete_actions);
    free(db->rete_action_args);
    free(db->adapters);
    free(db->adapter_consts);
    free(db->adapter_o2i);
    free(db->adapter_i2o);
    free(db->init_dbs);
    free(db->init_facts);
    free(db->init_fact_vals);

    free(db->rete_action_strings);
    free(db->goals);
    free(db->calls);
    free(db->npc_dialogs);
    free(db->traders);
    free(db->npc_attrs);
    free(db->quest_events);
    memset(db, 0, sizeof(*db));
}

static uint32_t scan_xstr_inline(const uint8_t *buf, size_t start, size_t end,
                                 char *out, size_t cap, size_t *out_next)
{
    if (start >= end) return 0u;
    const uint8_t *nul = memchr(buf + start, DIV_OSIRIS_XOR_KEY, end - start);
    if (!nul) return 0u;
    size_t n = (size_t)(nul - (buf + start));
    if (n >= cap) return 0u;
    for (size_t i = 0u; i < n; ++i) {
        uint8_t c = buf[start + i] ^ DIV_OSIRIS_XOR_KEY;
        if (c < 0x20u || c > 0x7eu) return 0u;
        out[i] = (char)c;
    }
    out[n] = '\0';
    if (out_next) *out_next = start + n + 1u;
    return 1u;
}

static bool story_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ac = (unsigned char)*a++, bc = (unsigned char)*b++;
        if (ac >= 'A' && ac <= 'Z') ac = (unsigned char)(ac + ('a' - 'A'));
        if (bc >= 'A' && bc <= 'Z') bc = (unsigned char)(bc + ('a' - 'A'));
        if (ac != bc) return false;
    }
    return *a == *b;
}

static size_t story_utf8_valid_seq(const unsigned char *s, size_t rem)
{
    if (rem == 0u) return 0u;
    unsigned char c0 = s[0];
    if (c0 < 0x80u) return 1u;
    if (c0 >= 0xC2u && c0 <= 0xDFu)
        return (rem >= 2u && (s[1] & 0xC0u) == 0x80u) ? 2u : 0u;
    if (c0 >= 0xE0u && c0 <= 0xEFu) {
        if (rem < 3u || (s[1] & 0xC0u) != 0x80u || (s[2] & 0xC0u) != 0x80u) return 0u;
        if ((c0 == 0xE0u && s[1] < 0xA0u) || (c0 == 0xEDu && s[1] >= 0xA0u)) return 0u;
        return 3u;
    }
    if (c0 >= 0xF0u && c0 <= 0xF4u) {
        if (rem < 4u || (s[1] & 0xC0u) != 0x80u || (s[2] & 0xC0u) != 0x80u || (s[3] & 0xC0u) != 0x80u) return 0u;
        if ((c0 == 0xF0u && s[1] < 0x90u) || (c0 == 0xF4u && s[1] >= 0x90u)) return 0u;
        return 4u;
    }
    return 0u;
}

static bool rete_str_pool_add(char **pool, size_t *len, size_t *cap,
                              const char *src, size_t max_len, uint32_t *out_off, bool exact)
{
    if (!src || !src[0]) { *out_off = 0u; return true; }
    size_t n = 0u;
    while (n < max_len && src[n]) ++n;
    size_t need = n + 1u;
    size_t total = *len + need;
    if (total < *len || total > (size_t)UINT32_MAX) return false;
    if (total > *cap) {
        size_t ncap = *cap ? *cap : 256u;
        while (ncap < total) {
            if (ncap > (size_t)UINT32_MAX / 2u) { ncap = total; break; }
            ncap *= 2u;
        }
        char *grown = realloc(*pool, ncap);
        if (!grown) return false;
        *pool = grown;
        *cap = ncap;
    }
    uint32_t off = (uint32_t)*len;
    if (exact) memcpy(*pool + *len, src, n);
    else for (size_t i = 0u; i < n; ) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80u) {
            (*pool)[*len + i] = ((c >= 32u && c != 127u) || c == '\t' || c == '\r' || c == '\n') ? (char)c : ' ';
            ++i;
        } else {
            size_t seq = story_utf8_valid_seq((const unsigned char *)(src + i), n - i);
            if (seq > 1u) {
                memcpy((*pool) + *len + i, src + i, seq);
                i += seq;
            } else {
                (*pool)[*len + i] = ' ';
                ++i;
            }
        }
    }
    (*pool)[*len + n] = '\0';
    *len += need;
    *out_off = off;
    return true;
}

static void *grow_pool_buf(void *pool, uint32_t *cap, uint32_t need, size_t size)
{
    if (need <= *cap) return pool;
    uint32_t n = *cap ? *cap : 16u;
    while (n < need) {
        if (n > UINT32_MAX / 2u) { n = need; break; }
        n *= 2u;
    }
    if ((uint64_t)n * size > SIZE_MAX) return NULL;
    void *p = realloc(pool, (size_t)n * size);
    if (!p) return NULL;
    *cap = n;
    return p;
}

static bool scan_xstr_val(const uint8_t *buf, size_t start, size_t end,
                          char *out, size_t cap, size_t *next)
{
    if (start >= end || cap == 0u) return false;
    const uint8_t *term = memchr(buf + start, DIV_OSIRIS_XOR_KEY, end - start);
    if (!term) return false;
    size_t n = (size_t)(term - (buf + start));
    if (n >= cap) return false;
    for (size_t i = 0u; i < n; ++i) {
        uint8_t c = buf[start + i] ^ DIV_OSIRIS_XOR_KEY;
        out[i] = (char)c;
    }
    for (size_t i = 0u; i < n; ) {
        unsigned char c = (unsigned char)out[i];
        if ((c >= 0x20u && c <= 0x7eu) || c == '\t' || c == '\r' || c == '\n') {
            ++i;
        } else {
            size_t seq = story_utf8_valid_seq((const unsigned char *)out + i, n - i);
            if (seq <= 1u) return false;
            i += seq;
        }
    }
    out[n] = '\0'; *next = start + n + 1u;
    return true;
}

static div_status_t parse_typed_val(const uint8_t *buf, size_t *pos, size_t end,
                                    char **pool, size_t *len, size_t *cap,
                                    div_osiris_val_t *out)
{
    memset(out, 0, sizeof(*out));
    if (*pos > end || end - *pos < 5u || buf[*pos] != 0x30u) return DIV_ERR_INVALID;
    uint32_t ty = read_le32(buf + *pos + 1u); *pos += 5u;
    if (ty == 0u) return DIV_OK;
    if (ty == 1u || ty == 2u) {
        if (end - *pos < 4u) return DIV_ERR_INVALID;
        uint32_t bits = read_le32(buf + *pos); *pos += 4u;
        if (ty == 1u) { out->kind = DIV_OSI_VAL_INT; memcpy(&out->i32, &bits, 4u); }
        else { out->kind = DIV_OSI_VAL_FLOAT; memcpy(&out->f32, &bits, 4u); }
        return DIV_OK;
    }
    if (ty < 3u || ty > 64u) return DIV_ERR_INVALID;
    if (ty == 3u) {
        if (*pos >= end || buf[*pos] > 1u) return DIV_ERR_INVALID;
        uint8_t sub = buf[(*pos)++];
        if (sub == 0u) { out->kind = DIV_OSI_VAL_NONE; return DIV_OK; }
    }
    out->kind = DIV_OSI_VAL_STR;
    char value[512];
    if (*pos >= end) return DIV_ERR_INVALID;
    const uint8_t *nul = memchr(buf + *pos, DIV_OSIRIS_XOR_KEY, end - *pos);
    if (!nul) return DIV_ERR_INVALID;
    size_t n = (size_t)(nul - (buf + *pos));
    if (n >= sizeof(value)) return DIV_ERR_INVALID;
    if (!scan_xstr_val(buf, *pos, end, value, sizeof(value), pos)) return DIV_ERR_INVALID;
    if (!rete_str_pool_add(pool, len, cap, value, n, &out->str_off, true)) return DIV_ERR_INTERNAL;
    return DIV_OK;
}

static div_status_t parse_rete_tables(const uint8_t *buf, size_t pos, size_t end,
                                      char **pool, size_t *len, size_t *cap,
                                      div_osiris_story_db_t *db)
{
    uint32_t acap = 0u, ccap = 0u, ocap = 0u, icap = 0u, dcap = 0u, fcap = 0u, vcap = 0u;
#define REQUIRE(n) do { if (pos > end || (size_t)(n) > end - pos) return DIV_ERR_INVALID; } while (0)
#define GROW(field, capacity, needed) do { \
    uint32_t grow_needed = (needed); \
    void *grown = grow_pool_buf(db->field, &(capacity), grow_needed, sizeof(*db->field)); \
    if (grow_needed > 0u && !grown) return DIV_ERR_INTERNAL; \
    if (grown) db->field = grown; \
} while (0)
    REQUIRE(4u); uint32_t ac = read_le32(buf + pos); pos += 4u;
    if (ac > 65536u) return DIV_ERR_INVALID;
    if (ac > (end - pos) / 7u) return DIV_ERR_INVALID;
    GROW(adapters, acap, ac);
    for (uint32_t i = 0u; i < ac; ++i) {
        REQUIRE(5u); div_osiris_adapter_t *a = &db->adapters[i]; memset(a, 0, sizeof(*a));
        a->id = read_le32(buf + pos); pos += 4u;
        if (a->id != i + 1u) return DIV_ERR_INVALID;
        a->const_count = buf[pos++]; a->const_offset = db->adapter_const_count;
        if (a->const_count > (end - pos) / 6u) return DIV_ERR_INVALID;
        if (a->const_count > UINT32_MAX - db->adapter_const_count) return DIV_ERR_INVALID;
        GROW(adapter_consts, ccap, db->adapter_const_count + a->const_count);
        for (uint32_t j = 0u; j < a->const_count; ++j) {
            REQUIRE(1u); div_osiris_adapter_const_t *c = &db->adapter_consts[db->adapter_const_count++];
            memset(c, 0, sizeof(*c)); c->col = buf[pos++];
            div_status_t st = parse_typed_val(buf, &pos, end, pool, len, cap, &c->val); if (st != DIV_OK) return st;
        }
        REQUIRE(1u); a->o2i_len = buf[pos++]; a->o2i_offset = db->adapter_o2i_count;
        REQUIRE(a->o2i_len); if (a->o2i_len > UINT32_MAX - db->adapter_o2i_count) return DIV_ERR_INVALID;
        GROW(adapter_o2i, ocap, db->adapter_o2i_count + a->o2i_len);
        if (a->o2i_len) memcpy(db->adapter_o2i + db->adapter_o2i_count, buf + pos, a->o2i_len);
        pos += a->o2i_len; db->adapter_o2i_count += a->o2i_len;
        REQUIRE(1u); a->i2o_len = buf[pos++]; a->i2o_offset = db->adapter_i2o_count;
        uint32_t bytes = (uint32_t)a->i2o_len * 2u; REQUIRE(bytes);
        if (bytes > UINT32_MAX - db->adapter_i2o_count) return DIV_ERR_INVALID;
        GROW(adapter_i2o, icap, db->adapter_i2o_count + bytes);
        if (bytes) memcpy(db->adapter_i2o + db->adapter_i2o_count, buf + pos, bytes);
        pos += bytes; db->adapter_i2o_count += bytes; ++db->adapter_count;
    }
    REQUIRE(4u); uint32_t dc = read_le32(buf + pos); pos += 4u;
    if (dc > 16384u) return DIV_ERR_INVALID;
    if (dc > (end - pos) / 9u) return DIV_ERR_INVALID;
    GROW(init_dbs, dcap, dc);
    for (uint32_t i = 0u; i < dc; ++i) {
        REQUIRE(5u); div_osiris_init_db_t *d = &db->init_dbs[i]; memset(d, 0, sizeof(*d));
        d->id = read_le32(buf + pos); pos += 4u; if (d->id != i + 1u) return DIV_ERR_INVALID;
        d->arity = buf[pos++]; REQUIRE((size_t)d->arity * 4u + 4u); pos += (size_t)d->arity * 4u;
        d->fact_count = read_le32(buf + pos); pos += 4u; d->fact_offset = db->init_fact_count;
        if (d->fact_count > 100000u || d->fact_count > UINT32_MAX - db->init_fact_count) return DIV_ERR_INVALID;
        size_t min_fact = 1u + (size_t)d->arity * 5u;
        if (d->fact_count > (end - pos) / min_fact) return DIV_ERR_INVALID;
        GROW(init_facts, fcap, db->init_fact_count + d->fact_count);
        for (uint32_t j = 0u; j < d->fact_count; ++j) {
            REQUIRE(1u); div_osiris_init_fact_t *f = &db->init_facts[db->init_fact_count++]; memset(f, 0, sizeof(*f));
            f->col_count = buf[pos++]; f->val_offset = db->init_fact_val_count;
            if (f->col_count != d->arity) return DIV_ERR_INVALID;
            if (f->col_count > UINT32_MAX - db->init_fact_val_count) return DIV_ERR_INVALID;
            if ((size_t)f->col_count * 5u > end - pos) return DIV_ERR_INVALID;
            GROW(init_fact_vals, vcap, db->init_fact_val_count + f->col_count);
            for (uint32_t k = 0u; k < f->col_count; ++k) {
                div_status_t st = parse_typed_val(buf, &pos, end, pool, len, cap, &db->init_fact_vals[db->init_fact_val_count++]);
                if (st != DIV_OK) return st;
            }
        }
        ++db->init_db_count;
    }
#undef REQUIRE
#undef GROW
    return pos == end ? DIV_OK : DIV_ERR_INVALID;
}

/* Retail 1/2 RETE preamble ends with the authoritative node count (DD1: 10759, BD: 1638).
 * Nodes use retail layouts: And/NotAnd 62B (right_id +16), RelOp full operands, Rule has_params, 5B trailer, u8 eac var table, u32.
 * Adapter and Initial DB tables follow immediately through goals_start_offset. */
static div_status_t parse_rete_graph_section(const uint8_t *buf, size_t start, size_t end,
                                     const div_osiris_compiled_story_t *cs,
                                     div_osiris_story_db_t *db)
{
    if (!buf || !db || start >= end) return DIV_OK;
    size_t hdr = (buf[start] == 1u) ? 9u : ((buf[start] == 2u) ? 13u : 0u);
    if (hdr == 0u) return DIV_ERR_INVALID;
    if (start + hdr > end) return DIV_ERR_INVALID;
    uint32_t section_nc = read_le32(buf + start + hdr - 4u);
    if (section_nc > 65536u) return DIV_ERR_INVALID;
    if (section_nc > (end - (start + hdr)) / 11u) return DIV_ERR_INVALID;
    div_osiris_rete_node_t *nodes = section_nc ? calloc(section_nc, sizeof(*nodes)) : NULL;
    if (section_nc > 0u && !nodes) return DIV_ERR_INTERNAL;
    div_osiris_rete_action_t *actions = NULL;
    uint32_t action_count = 0u, action_cap = 0u, arg_cap = 0u;
    div_osiris_rete_action_t *rule_acts = malloc(64u * sizeof(*rule_acts));
    if (!rule_acts) {
        free(actions);
        free(nodes);
        return DIV_ERR_INTERNAL;
    }
    char *str_pool = malloc(256u);
    size_t str_len = 1u, str_cap = 256u;
    if (!str_pool) {
        free(rule_acts);
        free(actions);
        free(nodes);
        return DIV_ERR_INTERNAL;
    }
    str_pool[0] = '\0';

    size_t q = start + hdr;
    for (uint32_t count = 0u; count < section_nc; ++count) {
        if (q > end || end - q < 10u) {
            free(str_pool); free(rule_acts); free(actions); free(nodes);
            return DIV_ERR_INVALID;
        }
        uint8_t nt = buf[q];
        uint32_t ref = read_le32(buf + q + 5u);
        char nm[256];
        size_t body = 0u;
        if (nt < 1u || nt > 8u || read_le32(buf + q + 1u) != count + 1u ||
            ref > 5000u || !scan_xstr_inline(buf, q + 9u, end, nm, sizeof(nm), &body)) {
            free(str_pool); free(rule_acts); free(actions); free(nodes);
            return DIV_ERR_INVALID;
        }
        div_osiris_rete_node_t *rn = &nodes[count];
        rn->id = count + 1u;
        rn->node_type = nt;
        rn->ref = ref;
        copy_cstr(rn->name, sizeof(rn->name), nm);
        size_t next_q = body;
        if ((nt == 1u || nt == 2u) && end - body < 5u) {
            free(str_pool); free(rule_acts); free(actions); free(nodes);
            return DIV_ERR_INVALID;
        }
        if ((nt == 1u || nt == 2u) && body + 5u <= end) {
            rn->node_arity = buf[body];
            next_q = body + 5u;
            uint32_t ec = read_le32(buf + body + 1u);
            if (ec > 4096u || (size_t)ec * 12u > end - (body + 5u)) {
                free(str_pool); free(rule_acts); free(actions); free(nodes);
                return DIV_ERR_INVALID;
            }
            for (uint32_t ei = 0u; ei < ec; ++ei) {
                if (read_le32(buf + body + 5u + (size_t)ei * 12u) > section_nc) {
                    free(str_pool); free(rule_acts); free(actions); free(nodes);
                    return DIV_ERR_INVALID;
                }
            }
            if (ec > 0u) {
                next_q = body + 5u + (size_t)ec * 12u;
                rn->edge_count = ec > 255u ? 255u : (uint8_t)ec;
                rn->target_id = read_le32(buf + body + 5u);
            }
        } else if (nt == 3u && body < end) {
            rn->node_arity = buf[body]; next_q = body + 1u;
        } else if (nt == 4u || nt == 5u) {
            size_t body_size = 62u;
            if (body_size > end - body) {
                free(str_pool); free(rule_acts); free(actions); free(nodes);
                return DIV_ERR_INVALID;
            }
            next_q = body + body_size;
            rn->target_id = read_le32(buf + body);
            rn->left_id = read_le32(buf + body + 12u);
            rn->right_id = read_le32(buf + body + 16u);
            rn->left_adapter_id = read_le32(buf + body + 20u);
            rn->right_adapter_id = read_le32(buf + body + 24u);
        } else if (nt == 6u) {
            if (end - body < 47u || buf[body + 39u] != 0x30u) {
                free(str_pool); free(rule_acts); free(actions); free(nodes);
                return DIV_ERR_INVALID;
            }
            rn->target_id = read_le32(buf + body);
            rn->left_id = read_le32(buf + body + 12u);
            rn->left_adapter_id = read_le32(buf + body + 16u);
            size_t rpos = body + 39u;
            div_status_t st = parse_typed_val(buf, &rpos, end, &str_pool, &str_len, &str_cap, &rn->relop_lval);
            if (st == DIV_OK) st = parse_typed_val(buf, &rpos, end, &str_pool, &str_len, &str_cap, &rn->relop_rval);
            if (st == DIV_OK && (rpos > end || end - rpos < 4u || read_le32(buf + rpos) > 5u)) st = DIV_ERR_INVALID;
            if (st != DIV_OK) { free(str_pool); free(rule_acts); free(actions); free(nodes); return st; }
            rn->has_relop = 1u; rn->relop_lcol = buf[body + 37u]; rn->relop_rcol = buf[body + 38u];
            rn->relop_op = (uint8_t)read_le32(buf + rpos); next_q = rpos + 4u;
        } else if (nt == 7u && end - body < 41u) {
            free(str_pool); free(rule_acts); free(actions); free(nodes);
            return DIV_ERR_INVALID;
        } else if (nt == 7u && body + 41u <= end) {
            next_q = body + 41u;
            rn->left_id = read_le32(buf + body + 12u);
            rn->left_adapter_id = read_le32(buf + body + 16u);
            uint32_t act_cnt = read_le32(buf + body + 37u);
            if (act_cnt > 65536u) {
                free(str_pool); free(rule_acts); free(actions); free(nodes);
                return DIV_ERR_INVALID;
            }
            if (act_cnt > (end - (body + 41u)) / 5u) {
                free(str_pool); free(rule_acts); free(actions); free(nodes);
                return DIV_ERR_INVALID;
            }
            size_t cur = body + 41u;
            uint32_t rule_act_count = 0u;
            bool rule_ok = true;
            if (act_cnt > 0u) {
                div_osiris_rete_action_t *grown_rules = realloc(rule_acts, (size_t)act_cnt * sizeof(*rule_acts));
                if (!grown_rules) { free(str_pool); free(rule_acts); free(actions); free(nodes); return DIV_ERR_INTERNAL; }
                rule_acts = grown_rules;
                for (uint32_t a = 0u; a < act_cnt; ++a) {
                    char anm[128];
                    if (!scan_xstr_inline(buf, cur, end, anm, sizeof(anm), &cur)) {
                        rule_ok = false;
                        break;
                    }
                    if (anm[0] == '\0') {
                        if (cur + 4u > end) { rule_ok = false; break; }
                        cur += 4u;
                        continue;
                    }
                    if (cur >= end) { rule_ok = false; break; }
                    uint8_t has_params = buf[cur++];
                    if (has_params > 1u) { rule_ok = false; break; }
                    uint8_t argc = 0u;
                    if (has_params != 0u) {
                        if (cur >= end) { rule_ok = false; break; }
                        argc = buf[cur++];
                        if (argc > 32u) { rule_ok = false; break; }
                    }
                    char tmp_arg0[512] = {0}, tmp_arg1[512] = {0};
                    int32_t tmp_iarg = 0;
                    uint8_t tmp_has_iarg = 0u;
                    uint32_t string_slot = 0u;
                    bool args_const_ok = (argc > 0u);
                    uint32_t arg_offset = db->rete_action_arg_count;
                    for (uint32_t i = 0u; i < argc; ++i) {
                        if (db->rete_action_arg_count == UINT32_MAX) { free(str_pool); free(rule_acts); free(actions); free(nodes); return DIV_ERR_INTERNAL; }
                        void *grown = grow_pool_buf(db->rete_action_args, &arg_cap, db->rete_action_arg_count + 1u, sizeof(*db->rete_action_args));
                        if (!grown) { free(str_pool); free(rule_acts); free(actions); free(nodes); return DIV_ERR_INTERNAL; }
                        db->rete_action_args = grown;
                        div_osiris_rete_action_arg_t *arg = &db->rete_action_args[db->rete_action_arg_count++];
                        memset(arg, 0, sizeof(*arg));
                        if (cur + 6u > end) { rule_ok = false; break; }
                        uint8_t is_var = buf[cur++];
                        if (is_var > 1u || buf[cur] != 0x30u) { rule_ok = false; break; }
                        uint32_t ty = read_le32(buf + cur + 1u);
                        arg->is_var = is_var;
                        div_status_t vst = parse_typed_val(buf, &cur, end, &str_pool, &str_len, &str_cap, &arg->val);
                        if (vst != DIV_OK) { free(str_pool); free(rule_acts); free(actions); free(nodes); return vst; }
                        if (ty == 0u || ty == 2u || ty == 3u) {
                            args_const_ok = false;
                        } else if (ty == 1u) {
                            if (is_var == 0u && !tmp_has_iarg) { tmp_iarg = arg->val.i32; tmp_has_iarg = 1u; }
                            else args_const_ok = false;
                        } else if (ty >= 4u && ty <= 64u) {
                            const char *aval = str_pool + arg->val.str_off;
                            if (is_var != 0u) args_const_ok = false;
                            else if (!(i == 0u && story_ci_eq(anm, "TeleportToLocation") &&
                                       story_ci_eq(aval, "ENGINE_GAME"))) {
                                if (string_slot == 0u) copy_cstr(tmp_arg0, sizeof(tmp_arg0), aval);
                                else if (string_slot == 1u) copy_cstr(tmp_arg1, sizeof(tmp_arg1), aval);
                                else args_const_ok = false;
                                ++string_slot;
                            }
                        } else { rule_ok = false; break; }
                        if (is_var == 0u) {
                            if (cur + 3u > end || buf[cur] > 1u ||
                                buf[cur + 1u] != 0u || buf[cur + 2u] != 0u) {
                                rule_ok = false; break;
                            }
                            cur += 3u;
                        } else {
                            if (cur + 6u > end) { rule_ok = false; break; }
                            arg->var_slot = buf[cur + 3u];
                            cur += 6u;
                        }
                    }
                    if (!rule_ok) break;
                    if (cur + 5u > end || buf[cur] > 1u || buf[cur + 1u] != 0u ||
                        buf[cur + 2u] != 0u || buf[cur + 3u] != 0u) {
                        rule_ok = false; break;
                    }
                    cur += 5u;
                    if (tmp_has_iarg != 0u &&
                        (story_ci_eq(anm, "TeleportToLocation") ||
                         story_ci_eq(anm, "SetLocation") ||
                         story_ci_eq(anm, "Teleport")))
                        args_const_ok = false;
                    {
                        div_osiris_rete_action_t *act = &rule_acts[rule_act_count++];
                        memset(act, 0, sizeof(*act));
                        act->arg_offset = arg_offset; act->arg_count = argc;
                        if (!rete_str_pool_add(&str_pool, &str_len, &str_cap, anm, 47u, &act->name_off, false) ||
                            (args_const_ok &&
                             (!rete_str_pool_add(&str_pool, &str_len, &str_cap, tmp_arg0, 511u, &act->arg0_off, false) ||
                              !rete_str_pool_add(&str_pool, &str_len, &str_cap, tmp_arg1, 511u, &act->arg1_off, false)))) {
                            free(str_pool);
                            free(rule_acts);
                            free(actions);
                            free(nodes);
                            return DIV_ERR_INTERNAL;
                        }
                        act->iarg = args_const_ok ? tmp_iarg : 0;
                        act->has_iarg = args_const_ok ? tmp_has_iarg : 0u;
                    }
                }
            }
            if (rule_ok) {
                if (cur >= end) rule_ok = false;
                else {
                    uint8_t eac = buf[cur++];
                    for (uint32_t i = 0u; i < eac; ++i) {
                        if (cur >= end || buf[cur] > 1u) { rule_ok = false; break; }
                        uint8_t is_var = buf[cur++];
                        div_osiris_val_t val;
                        div_status_t vst = parse_typed_val(buf, &cur, end, &str_pool, &str_len, &str_cap, &val);
                        if (vst != DIV_OK) { free(str_pool); free(rule_acts); free(actions); free(nodes); return vst; }
                        size_t trailer = is_var ? 6u : 3u;
                        if (cur + trailer > end) { rule_ok = false; break; }
                        cur += trailer;
                    }
                    if (rule_ok) {
                        if (cur + 4u > end) rule_ok = false;
                        else cur += 4u;
                    }
                }
            }
            if (!rule_ok) {
                free(str_pool);
                free(rule_acts);
                free(actions);
                free(nodes);
                return DIV_ERR_INVALID;
            }
            next_q = cur;
            if (act_cnt > 0u) {
                if (rule_act_count > 0u) {
                    copy_cstr(rn->action_name, sizeof(rn->action_name), str_pool + rule_acts[0].name_off);
                    if (strlen(str_pool + rule_acts[0].arg0_off) < sizeof(rn->action_arg0))
                        copy_cstr(rn->action_arg0, sizeof(rn->action_arg0), str_pool + rule_acts[0].arg0_off);
                    if (strlen(str_pool + rule_acts[0].arg1_off) < sizeof(rn->action_arg1))
                        copy_cstr(rn->action_arg1, sizeof(rn->action_arg1), str_pool + rule_acts[0].arg1_off);
                    rn->action_iarg = rule_acts[0].iarg;
                    rn->action_has_iarg = rule_acts[0].has_iarg;
                }
                if (rule_act_count > 0u &&
                    rule_act_count <= UINT32_MAX - action_count) {
                    uint32_t needed = action_count + rule_act_count;
                    if (needed > action_cap) {
                        uint32_t new_cap = action_cap ? action_cap : 64u;
                        while (new_cap < needed) {
                            if (new_cap > UINT32_MAX / 2u) { new_cap = UINT32_MAX; break; }
                            new_cap *= 2u;
                        }
                        div_osiris_rete_action_t *grown = NULL;
                        if ((uint64_t)new_cap * sizeof(*actions) <= SIZE_MAX)
                            grown = realloc(actions, (size_t)new_cap * sizeof(*actions));
                        if (!grown) {
                            free(str_pool);
                            free(rule_acts);
                            free(actions);
                            free(nodes);
                            return DIV_ERR_INTERNAL;
                        }
                        actions = grown;
                        action_cap = new_cap;
                    }
                    if (needed <= action_cap) {
                        memcpy(actions + action_count, rule_acts, (size_t)rule_act_count * sizeof(*actions));
                        rn->action_offset = action_count;
                        rn->action_count = rule_act_count;
                        action_count = needed;
                    }
                }
            }
        } else if ((nt == 3u || nt == 8u) && body >= end) {
            free(str_pool); free(rule_acts); free(actions); free(nodes);
            return DIV_ERR_INVALID;
        } else if (nt == 8u) { next_q = body + 1u; }
        q = next_q;
    }
    div_status_t st = parse_rete_tables(buf, q, end, &str_pool, &str_len, &str_cap, db);
    if (st != DIV_OK) { free(str_pool); free(rule_acts); free(actions); free(nodes); return st; }
    for (uint32_t i = 0u; i < section_nc; ++i) {
        if (nodes[i].target_id > section_nc || nodes[i].left_id > section_nc ||
            nodes[i].right_id > section_nc ||
            nodes[i].left_adapter_id > db->adapter_count ||
            nodes[i].right_adapter_id > db->adapter_count) {
            free(str_pool); free(rule_acts); free(actions); free(nodes);
            return DIV_ERR_INVALID;
        }
    }
    if (cs && cs->funcs) {
        for (uint32_t i = 0u; i < cs->func_count; ++i) {
            uint32_t nid = cs->funcs[i].node_id;
            if (nid >= 1u && nid <= section_nc && nodes[nid - 1u].id == nid) {
                if (nodes[nid - 1u].node_type == 2u) {
                    if (cs->funcs[i].func_type == 5u)
                        nodes[nid - 1u].is_proc = 1u;
                    else
                        nodes[nid - 1u].arity_kind = (cs->funcs[i].arity == 0u) ? 1u : 2u;
                } else if (nodes[nid - 1u].node_type == 1u) {
                    nodes[nid - 1u].arity_kind = (cs->funcs[i].arity == 0u) ? 1u : 2u;
                }
            }
        }
    }
    db->rete_graph = nodes;
    db->rete_actions = actions;
    db->rete_action_count = action_count;
    db->rete_action_strings = str_pool;
    db->rete_action_strings_len = str_len;
    db->parsed_rete_count = section_nc;
    free(rule_acts);
    return DIV_OK;
}

div_status_t div_story000_parse_full(const uint8_t *buf, size_t len,
                                     div_osiris_story_db_t *out_db)
{
    if (!out_db) return DIV_ERR_INVALID;
    memset(out_db, 0, sizeof(*out_db));
    div_osiris_compiled_story_t cs = {0};
    div_status_t st = div_story000_parse_compiled(buf, len, &cs);
    if (st != DIV_OK) return st;
    out_db->info = cs.info;
    out_db->func_count = cs.func_count;
    out_db->rete_node_count = cs.rete_node_count;
    out_db->funcs_end_offset = cs.funcs_end_offset;

    /* Locate the exact goal table boundary between funcs_end_offset and EOF. */
    size_t scan_start = out_db->funcs_end_offset;
    if (scan_start + 12u > len) {
        div_story000_compiled_free(&cs);
        return DIV_ERR_BOUNDS;
    }
    bool found = false;
    for (size_t pos = scan_start; pos + 12u <= len; ++pos) {
        const uint32_t gc = read_le32(buf + pos);
        if (gc == 0u || gc > 4096u) continue;
        if (read_le32(buf + pos + 4u) != 1u) continue;
        const uint8_t ch = buf[pos + 8u] ^ DIV_OSIRIS_XOR_KEY;
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_')) continue;
        if (try_parse_goals_at(buf, len, pos, false, NULL)) {
            if (try_parse_goals_at(buf, len, pos, true, out_db)) {
                found = true;
                break;
            }
            div_story000_db_free(out_db);
            div_story000_compiled_free(&cs);
            return DIV_ERR_INTERNAL;
        }
    }
    if (!found) {
        div_story000_db_free(out_db);
        div_story000_compiled_free(&cs);
        return DIV_ERR_INVALID;
    }
    st = parse_rete_graph_section(buf, out_db->funcs_end_offset, out_db->goals_start_offset, &cs, out_db);
    if (st != DIV_OK) {
        div_story000_db_free(out_db);
        div_story000_compiled_free(&cs);
        return st;
    }
    div_story000_compiled_free(&cs);
    build_story_indices(out_db);
    return DIV_OK;
}
