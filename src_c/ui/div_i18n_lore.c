#define _POSIX_C_SOURCE 200809L
#include "divinity/ui.h"
#include "../setup/div_sha256.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#endif

static bool valid_lang(div_lang_code_t lang)
{
    return lang == DIV_LANG_EN || lang == DIV_LANG_DE;
}

static bool copy_string(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) return false;
    memcpy(dst, src, n + 1u);
    return true;
}

void div_i18n_init(div_i18n_table_t *table, div_lang_code_t lang)
{
    if (table != NULL) {
        memset(table, 0, sizeof(*table));
        table->active_lang = valid_lang(lang) ? lang : DIV_LANG_EN;
    }
}

void div_i18n_set_lang(div_i18n_table_t *table, div_lang_code_t lang)
{
    if (table != NULL && valid_lang(lang)) table->active_lang = lang;
}

div_status_t div_i18n_set(div_i18n_table_t *table, const char *key, div_lang_code_t lang, const char *text)
{
    if (table == NULL || key == NULL || text == NULL || !valid_lang(lang)) return DIV_ERR_INVALID;
    if (strlen(key) >= DIV_I18N_MAX_KEY_LEN || strlen(text) >= DIV_I18N_MAX_TEXT_LEN) return DIV_ERR_BOUNDS;
    if (table->count > DIV_I18N_MAX_ENTRIES) return DIV_ERR_BOUNDS;
    uint32_t i = 0;
    while (i < table->count && strcmp(table->entries[i].key, key) != 0) ++i;
    if (i == table->count) {
        if (i == DIV_I18N_MAX_ENTRIES) return DIV_ERR_BOUNDS;
        memset(&table->entries[i], 0, sizeof(table->entries[i]));
        (void)copy_string(table->entries[i].key, sizeof(table->entries[i].key), key);
        ++table->count;
    }
    div_i18n_entry_t *entry = &table->entries[i];
    if (lang == DIV_LANG_EN) {
        (void)copy_string(entry->en, sizeof(entry->en), text);
        entry->has_en = true;
    } else {
        (void)copy_string(entry->de, sizeof(entry->de), text);
        entry->has_de = true;
    }
    return DIV_OK;
}

const char *div_i18n_get(const div_i18n_table_t *table, const char *key)
{
    if (key == NULL) return NULL;
    if (table == NULL) return key;
    for (uint32_t i = 0; i < table->count && i < DIV_I18N_MAX_ENTRIES; ++i) {
        const div_i18n_entry_t *entry = &table->entries[i];
        if (strcmp(entry->key, key) == 0) {
            const char *local = table->active_lang == DIV_LANG_DE && entry->has_de ? entry->de : NULL;
            const char *en = entry->has_en ? entry->en : NULL;
            const char *value = div_text_fallback(table->active_lang, local, en);
            return value[0] != '\0' ? value : key;
        }
    }
    return key;
}

static void json_space(const char *s, size_t len, size_t *pos)
{
    while (*pos < len && (s[*pos] == ' ' || s[*pos] == '\t' || s[*pos] == '\n' || s[*pos] == '\r')) ++*pos;
}

static bool json_hex4(const char *s, size_t len, size_t *pos, uint32_t *value)
{
    if (len - *pos < 4u) return false;
    *value = 0;
    for (unsigned i = 0; i < 4u; ++i) {
        unsigned char c = (unsigned char)s[(*pos)++];
        unsigned digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10u;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10u;
        else return false;
        *value = (*value << 4) | digit;
    }
    return true;
}

static div_status_t json_string(const char *s, size_t len, size_t *pos, char *out, size_t cap)
{
    size_t n = 0;
    if (*pos >= len || s[(*pos)++] != '"') return DIV_ERR_INVALID;
    while (*pos < len) {
        unsigned char c = (unsigned char)s[(*pos)++];
        if (c == '"') { out[n] = '\0'; return DIV_OK; }
        if (c < 0x20u) return DIV_ERR_INVALID;
        if (c >= 0x80u) {
            unsigned extra = c >= 0xc2u && c <= 0xdfu ? 1u :
                             c >= 0xe0u && c <= 0xefu ? 2u :
                             c >= 0xf0u && c <= 0xf4u ? 3u : 0u;
            if (extra == 0u || len - *pos < extra) return DIV_ERR_INVALID;
            unsigned char first = (unsigned char)s[*pos];
            if ((c == 0xe0u && first < 0xa0u) || (c == 0xedu && first >= 0xa0u) ||
                (c == 0xf0u && first < 0x90u) || (c == 0xf4u && first >= 0x90u)) return DIV_ERR_INVALID;
            for (unsigned j = 0; j < extra; ++j)
                if (((unsigned char)s[*pos + j] & 0xc0u) != 0x80u) return DIV_ERR_INVALID;
            if ((size_t)extra + 1u >= cap - n) return DIV_ERR_BOUNDS;
            out[n++] = (char)c;
            for (unsigned j = 0; j < extra; ++j) out[n++] = s[(*pos)++];
            continue;
        }
        if (c == '\\') {
            if (*pos >= len) return DIV_ERR_INVALID;
            c = (unsigned char)s[(*pos)++];
            if (c == 'u') {
                uint32_t cp;
                if (!json_hex4(s, len, pos, &cp)) return DIV_ERR_INVALID;
                if (cp >= 0xd800u && cp <= 0xdbffu) {
                    uint32_t low;
                    if (len - *pos < 2u || s[*pos] != '\\' || s[*pos + 1u] != 'u') return DIV_ERR_INVALID;
                    *pos += 2u;
                    if (!json_hex4(s, len, pos, &low) || low < 0xdc00u || low > 0xdfffu) return DIV_ERR_INVALID;
                    cp = 0x10000u + ((cp - 0xd800u) << 10) + (low - 0xdc00u);
                } else if (cp >= 0xdc00u && cp <= 0xdfffu) return DIV_ERR_INVALID;
                /* The table stores C strings and cannot represent an embedded NUL. */
                if (cp == 0u) return DIV_ERR_INVALID;
                unsigned bytes = cp < 0x80u ? 1u : cp < 0x800u ? 2u : cp < 0x10000u ? 3u : 4u;
                if (bytes >= cap - n) return DIV_ERR_BOUNDS;
                if (bytes == 1u) out[n++] = (char)cp;
                else {
                    for (unsigned j = bytes; j > 1u; --j)
                        out[n + j - 1u] = (char)(0x80u | ((cp >> (6u * (bytes - j))) & 0x3fu));
                    out[n] = (char)((bytes == 2u ? 0xc0u : bytes == 3u ? 0xe0u : 0xf0u) | (cp >> (6u * (bytes - 1u))));
                    n += bytes;
                }
                continue;
            }
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            else if (c == 'b') c = '\b';
            else if (c == 'f') c = '\f';
            else if (c != '"' && c != '\\' && c != '/') return DIV_ERR_INVALID;
        }
        if (n + 1u >= cap) return DIV_ERR_BOUNDS;
        out[n++] = (char)c;
    }
    return DIV_ERR_INVALID;
}

div_status_t div_i18n_load_json_str(div_i18n_table_t *table, div_lang_code_t lang, const char *json, size_t len, uint32_t *out_loaded)
{
    if (out_loaded != NULL) *out_loaded = 0;
    if (table == NULL || json == NULL || !valid_lang(lang)) return DIV_ERR_INVALID;
    size_t pos = 0;
    uint32_t loaded = 0;
    json_space(json, len, &pos);
    if (pos == len || json[pos++] != '{') return DIV_ERR_INVALID;
    json_space(json, len, &pos);
    if (pos < len && json[pos] == '}') ++pos;
    else for (;;) {
        char key[DIV_I18N_MAX_KEY_LEN], value[DIV_I18N_MAX_TEXT_LEN];
        div_status_t status = json_string(json, len, &pos, key, sizeof(key));
        if (status != DIV_OK) return status;
        json_space(json, len, &pos);
        if (pos == len || json[pos++] != ':') return DIV_ERR_INVALID;
        json_space(json, len, &pos);
        status = json_string(json, len, &pos, value, sizeof(value));
        if (status != DIV_OK) return status;
        status = div_i18n_set(table, key, lang, value);
        if (status != DIV_OK) return status;
        ++loaded;
        if (out_loaded != NULL) *out_loaded = loaded;
        json_space(json, len, &pos);
        if (pos == len) return DIV_ERR_INVALID;
        if (json[pos] == '}') { ++pos; break; }
        if (json[pos++] != ',') return DIV_ERR_INVALID;
        json_space(json, len, &pos);
    }
    json_space(json, len, &pos);
    return pos == len ? DIV_OK : DIV_ERR_INVALID;
}

div_status_t div_i18n_load_cmp_buf(div_i18n_table_t *table, div_lang_code_t lang, const uint8_t *buf, size_t len, uint32_t section, const char *key_prefix, uint32_t *out_loaded)
{
    if (out_loaded != NULL) *out_loaded = 0;
    if (table == NULL || buf == NULL || key_prefix == NULL || !valid_lang(lang)) return DIV_ERR_INVALID;
    div_text_cmp_t parsed = {0};
    div_status_t status = div_text_cmp_parse(buf, len, &parsed);
    if (status != DIV_OK) return status;
    if (section >= parsed.section_count) status = DIV_ERR_BOUNDS;
    else for (uint32_t i = 0; i < parsed.sections[section].count; ++i) {
        char key[DIV_I18N_MAX_KEY_LEN];
        const div_text_entry_t *entry = &parsed.sections[section].entries[i];
        int n = snprintf(key, sizeof(key), "%s%u", key_prefix, (unsigned)entry->id);
        if (n < 0 || (size_t)n >= sizeof(key)) { status = DIV_ERR_BOUNDS; break; }
        status = div_i18n_set(table, key, lang, entry->text);
        if (status != DIV_OK) break;
        if (out_loaded != NULL) ++*out_loaded;
    }
    div_text_cmp_free(&parsed);
    return status;
}

div_status_t div_i18n_load_gsm_buf(div_i18n_table_t *table, div_lang_code_t lang, const char *csv, size_t len, const char *key_prefix, uint32_t *out_loaded)
{
    if (out_loaded != NULL) *out_loaded = 0;
    if (table == NULL || csv == NULL || key_prefix == NULL || !valid_lang(lang)) return DIV_ERR_INVALID;
    div_gsm_table_t parsed = {0};
    div_status_t status = div_gsm_parse(csv, len, &parsed);
    if (status != DIV_OK) return status;
    for (uint32_t i = 0; i < parsed.count; ++i) {
        char key[DIV_I18N_MAX_KEY_LEN];
        int n = snprintf(key, sizeof(key), "%s%u_%u", key_prefix, (unsigned)parsed.rows[i].kind, (unsigned)parsed.rows[i].quest_id);
        if (n < 0 || (size_t)n >= sizeof(key)) { status = DIV_ERR_BOUNDS; break; }
        status = div_i18n_set(table, key, lang, parsed.rows[i].text);
        if (status != DIV_OK) break;
        if (out_loaded != NULL) ++*out_loaded;
    }
    div_gsm_free(&parsed);
    return status;
}

void div_jukebox_init(div_jukebox_t *jb)
{
    if (jb != NULL) { memset(jb, 0, sizeof(*jb)); jb->gain = 1.0f; }
}

div_status_t div_jukebox_get_mastering_profile(div_mastering_mode_t mode, div_mastering_profile_t *out)
{
    if (out == NULL || (mode != DIV_MASTERING_CLASSIC && mode != DIV_MASTERING_REMASTERED)) return DIV_ERR_INVALID;
    *out = (div_mastering_profile_t){ .mode = mode, .limiter_ceiling_db = -0.5f };
    if (mode == DIV_MASTERING_REMASTERED) {
        out->gain_db = 1.5f; out->low_shelf_db = 1.5f; out->high_shelf_db = 1.0f;
        out->limiter_ceiling_db = -1.0f; out->stereo_widening = true;
    }
    return DIV_OK;
}

#ifndef _WIN32
static bool make_path(char *out, size_t cap, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    int written = snprintf(out, cap, "%s%s%s", dir, n != 0u && dir[n - 1u] == '/' ? "" : "/", name);
    return written >= 0 && (size_t)written < cap;
}

static int track_compare(const void *a, const void *b)
{
    const div_ost_track_t *x = a, *y = b;
    const char *xn = strrchr(x->path, '/'), *yn = strrchr(y->path, '/');
    int c = strcmp(xn != NULL ? xn + 1 : x->path, yn != NULL ? yn + 1 : y->path);
    return c != 0 ? c : strcmp(x->path, y->path);
}

static div_status_t scan_tracks(div_jukebox_t *jb, const char *dir_path,
                                const char *collection_name, unsigned depth)
{
    DIR *dir = opendir(dir_path);
    if (dir == NULL) return DIV_ERR_INVALID;
    div_status_t status = DIV_OK;
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) { if (errno != 0) status = DIV_ERR_INTERNAL; break; }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        const char *dot = strrchr(entry->d_name, '.');
        char ext[5] = {0};
        if (dot != NULL && strlen(dot) == 4u) {
            for (size_t i = 0; i < 4u; ++i) ext[i] = (char)tolower((unsigned char)dot[i]);
        }
        bool audio_ext = strcmp(ext, ".mp3") == 0 || strcmp(ext, ".ogg") == 0 ||
                         strcmp(ext, ".wav") == 0;
        char path[DIV_JUKEBOX_PATH_MAX];
        if (!make_path(path, sizeof(path), dir_path, entry->d_name)) {
            if (!audio_ext) continue;
            status = DIV_ERR_BOUNDS;
            break;
        }
        struct stat st;
        if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 4u) {
                status = scan_tracks(jb, path, collection_name, depth + 1u);
                if (status != DIV_OK) break;
            }
            continue;
        }
        if (!audio_ext || !S_ISREG(st.st_mode) || st.st_size < 0) continue;
        size_t title_len = (size_t)(dot - entry->d_name);
        if (title_len >= DIV_JUKEBOX_TITLE_MAX || jb->track_count >= DIV_JUKEBOX_MAX_TRACKS) { status = DIV_ERR_BOUNDS; break; }
        div_ost_track_t *track = &jb->tracks[jb->track_count++];
        memset(track, 0, sizeof(*track));
        memcpy(track->title, entry->d_name, title_len);
        (void)copy_string(track->path, sizeof(track->path), path);
        (void)copy_string(track->collection, sizeof(track->collection), collection_name);
        (void)copy_string(track->ext, sizeof(track->ext), ext + 1);
        track->file_size = (uint64_t)st.st_size;
    }
    if (closedir(dir) != 0 && status == DIV_OK) status = DIV_ERR_INTERNAL;
    return status;
}
#endif

div_status_t div_jukebox_scan_dir(div_jukebox_t *jb, const char *dir_path, const char *collection_name)
{
    if (jb == NULL || dir_path == NULL || collection_name == NULL) return DIV_ERR_INVALID;
#ifdef _WIN32
    return DIV_ERR_UNSUPPORTED;
#else
    if (strlen(collection_name) >= sizeof(jb->tracks[0].collection)) return DIV_ERR_BOUNDS;
    if (jb->track_count > DIV_JUKEBOX_MAX_TRACKS) return DIV_ERR_BOUNDS;
    struct stat st;
    if (lstat(dir_path, &st) != 0 || !S_ISDIR(st.st_mode)) return DIV_ERR_INVALID;
    char selected[DIV_JUKEBOX_PATH_MAX];
    bool had_selection = jb->current_index < jb->track_count;
    if (had_selection && !copy_string(selected, sizeof(selected), jb->tracks[jb->current_index].path)) return DIV_ERR_BOUNDS;
    div_status_t status = scan_tracks(jb, dir_path, collection_name, 0u);
    qsort(jb->tracks, jb->track_count, sizeof(jb->tracks[0]), track_compare);
    if (had_selection) for (uint32_t i = 0; i < jb->track_count; ++i) {
        if (strcmp(jb->tracks[i].path, selected) == 0) { jb->current_index = i; break; }
    }
    return status;
#endif
}

div_status_t div_jukebox_select(div_jukebox_t *jb, uint32_t index)
{
    if (jb == NULL || jb->track_count == 0u || index >= jb->track_count || jb->track_count > DIV_JUKEBOX_MAX_TRACKS) return DIV_ERR_INVALID;
    jb->current_index = index;
    return DIV_OK;
}

div_status_t div_jukebox_next(div_jukebox_t *jb)
{
    if (jb == NULL || jb->track_count == 0u || jb->track_count > DIV_JUKEBOX_MAX_TRACKS) return DIV_ERR_INVALID;
    jb->current_index = jb->current_index >= jb->track_count - 1u ? 0u : jb->current_index + 1u;
    return DIV_OK;
}

div_status_t div_jukebox_prev(div_jukebox_t *jb)
{
    if (jb == NULL || jb->track_count == 0u || jb->track_count > DIV_JUKEBOX_MAX_TRACKS) return DIV_ERR_INVALID;
    jb->current_index = jb->current_index == 0u || jb->current_index >= jb->track_count ? jb->track_count - 1u : jb->current_index - 1u;
    return DIV_OK;
}

void div_jukebox_set_mute(div_jukebox_t *jb, bool muted) { if (jb != NULL) jb->muted = muted; }
void div_jukebox_set_gain(div_jukebox_t *jb, float gain)
{
    if (jb != NULL) jb->gain = isnan(gain) ? 1.0f : gain < 0.0f ? 0.0f : gain > 2.0f ? 2.0f : gain;
}
void div_jukebox_set_mastering(div_jukebox_t *jb, div_mastering_mode_t mode)
{
    if (jb != NULL && (mode == DIV_MASTERING_CLASSIC || mode == DIV_MASTERING_REMASTERED)) jb->mastering = mode;
}
float div_jukebox_effective_gain(const div_jukebox_t *jb) { return jb == NULL || jb->muted ? 0.0f : jb->gain; }
const div_ost_track_t *div_jukebox_current(const div_jukebox_t *jb)
{
    return jb != NULL && jb->track_count <= DIV_JUKEBOX_MAX_TRACKS && jb->current_index < jb->track_count ? &jb->tracks[jb->current_index] : NULL;
}

static bool pdf_space(uint8_t c)
{
    return c == 0u || c == 9u || c == 10u || c == 12u || c == 13u || c == 32u;
}

static bool pdf_delimiter(uint8_t c)
{
    return pdf_space(c) || strchr("()<>[]{}/%", (int)c) != NULL;
}

static bool pdf_token(const uint8_t *buf, size_t len, size_t *pos, const char *token)
{
    size_t n = strlen(token);
    return *pos <= len && len - *pos >= n && memcmp(buf + *pos, token, n) == 0 &&
           (*pos + n == len || pdf_delimiter(buf[*pos + n]));
}


typedef struct { size_t start, end; } pdf_span_t;
typedef struct { uint32_t object, generation; } pdf_ref_t;

/* Return the next lexical token, treating strings and comments as opaque. */
static bool pdf_next(const uint8_t *buf, size_t len, size_t *pos, pdf_span_t *tok)
{
    while (*pos < len) {
        if (pdf_space(buf[*pos])) { ++*pos; continue; }
        if (buf[*pos] != '%') break;
        while (*pos < len && buf[*pos] != '\r' && buf[*pos] != '\n') ++*pos;
    }
    if (*pos == len) return false;
    tok->start = *pos;
    uint8_t c = buf[(*pos)++];
    if (c == '(') {
        size_t depth = 1u;
        while (*pos < len && depth != 0u) {
            c = buf[(*pos)++];
            if (c == '\\' && *pos < len) ++*pos;
            else if (c == '(') ++depth;
            else if (c == ')') --depth;
        }
        if (depth != 0u) return false;
    } else if (c == '<' && *pos < len && buf[*pos] != '<') {
        while (*pos < len && buf[*pos] != '>') ++*pos;
        if (*pos == len) return false;
        ++*pos;
    } else if ((c == '<' || c == '>') && *pos < len && buf[*pos] == c) {
        ++*pos;
    } else if (c == '/') {
        while (*pos < len && !pdf_delimiter(buf[*pos])) ++*pos;
    } else if (!pdf_delimiter(c)) {
        while (*pos < len && !pdf_delimiter(buf[*pos])) ++*pos;
    }
    tok->end = *pos;
    return true;
}

static bool pdf_is(const uint8_t *buf, pdf_span_t tok, const char *text)
{
    if (text[0] == '/' && tok.start < tok.end && buf[tok.start] == '/') {
        size_t i = tok.start, j = 0u;
        while (i < tok.end && text[j] != 0) {
            unsigned c = buf[i++];
            if (c == '#' && tok.end - i >= 2u) {
                unsigned a = buf[i], b = buf[i + 1u];
                unsigned hi = a >= '0' && a <= '9' ? a - '0' :
                              a >= 'A' && a <= 'F' ? a - 'A' + 10u :
                              a >= 'a' && a <= 'f' ? a - 'a' + 10u : 16u;
                unsigned lo = b >= '0' && b <= '9' ? b - '0' :
                              b >= 'A' && b <= 'F' ? b - 'A' + 10u :
                              b >= 'a' && b <= 'f' ? b - 'a' + 10u : 16u;
                if (hi < 16u && lo < 16u) { c = hi * 16u + lo; i += 2u; }
            }
            if (c != (unsigned char)text[j++]) return false;
        }
        return i == tok.end && text[j] == 0;
    }
    size_t n = strlen(text);
    return tok.end - tok.start == n && memcmp(buf + tok.start, text, n) == 0;
}

static bool pdf_uint(const uint8_t *buf, pdf_span_t tok, uint32_t *value)
{
    uint32_t n = 0;
    if (tok.start == tok.end) return false;
    for (size_t i = tok.start; i < tok.end; ++i) {
        if (buf[i] < '0' || buf[i] > '9') return false;
        unsigned digit = (unsigned)(buf[i] - '0');
        if (n > (UINT32_MAX - digit) / 10u) return false;
        n = n * 10u + digit;
    }
    *value = n;
    return true;
}

static bool pdf_count(const uint8_t *buf, pdf_span_t tok, uint32_t *count)
{
    if (tok.start < tok.end && buf[tok.start] == '+') ++tok.start;
    return pdf_uint(buf, tok, count);
}

static bool pdf_size(const uint8_t *buf, pdf_span_t tok, size_t *value)
{
    size_t n = 0u;
    if (tok.start == tok.end) return false;
    for (size_t i = tok.start; i < tok.end; ++i) {
        if (buf[i] < '0' || buf[i] > '9') return false;
        unsigned digit = (unsigned)(buf[i] - '0');
        if (n > (SIZE_MAX - digit) / 10u) return false;
        n = n * 10u + digit;
    }
    *value = n;
    return true;
}

static bool pdf_ref(const uint8_t *buf, size_t len, size_t *pos, pdf_ref_t *ref)
{
    pdf_span_t a, b, r;
    return pdf_next(buf, len, pos, &a) && pdf_uint(buf, a, &ref->object) &&
           pdf_next(buf, len, pos, &b) && pdf_uint(buf, b, &ref->generation) &&
           pdf_next(buf, len, pos, &r) && pdf_is(buf, r, "R");
}

typedef struct {
    bool catalog, pages_type, page_type, xref_type, objstm_type, root_present, pages_present, count_present;
    bool prev_present, xref_stream_present, kids_present, parent_present, count_indirect, kids_indirect;
    pdf_ref_t root, pages, parent, count_ref, kids_ref;
    uint32_t count;
    size_t prev, kids;
} pdf_dict_t;

static bool pdf_dict_entry_end(const uint8_t *buf, size_t len, size_t pos)
{
    pdf_span_t next;
    return pdf_next(buf, len, &pos, &next) &&
           (buf[next.start] == '/' || pdf_is(buf, next, ">>"));
}

/* Read only entries in this dictionary, excluding nested dictionaries and arrays. */
static bool pdf_dict(const uint8_t *buf, size_t len, size_t *pos, pdf_dict_t *dict)
{
    pdf_span_t t, v;
    size_t depth = 1u, arrays = 0u;
    memset(dict, 0, sizeof(*dict));
    if (!pdf_next(buf, len, pos, &t) || !pdf_is(buf, t, "<<")) return false;
    while (pdf_next(buf, len, pos, &t)) {
        if (pdf_is(buf, t, "<<")) { ++depth; continue; }
        if (pdf_is(buf, t, ">>")) { if (--depth == 0u) return arrays == 0u; continue; }
        if (pdf_is(buf, t, "[")) { ++arrays; continue; }
        if (pdf_is(buf, t, "]")) { if (arrays == 0u) return false; --arrays; continue; }
        if (depth != 1u || arrays != 0u) continue;
        if (pdf_is(buf, t, "/Type")) {
            if (!pdf_next(buf, len, pos, &v)) return false;
            dict->catalog = pdf_is(buf, v, "/Catalog");
            dict->pages_type = pdf_is(buf, v, "/Pages");
            dict->page_type = pdf_is(buf, v, "/Page");
            dict->xref_type = pdf_is(buf, v, "/XRef");
            dict->objstm_type = pdf_is(buf, v, "/ObjStm");
        } else if (pdf_is(buf, t, "/Root")) {
            dict->root_present = pdf_ref(buf, len, pos, &dict->root);
            if (!dict->root_present) return false;
        } else if (pdf_is(buf, t, "/Pages")) {
            dict->pages_present = pdf_ref(buf, len, pos, &dict->pages);
            if (!dict->pages_present) return false;
        } else if (pdf_is(buf, t, "/Parent")) {
            if (dict->parent_present || !pdf_ref(buf, len, pos, &dict->parent) ||
                !pdf_dict_entry_end(buf, len, *pos)) return false;
            dict->parent_present = true;
        } else if (pdf_is(buf, t, "/Count")) {
            if (dict->count_present) return false;
            size_t value_pos = *pos;
            dict->count_indirect = pdf_ref(buf, len, &value_pos, &dict->count_ref);
            if (dict->count_indirect) {
                *pos = value_pos;
            } else {
                if (!pdf_next(buf, len, pos, &v) || !pdf_count(buf, v, &dict->count)) return false;
            }
            if (!pdf_dict_entry_end(buf, len, *pos)) return false;
            dict->count_present = true;
        } else if (pdf_is(buf, t, "/Kids")) {
            if (dict->kids_present) return false;
            size_t value_pos = *pos;
            if (!pdf_next(buf, len, pos, &v)) return false;
            dict->kids_indirect = !pdf_is(buf, v, "[");
            if (dict->kids_indirect) {
                *pos = value_pos;
                if (!pdf_ref(buf, len, pos, &dict->kids_ref) ||
                    !pdf_dict_entry_end(buf, len, *pos)) return false;
            } else {
                dict->kids = *pos;
                ++arrays;
            }
            dict->kids_present = true;
        } else if (pdf_is(buf, t, "/Prev")) {
            dict->prev_present = pdf_next(buf, len, pos, &v) && pdf_size(buf, v, &dict->prev);
            if (!dict->prev_present) return false;
        } else if (pdf_is(buf, t, "/XRefStm")) {
            dict->xref_stream_present = true;
            if (!pdf_next(buf, len, pos, &v)) return false;
        } else if (buf[t.start] == '/') {
            size_t value_pos = *pos;
            if (!pdf_next(buf, len, pos, &v)) return false;
            if (pdf_is(buf, v, "<<") || pdf_is(buf, v, "[")) *pos = value_pos;
        }
    }
    return false;
}

static bool pdf_object_header(const uint8_t *buf, size_t len, size_t *pos, pdf_ref_t *ref)
{
    pdf_span_t t;
    return *pos < len && buf[*pos] >= '0' && buf[*pos] <= '9' &&
           pdf_next(buf, len, pos, &t) && pdf_uint(buf, t, &ref->object) &&
           pdf_next(buf, len, pos, &t) && pdf_uint(buf, t, &ref->generation) &&
           pdf_next(buf, len, pos, &t) && pdf_is(buf, t, "obj");
}

static bool pdf_object_dict(const uint8_t *buf, size_t len, size_t pos, pdf_dict_t *dict)
{
    pdf_span_t t;
    if (!pdf_dict(buf, len, &pos, dict) || !pdf_next(buf, len, &pos, &t)) return false;
    if (pdf_is(buf, t, "endobj")) return true;
    if (!pdf_is(buf, t, "stream")) return false;
    while (pos < len) {
        if (pdf_space(buf[pos - 1u]) && pdf_token(buf, len, &pos, "endstream")) {
            pos += sizeof("endstream") - 1u;
            return pdf_next(buf, len, &pos, &t) && pdf_is(buf, t, "endobj");
        }
        ++pos;
    }
    return false;
}

typedef struct {
    uint32_t object, generation;
    size_t offset, rev;
    bool in_use;
} pdf_xref_entry_t;

typedef struct {
    pdf_xref_entry_t *entries;
    size_t count, capacity;
} pdf_xref_table_t;

enum { PDF_XREF_MAX_ENTRIES = 262144 };

static int pdf_xref_compare(const void *left, const void *right)
{
    const pdf_xref_entry_t *a = left, *b = right;
    if (a->object != b->object) return a->object < b->object ? -1 : 1;
    return (a->rev > b->rev) - (a->rev < b->rev);
}

static div_status_t pdf_xref_build(const uint8_t *buf, size_t len, size_t offset,
                                  pdf_xref_table_t *table, pdf_ref_t *root, bool *complete)
{
    bool root_found = false;
    size_t visited[64], visited_count = 0u;
    *complete = false;
    for (;;) {
        if (offset >= len || visited_count == 64u) return DIV_OK;
        for (size_t i = 0u; i < visited_count; ++i)
            if (visited[i] == offset) return DIV_OK;
        visited[visited_count++] = offset;
        size_t pos = offset;
        pdf_span_t t;
        pdf_dict_t trailer;
        if (!pdf_token(buf, len, &pos, "xref")) {
            pdf_ref_t ref;
            if (pdf_object_header(buf, len, &pos, &ref) &&
                pdf_dict(buf, len, &pos, &trailer) && trailer.xref_type &&
                pdf_next(buf, len, &pos, &t) && pdf_is(buf, t, "stream"))
                return DIV_ERR_UNSUPPORTED;
            return DIV_OK;
        }
        pos += 4u;
        for (;;) {
            uint32_t first, count;
            if (!pdf_next(buf, len, &pos, &t)) return DIV_OK;
            if (pdf_is(buf, t, "trailer")) break;
            if (!pdf_uint(buf, t, &first) || !pdf_next(buf, len, &pos, &t) ||
                !pdf_uint(buf, t, &count) || (count != 0u && first > UINT32_MAX - (count - 1u)) ||
                count > PDF_XREF_MAX_ENTRIES - table->count) return DIV_OK;
            size_t needed = table->count + count;
            if (needed > table->capacity) {
                size_t capacity = table->capacity == 0u ? 64u : table->capacity;
                while (capacity < needed) capacity *= 2u;
                pdf_xref_entry_t *entries = realloc(table->entries, capacity * sizeof(*entries));
                if (entries == NULL) return DIV_ERR_INTERNAL;
                table->entries = entries;
                table->capacity = capacity;
            }
            for (uint32_t i = 0; i < count; ++i) {
                size_t entry_offset;
                uint32_t generation;
                if (!pdf_next(buf, len, &pos, &t) || !pdf_size(buf, t, &entry_offset) ||
                    !pdf_next(buf, len, &pos, &t) || !pdf_uint(buf, t, &generation) ||
                    !pdf_next(buf, len, &pos, &t) ||
                    (!pdf_is(buf, t, "n") && !pdf_is(buf, t, "f"))) return DIV_OK;
                table->entries[table->count++] = (pdf_xref_entry_t){
                    .object = first + i, .generation = generation, .offset = entry_offset,
                    .rev = visited_count - 1u, .in_use = pdf_is(buf, t, "n")
                };
            }
        }
        if (!pdf_dict(buf, len, &pos, &trailer)) return DIV_OK;
        if (trailer.xref_stream_present) return DIV_ERR_UNSUPPORTED;
        if (!root_found && trailer.root_present) { *root = trailer.root; root_found = true; }
        if (!trailer.prev_present) break;
        offset = trailer.prev;
    }
    if (!root_found || table->count == 0u) return DIV_OK;
    qsort(table->entries, table->count, sizeof(*table->entries), pdf_xref_compare);
    /* Revision zero is newest. Keep its entry even when it marks the object free. */
    size_t unique = 0u;
    for (size_t i = 0u; i < table->count;) {
        pdf_xref_entry_t newest = table->entries[i++];
        while (i < table->count && table->entries[i].object == newest.object) {
            if (table->entries[i].rev == table->entries[i - 1u].rev) return DIV_OK;
            ++i;
        }
        table->entries[unique++] = newest;
    }
    table->count = unique;
    *complete = true;
    return DIV_OK;
}

static const pdf_xref_entry_t *pdf_xref_find(const pdf_xref_table_t *table, pdf_ref_t wanted)
{
    size_t first = 0u, last = table->count;
    while (first < last) {
        size_t mid = first + (last - first) / 2u;
        const pdf_xref_entry_t *entry = &table->entries[mid];
        if (entry->object < wanted.object) first = mid + 1u;
        else if (entry->object > wanted.object) last = mid;
        else return entry->in_use && entry->generation == wanted.generation ? entry : NULL;
    }
    return NULL;
}

static bool pdf_object_start(const uint8_t *buf, size_t len, const pdf_xref_entry_t *entry,
                             size_t *pos)
{
    if (entry == NULL) return false;
    *pos = entry->offset;
    pdf_ref_t actual;
    return pdf_object_header(buf, len, pos, &actual) &&
           actual.object == entry->object && actual.generation == entry->generation;
}

static div_status_t pdf_indirect_value(const uint8_t *buf, size_t len, const pdf_xref_table_t *xref,
                                       pdf_ref_t wanted, size_t *pos, pdf_span_t *token, bool *found)
{
    *found = pdf_object_start(buf, len, pdf_xref_find(xref, wanted), pos) &&
             pdf_next(buf, len, pos, token);
    if (*found && pdf_is(buf, *token, "<<")) {
        pdf_dict_t dict;
        if (pdf_object_dict(buf, len, token->start, &dict) && dict.objstm_type)
            return DIV_ERR_UNSUPPORTED;
    }
    return DIV_OK;
}

static div_status_t pdf_page_tree(const uint8_t *buf, size_t len, const pdf_xref_table_t *xref,
                                  pdf_ref_t wanted, const pdf_ref_t *parent, bool *visited,
                                  size_t depth, uint32_t *count, bool *valid)
{
    *valid = false;
    if (depth == 64u) return DIV_OK;
    const pdf_xref_entry_t *entry = pdf_xref_find(xref, wanted);
    if (entry == NULL) return DIV_OK;
    size_t index = (size_t)(entry - xref->entries);
    if (visited[index]) return DIV_OK;
    visited[index] = true;

    pdf_dict_t dict;
    size_t pos;
    if (!pdf_object_start(buf, len, entry, &pos) || !pdf_object_dict(buf, len, pos, &dict)) return DIV_OK;
    if (dict.objstm_type) return DIV_ERR_UNSUPPORTED;
    if (parent == NULL) {
        if (dict.parent_present) return DIV_OK;
    } else if (!dict.parent_present || dict.parent.object != parent->object ||
               dict.parent.generation != parent->generation) return DIV_OK;
    if (dict.page_type && parent != NULL) {
        *count = 1u;
        *valid = true;
        return DIV_OK;
    }
    if (!dict.pages_type || !dict.kids_present || !dict.count_present) return DIV_OK;
    uint32_t declared_count = dict.count;
    pdf_span_t token;
    bool found;
    div_status_t status;
    if (dict.count_indirect) {
        status = pdf_indirect_value(buf, len, xref, dict.count_ref, &pos, &token, &found);
        if (status != DIV_OK) return status;
        if (!found || !pdf_count(buf, token, &declared_count) ||
            !pdf_next(buf, len, &pos, &token) || !pdf_is(buf, token, "endobj")) return DIV_OK;
    }
    pos = dict.kids;
    if (dict.kids_indirect) {
        status = pdf_indirect_value(buf, len, xref, dict.kids_ref, &pos, &token, &found);
        if (status != DIV_OK) return status;
        if (!found || !pdf_is(buf, token, "[")) return DIV_OK;
    }
    uint32_t total = 0u;
    for (;;) {
        size_t start = pos;
        if (!pdf_next(buf, len, &pos, &token)) return DIV_OK;
        if (pdf_is(buf, token, "]")) break;
        pos = start;
        pdf_ref_t child;
        if (!pdf_ref(buf, len, &pos, &child)) return DIV_OK;
        uint32_t child_count = 0u;
        bool child_valid;
        status = pdf_page_tree(buf, len, xref, child, &wanted, visited, depth + 1u,
                               &child_count, &child_valid);
        if (status != DIV_OK) return status;
        if (!child_valid || child_count > UINT32_MAX - total) return DIV_OK;
        total += child_count;
    }
    if (dict.kids_indirect) {
        if (!pdf_next(buf, len, &pos, &token) || !pdf_is(buf, token, "endobj")) return DIV_OK;
    } else if (!pdf_dict_entry_end(buf, len, pos)) return DIV_OK;
    if (total != declared_count) return DIV_OK;
    *count = total;
    *valid = true;
    return DIV_OK;
}

div_status_t div_lore_validate_pdf_bytes(const uint8_t *buf, size_t len, bool *out_valid, char out_version[16], uint32_t *out_pages)
{
    if (out_valid != NULL) *out_valid = false;
    if (out_version != NULL) out_version[0] = '\0';
    if (out_pages != NULL) *out_pages = 0;
    if (buf == NULL || out_valid == NULL || out_version == NULL || out_pages == NULL) return DIV_ERR_INVALID;
    if (len < 8u || memcmp(buf, "%PDF-", 5u) != 0 || buf[5] < '0' || buf[5] > '9' || buf[6] != '.' || buf[7] < '0' || buf[7] > '9') return DIV_OK;
    out_version[0] = (char)buf[5]; out_version[1] = '.'; out_version[2] = (char)buf[7]; out_version[3] = '\0';
    size_t tail = len;
    while (tail > 0u && pdf_space(buf[tail - 1u])) --tail;
    if (tail < 5u || memcmp(buf + tail - 5u, "%%EOF", 5u) != 0) return DIV_OK;
    size_t marker = tail - 5u;
    while (marker > 0u && pdf_space(buf[marker - 1u])) --marker;
    size_t number_end = marker;
    while (marker > 0u && buf[marker - 1u] >= '0' && buf[marker - 1u] <= '9') --marker;
    size_t number_start = marker;
    while (marker > 0u && pdf_space(buf[marker - 1u])) --marker;
    if (marker < 9u || memcmp(buf + marker - 9u, "startxref", 9u) != 0 ||
        (marker > 9u && !pdf_delimiter(buf[marker - 10u]))) return DIV_OK;
    size_t offset = 0u;
    if (number_start == number_end) return DIV_OK;
    for (size_t i = number_start; i < number_end; ++i) {
        unsigned digit = (unsigned)(buf[i] - '0');
        if (offset > (SIZE_MAX - digit) / 10u) return DIV_OK;
        offset = offset * 10u + digit;
    }
    if (offset >= len || number_start == marker) return DIV_OK;
    pdf_xref_table_t xref = {0};
    pdf_dict_t catalog;
    pdf_ref_t root = {0};
    bool complete, valid;
    size_t pos;
    uint32_t page_count = 0u;
    bool *visited = NULL;
    div_status_t status = pdf_xref_build(buf, len, offset, &xref, &root, &complete);
    if (status != DIV_OK || !complete) goto cleanup;
    if (!pdf_object_start(buf, len, pdf_xref_find(&xref, root), &pos) ||
        !pdf_object_dict(buf, len, pos, &catalog)) goto cleanup;
    if (catalog.objstm_type) {
        status = DIV_ERR_UNSUPPORTED;
        goto cleanup;
    }
    if (!catalog.catalog || !catalog.pages_present) goto cleanup;
    visited = calloc(xref.count, sizeof(*visited));
    if (visited == NULL) {
        status = DIV_ERR_INTERNAL;
        goto cleanup;
    }
    status = pdf_page_tree(buf, len, &xref, catalog.pages, NULL, visited, 0u,
                           &page_count, &valid);
    if (status == DIV_OK && valid) { *out_valid = true; *out_pages = page_count; }

cleanup:
    free(visited);
    free(xref.entries);
    return status;
}

div_status_t div_lore_probe_pdf_file(const char *path, const char *title, bool compute_sha256, div_lore_doc_t *out_doc)
{
    if (path == NULL || title == NULL || out_doc == NULL) return DIV_ERR_INVALID;
    memset(out_doc, 0, sizeof(*out_doc));
    const char *name = strrchr(path, '/');
#ifdef _WIN32
    const char *backslash = strrchr(path, '\\');
    if (backslash != NULL && (name == NULL || backslash > name)) name = backslash;
#endif
    name = name != NULL ? name + 1 : path;
    if (!copy_string(out_doc->path, sizeof(out_doc->path), path) || !copy_string(out_doc->title, sizeof(out_doc->title), title) || !copy_string(out_doc->filename, sizeof(out_doc->filename), name)) return DIV_ERR_BOUNDS;
    FILE *file = fopen(path, "rb");
    if (file == NULL) return DIV_ERR_INVALID;
    out_doc->exists = true;
    if (fseek(file, 0, SEEK_END) != 0) { (void)fclose(file); return DIV_ERR_INTERNAL; }
    long size = ftell(file);
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) { (void)fclose(file); return DIV_ERR_INTERNAL; }
    out_doc->file_size = (uint64_t)size;
    const size_t cap = 16u * 1024u * 1024u;
    if ((uint64_t)size > (uint64_t)cap) { (void)fclose(file); return DIV_ERR_BOUNDS; }
    size_t amount = (uint64_t)size < (uint64_t)cap ? (size_t)size : cap;
    uint8_t *data = malloc(amount != 0u ? amount : 1u);
    if (data == NULL) { (void)fclose(file); return DIV_ERR_INTERNAL; }
    size_t got = fread(data, 1, amount, file);
    bool failed = got != amount || ferror(file) != 0;
    if (fclose(file) != 0) failed = true;
    if (failed) { free(data); return DIV_ERR_INTERNAL; }
    div_status_t status = div_lore_validate_pdf_bytes(data, got, &out_doc->valid_pdf, out_doc->pdf_version, &out_doc->page_count);
    if (status == DIV_OK && compute_sha256) {
        div_sha256_bytes(data, got, &out_doc->sha256);
        out_doc->has_sha256 = true;
    }
    free(data);
    return status;
}

#ifndef _WIN32
static int lore_compare(const void *a, const void *b)
{
    return strcmp(((const div_lore_doc_t *)a)->path, ((const div_lore_doc_t *)b)->path);
}

static div_status_t lore_probe_dir(const char *dir, bool hash, div_lore_index_t *index)
{
    static const char *const names[] = { "DD_TheProphecy.pdf", "Novella_BeyondDivinity.pdf" };
    static const char *const titles[] = { "The Prophecy", "Beyond Divinity" };
    for (size_t i = 0; i < 2u; ++i) {
        char path[DIV_LORE_PATH_MAX];
        if (!make_path(path, sizeof(path), dir, names[i])) return DIV_ERR_BOUNDS;
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (index->count >= DIV_LORE_MAX_DOCS) return DIV_ERR_BOUNDS;
        div_lore_doc_t *doc = &index->docs[index->count];
        div_status_t status = div_lore_probe_pdf_file(path, titles[i], hash, doc);
        if (status == DIV_ERR_UNSUPPORTED) {
            doc->valid_pdf = false;
        } else if (status != DIV_OK) {
            return status;
        }
        ++index->count;
    }
    return DIV_OK;
}
#endif

div_status_t div_lore_scan_extras(const char *extras_dir, bool compute_sha256, div_lore_index_t *out_index)
{
    if (extras_dir == NULL || out_index == NULL) return DIV_ERR_INVALID;
    memset(out_index, 0, sizeof(*out_index));
#ifdef _WIN32
    (void)compute_sha256;
    return DIV_ERR_UNSUPPORTED;
#else
    DIR *dir = opendir(extras_dir);
    if (dir == NULL) return DIV_ERR_INVALID;
    div_status_t status = lore_probe_dir(extras_dir, compute_sha256, out_index);
    struct dirent *entry;
    while (status == DIV_OK) {
        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) { if (errno != 0) status = DIV_ERR_INTERNAL; break; }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char path[DIV_LORE_PATH_MAX];
        if (!make_path(path, sizeof(path), extras_dir, entry->d_name)) { status = DIV_ERR_BOUNDS; break; }
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) status = lore_probe_dir(path, compute_sha256, out_index);
    }
    if (closedir(dir) != 0 && status == DIV_OK) status = DIV_ERR_INTERNAL;
    qsort(out_index->docs, out_index->count, sizeof(out_index->docs[0]), lore_compare);
    return status;
#endif
}
