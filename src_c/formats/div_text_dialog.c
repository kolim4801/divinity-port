#include "divinity/formats.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static bool read_u32(const uint8_t *buf, size_t len, size_t *pos, uint32_t *out)
{
    if (*pos > len || len - *pos < 4u) return false;
    const uint8_t *p = buf + *pos;
    *out = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    *pos += 4u;
    return true;
}

static void *alloc_array(size_t count, size_t size, bool *ok)
{
    *ok = true;
    if (count == 0u) return NULL;
    if (size > SIZE_MAX / count) { *ok = false; return NULL; }
    void *ptr = calloc(count, size);
    if (ptr == NULL) *ok = false;
    return ptr;
}

static void heapsort_u64(uint64_t *a, size_t n)
{
    for (size_t start = n / 2u, end = n; end > 1u;) {
        size_t root;
        if (start > 0u) root = --start;
        else { uint64_t tmp = a[0]; a[0] = a[--end]; a[end] = tmp; root = 0u; }
        while (root < end / 2u) {
            size_t child = root * 2u + 1u;
            if (child + 1u < end && a[child] < a[child + 1u]) ++child;
            if (a[root] >= a[child]) break;
            uint64_t tmp = a[root]; a[root] = a[child]; a[child] = tmp;
            root = child;
        }
    }
}

static void heapsort_u32(uint32_t *a, size_t n)
{
    for (size_t start = n / 2u, end = n; end > 1u;) {
        size_t root;
        if (start > 0u) root = --start;
        else { uint32_t tmp = a[0]; a[0] = a[--end]; a[end] = tmp; root = 0u; }
        while (root < end / 2u) {
            size_t child = root * 2u + 1u;
            if (child + 1u < end && a[child] < a[child + 1u]) ++child;
            if (a[root] >= a[child]) break;
            uint32_t tmp = a[root]; a[root] = a[child]; a[child] = tmp;
            root = child;
        }
    }
}

void div_text_cmp_free(div_text_cmp_t *table)
{
    if (table == NULL) return;
    if (table->sections != NULL) {
        for (uint32_t s = 0; s < table->section_count; ++s) {
            div_text_section_t *section = &table->sections[s];
            if (section->entries != NULL) {
                for (uint32_t i = 0; i < section->count; ++i) {
                    free(section->entries[i].text);
                    free(section->entries[i].meta);
                }
            }
            free(section->entries);
        }
    }
    free(table->sections);
    memset(table, 0, sizeof(*table));
}

div_status_t div_text_cmp_parse(const uint8_t *buf, size_t len, div_text_cmp_t *out_table)
{
    if (out_table == NULL) return DIV_ERR_INVALID;
    memset(out_table, 0, sizeof(*out_table));
    if (buf == NULL) return DIV_ERR_INVALID;
    div_status_t result = DIV_ERR_BOUNDS;
    size_t pos = 0;
    uint64_t *pair_ids = NULL;
    size_t pair_count = 0u, pair_cap = 0u;
    bool ok;
    if (!read_u32(buf, len, &pos, &out_table->section_count)) goto fail;
    if (out_table->section_count > DIV_MAX_TEXT_SECTIONS) goto fail;
    out_table->sections = alloc_array(out_table->section_count, sizeof(*out_table->sections), &ok);
    if (!ok) {
        result = DIV_ERR_INTERNAL;
        goto fail;
    }
    for (uint32_t s = 0; s < out_table->section_count; ++s) {
        div_text_section_t *section = &out_table->sections[s];
        uint32_t section_id;
        if (!read_u32(buf, len, &pos, &section_id) ||
            !read_u32(buf, len, &pos, &section->count) || section->count > DIV_MAX_TEXT_ENTRIES ||
            (size_t)section->count > (len - pos) / 13u) goto fail;
        section->section_id = section_id;
        section->entries = alloc_array(section->count, sizeof(*section->entries), &ok);
        if (!ok) {
            result = DIV_ERR_INTERNAL;
            goto fail;
        }
        for (uint32_t i = 0; i < section->count; ++i) {
            div_text_entry_t *entry = &section->entries[i];
            if (!read_u32(buf, len, &pos, &entry->id) ||
                !read_u32(buf, len, &pos, &entry->text_len)) goto fail;
            if (pair_count == pair_cap) {
                if (pair_cap > SIZE_MAX / 2u / sizeof(*pair_ids)) { result = DIV_ERR_INTERNAL; goto fail; }
                size_t new_cap = pair_cap == 0u ? 2u : pair_cap * 2u;
                uint64_t *new_ids = realloc(pair_ids, new_cap * sizeof(*pair_ids));
                if (new_ids == NULL) { result = DIV_ERR_INTERNAL; goto fail; }
                pair_ids = new_ids;
                pair_cap = new_cap;
            }
            pair_ids[pair_count++] = ((uint64_t)section_id << 32) | entry->id;
            if (entry->text_len > DIV_MAX_STRING_LEN || (size_t)entry->text_len > len - pos) goto fail;
            entry->text = malloc((size_t)entry->text_len + 1u);
            if (entry->text == NULL) { result = DIV_ERR_INTERNAL; goto fail; }
            memcpy(entry->text, buf + pos, entry->text_len);
            entry->text[entry->text_len] = '\0';
            pos += entry->text_len;
            size_t meta_start = pos;
            uint32_t extra_len;
            if (len - pos < 1u) goto fail;
            ++pos;
            if (!read_u32(buf, len, &pos, &extra_len) ||
                extra_len > DIV_MAX_STRING_LEN || (size_t)extra_len > len - pos) goto fail;
            entry->meta_len = 5u + (size_t)extra_len;
            entry->meta = malloc(entry->meta_len);
            if (entry->meta == NULL) { result = DIV_ERR_INTERNAL; goto fail; }
            memcpy(entry->meta, buf + meta_start, entry->meta_len);
            pos += extra_len;
            /* Non-empty extra strings in DD1/BD text.cmp are always NUL-terminated on disk. */
            if (extra_len > 0u) {
                if (pos >= len || buf[pos] != 0u) goto fail;
                ++pos;
            }
        }
    }
    if (pos != len) goto fail;
    heapsort_u64(pair_ids, pair_count);
    for (size_t i = 1u; i < pair_count; ++i)
        if (pair_ids[i - 1u] == pair_ids[i]) { result = DIV_ERR_DUPLICATE; goto fail; }
    free(pair_ids);
    return DIV_OK;
fail:
    free(pair_ids);
    div_text_cmp_free(out_table);
    return result;
}

const char *div_text_cmp_lookup(const div_text_cmp_t *table, uint32_t section, uint32_t id)
{
    if (table == NULL || table->sections == NULL) return NULL;
    for (uint32_t s = 0; s < table->section_count; ++s) {
        const div_text_section_t *current = &table->sections[s];
        if (current->section_id != section || current->entries == NULL) continue;
        for (uint32_t i = 0; i < current->count; ++i) {
            if (current->entries[i].id == id) return current->entries[i].text;
        }
    }
    return NULL;
}

void div_dialog_ids_free(div_dialog_ids_t *ids)
{
    if (ids == NULL) return;
    free(ids->entries);
    memset(ids, 0, sizeof(*ids));
}

div_status_t div_dialog_ids_parse(const uint8_t *buf, size_t len, div_dialog_ids_t *out_ids)
{
    if (out_ids == NULL) return DIV_ERR_INVALID;
    memset(out_ids, 0, sizeof(*out_ids));
    if (buf == NULL) return DIV_ERR_INVALID;
    size_t pos = 0;
    uint32_t *id_list = NULL;
    div_status_t result = DIV_ERR_BOUNDS;
    bool ok;
    if (!read_u32(buf, len, &pos, &out_ids->version) || !read_u32(buf, len, &pos, &out_ids->count) ||
        out_ids->count > DIV_MAX_TEXT_ENTRIES || (size_t)out_ids->count > (len - pos) / 16u) goto fail;
    out_ids->entries = alloc_array(out_ids->count, sizeof(*out_ids->entries), &ok);
    if (!ok) { result = DIV_ERR_INTERNAL; goto fail; }
    id_list = alloc_array(out_ids->count, sizeof(*id_list), &ok);
    if (!ok) { result = DIV_ERR_INTERNAL; goto fail; }
    for (uint32_t i = 0; i < out_ids->count; ++i) {
        div_dialog_id_entry_t *e = &out_ids->entries[i];
        if (!read_u32(buf, len, &pos, &e->dialog_id) || !read_u32(buf, len, &pos, &e->text_offset) ||
            !read_u32(buf, len, &pos, &e->text_len) || !read_u32(buf, len, &pos, &e->flags)) goto fail;
        id_list[i] = e->dialog_id;
    }
    heapsort_u32(id_list, out_ids->count);
    for (size_t i = 1u; i < out_ids->count; ++i)
        if (id_list[i - 1u] == id_list[i]) { result = DIV_ERR_DUPLICATE; goto fail; }
    free(id_list);
    return DIV_OK;
fail:
    free(id_list);
    div_dialog_ids_free(out_ids);
    return result;
}

div_status_t div_dialog_txt_read(const uint8_t *buf, size_t len, uint32_t offset,
                                 uint32_t text_len, char *out_buf, size_t out_cap)
{
    if (buf == NULL || out_buf == NULL || out_cap == 0u) return DIV_ERR_INVALID;
    if ((size_t)offset > len || (size_t)text_len > len - (size_t)offset || (size_t)text_len >= out_cap) return DIV_ERR_BOUNDS;
    memmove(out_buf, buf + offset, text_len);
    out_buf[text_len] = '\0';
    return DIV_OK;
}

div_status_t div_dialogs_div_parse_header(const uint8_t *buf, size_t len, div_dialogs_div_header_t *out_hdr)
{
    if (out_hdr == NULL) return DIV_ERR_INVALID;
    memset(out_hdr, 0, sizeof(*out_hdr));
    if (buf == NULL) return DIV_ERR_INVALID;
    div_dialogs_div_header_t h;
    size_t pos = 0;
    if (!read_u32(buf, len, &pos, &h.version) || !read_u32(buf, len, &pos, &h.node_count) ||
        !read_u32(buf, len, &pos, &h.link_count) || !read_u32(buf, len, &pos, &h.payload_offset) ||
        h.node_count > DIV_MAX_TEXT_ENTRIES || h.link_count > DIV_MAX_TEXT_ENTRIES || h.payload_offset < 16u || (size_t)h.payload_offset > len) return DIV_ERR_BOUNDS;
    *out_hdr = h;
    return DIV_OK;
}

static bool hspace(char c) { return c == ' ' || c == '\t'; }
static char lower_ascii(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c; }

static bool decimal(const char *s, size_t n, uint32_t limit, uint32_t *value, bool *overflow)
{
    uint32_t v = 0;
    *overflow = false;
    if (n == 0u) return false;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        uint32_t d = (uint32_t)(s[i] - '0');
        if (v > (limit - d) / 10u) { *overflow = true; return false; }
        v = v * 10u + d;
    }
    *value = v;
    return true;
}

static bool key_match(const char *s, size_t n, const char *key, size_t *end)
{
    size_t i = 0, j = 0;
    while (key[j] != '\0') {
        if (key[j] == ' ') {
            if (i == n || !hspace(s[i])) return false;
            while (i < n && hspace(s[i])) ++i;
            ++j;
        } else {
            if (i == n || lower_ascii(s[i]) != key[j]) return false;
            ++i; ++j;
        }
    }
    if (i < n && !hspace(s[i]) && s[i] != ':' && s[i] != '=') return false;
    *end = i;
    return true;
}

div_status_t div_qst_parse(const char *text, size_t len, div_qst_quest_t *out_quest)
{
    if (out_quest == NULL) return DIV_ERR_INVALID;
    memset(out_quest, 0, sizeof(*out_quest));
    if (text == NULL) return DIV_ERR_INVALID;
    if (memchr(text, '\0', len) != NULL) return DIV_ERR_INVALID;
    div_qst_quest_t q = {0};
    static const char *const keys[] = {"quest id", "quest name", "quest status", "quest title", "quest description", "deed morality", "quest reward"};
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n') ++pos;
        size_t end = pos;
        if (pos < len) ++pos;
        if (end > start && text[end - 1u] == '\r') --end;
        if (end - start > DIV_MAX_QUEST_LEN + DIV_MAX_NAME_LEN) return DIV_ERR_BOUNDS;
        while (start < end && hspace(text[start])) ++start;
        while (end > start && hspace(text[end - 1u])) --end;
        if (start == end || text[start] == '#' || text[start] == ';') continue;
        size_t k, at = 0;
        for (k = 0; k < sizeof(keys) / sizeof(keys[0]); ++k)
            if (key_match(text + start, end - start, keys[k], &at)) break;
        if (k == sizeof(keys) / sizeof(keys[0])) continue;
        at += start;
        while (at < end && hspace(text[at])) ++at;
        if (at < end && (text[at] == ':' || text[at] == '=')) ++at;
        while (at < end && hspace(text[at])) ++at;
        size_t n = end - at;
        bool *flags[] = {&q.has_id, &q.has_name, &q.has_status, &q.has_title, &q.has_description, &q.has_morality, &q.has_reward};
        if (*flags[k] && k != 4u && k != 6u) return DIV_ERR_DUPLICATE;
        if (k == 0u || k == 5u) {
            if (k == 5u) {
                size_t value_end = at;
                if (value_end < end && text[value_end] == '"') {
                    ++value_end;
                    while (value_end < end && text[value_end] != '"') ++value_end;
                    if (value_end == end) return DIV_ERR_INVALID;
                    ++value_end;
                } else {
                    while (value_end < end && !hspace(text[value_end])) ++value_end;
                }
                size_t tail = value_end;
                while (tail < end && hspace(text[tail])) ++tail;
                if (tail < end) {
                    size_t visibility_end;
                    if (!key_match(text + tail, end - tail, "visibility", &visibility_end)) return DIV_ERR_INVALID;
                    tail += visibility_end;
                    while (tail < end && hspace(text[tail])) ++tail;
                    if (tail == end || text[tail++] != '"') return DIV_ERR_INVALID;
                    while (tail < end && text[tail] != '"') ++tail;
                    if (tail == end || ++tail != end) return DIV_ERR_INVALID;
                }
                n = value_end - at;
                if (n >= 2u && text[at] == '"') {
                    if (n == 6u && memcmp(text + at, "\"good\"", 6u) == 0) q.deed_morality = 1;
                    else if (n == 5u && memcmp(text + at, "\"bad\"", 5u) == 0) q.deed_morality = -1;
                    else if ((n == 9u && memcmp(text + at, "\"neutral\"", 9u) == 0) ||
                             (n == 6u && memcmp(text + at, "\"none\"", 6u) == 0)) q.deed_morality = 0;
                    else return DIV_ERR_INVALID;
                    *flags[k] = true;
                    continue;
                }
            }
            bool neg = false;
            size_t off = 0;
            if (k == 5u && n != 0u && (text[at] == '-' || text[at] == '+')) { neg = text[at] == '-'; off = 1u; }
            uint32_t v;
            bool overflow;
            uint32_t limit = k == 0u ? UINT32_MAX : (neg ? (uint32_t)INT32_MAX + 1u : (uint32_t)INT32_MAX);
            if (!decimal(text + at + off, n - off, limit, &v, &overflow)) return overflow ? DIV_ERR_BOUNDS : DIV_ERR_INVALID;
            if (k == 0u) q.quest_id = v;
            else if (neg && v == (uint32_t)INT32_MAX + 1u) q.deed_morality = INT32_MIN;
            else q.deed_morality = neg ? -(int32_t)v : (int32_t)v;
        } else {
            char *dest = k == 1u ? q.name : k == 2u ? q.status : k == 3u ? q.title : k == 4u ? q.description : q.reward;
            size_t cap = k == 2u ? sizeof(q.status) : k == 4u ? sizeof(q.description) : k == 6u ? sizeof(q.reward) : sizeof(q.name);
            if (*flags[k]) {
                size_t cur = strlen(dest);
                if (cur >= cap || n >= cap - cur - 1u) return DIV_ERR_BOUNDS;
                dest[cur] = '\n';
                memcpy(dest + cur + 1u, text + at, n);
                dest[cur + 1u + n] = '\0';
            } else {
                if (n >= cap) return DIV_ERR_BOUNDS;
                memcpy(dest, text + at, n); dest[n] = '\0';
            }
        }
        *flags[k] = true;
    }
    if (!q.has_id) return DIV_ERR_INVALID;
    *out_quest = q;
    return DIV_OK;
}

void div_gsm_free(div_gsm_table_t *table)
{
    if (table == NULL) return;
    free(table->rows);
    memset(table, 0, sizeof(*table));
}

div_status_t div_gsm_parse(const char *csv, size_t len, div_gsm_table_t *out_table)
{
    if (out_table == NULL) return DIV_ERR_INVALID;
    memset(out_table, 0, sizeof(*out_table));
    if (csv == NULL) return DIV_ERR_INVALID;
    if (memchr(csv, '\0', len) != NULL) return DIV_ERR_INVALID;
    size_t pos = 0, capacity = 0;
    div_status_t result = DIV_ERR_INVALID;
    while (pos < len) {
        if (csv[pos] == '\n') { ++pos; continue; }
        if (csv[pos] == '\r' && pos + 1u < len && csv[pos + 1u] == '\n') { pos += 2u; continue; }
        div_gsm_row_t row = {0};
        size_t field = 0;
        bool done = false;
        while (!done) {
            if (field >= 6u) goto fail;
            char value[DIV_MAX_QUEST_LEN];
            size_t n = 0;
            bool quoted = pos < len && csv[pos] == '"';
            bool closed = !quoted;
            if (quoted) ++pos;
            while (pos < len) {
                char c = csv[pos];
                if (quoted) {
                    if (c == '"') {
                        ++pos;
                        if (pos < len && csv[pos] == '"') { c = '"'; ++pos; }
                        else { closed = true; break; }
                    } else ++pos;
                } else {
                    if (c == ',' || c == '\n' || c == '\r') break;
                    if (c == '"') goto fail;
                    ++pos;
                }
                if (n >= sizeof(value) - 1u) { result = DIV_ERR_BOUNDS; goto fail; }
                value[n++] = c;
            }
            if (!closed) goto fail;
            value[n] = '\0';
            bool has_more = pos < len && csv[pos] == ',';
            if (has_more) {
                uint32_t v;
                bool overflow;
                if (!decimal(value, n, UINT32_MAX, &v, &overflow)) goto fail;
                if (field == 0u) row.kind = v;
                if (field == 1u) row.quest_id = v;
            } else {
                if (field < 2u) goto fail;
                memcpy(row.text, value, n + 1u);
            }
            ++field;
            if (pos == len) done = true;
            else if (csv[pos] == ',') ++pos;
            else if (csv[pos] == '\n') { ++pos; done = true; }
            else if (csv[pos] == '\r' && pos + 1u < len && csv[pos + 1u] == '\n') { pos += 2u; done = true; }
            else goto fail;
        }
        if (field < 3u) goto fail;
        if (out_table->count >= DIV_MAX_TEXT_ENTRIES) { result = DIV_ERR_BOUNDS; goto fail; }
        if (out_table->count == capacity) {
            size_t next = capacity == 0u ? 8u : capacity * 2u;
            if (next > DIV_MAX_TEXT_ENTRIES) next = DIV_MAX_TEXT_ENTRIES;
            if (next > SIZE_MAX / sizeof(*out_table->rows)) { result = DIV_ERR_BOUNDS; goto fail; }
            void *p = realloc(out_table->rows, next * sizeof(*out_table->rows));
            if (p == NULL) { result = DIV_ERR_INTERNAL; goto fail; }
            out_table->rows = p; capacity = next;
        }
        out_table->rows[out_table->count++] = row;
    }
    return DIV_OK;
fail:
    div_gsm_free(out_table);
    return result;
}

const char *div_text_fallback(div_lang_code_t lang, const char *localized, const char *en_fallback)
{
    if (lang != DIV_LANG_EN && localized != NULL && localized[0] != '\0') return localized;
    if (en_fallback != NULL && en_fallback[0] != '\0') return en_fallback;
    return localized != NULL ? localized : "";
}
