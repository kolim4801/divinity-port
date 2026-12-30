/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#endif
#include "divinity/formats.h"

#include <errno.h>
#include <ctype.h>
#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
#include <xlocale.h>
#endif

static const uint8_t DIV_CMP_KEY32[32] = {
    0xf3, 0xbf, 0xaa, 0xf3, 0xd2, 0xbe, 0x9d, 0xd2,
    0xfc, 0xf9, 0xb7, 0xe1, 0xfa, 0xb7, 0xeb, 0xfa,
    0xcf, 0xcd, 0xcc, 0xcb, 0x9c, 0x9c, 0xb9, 0xcc,
    0xe7, 0xf6, 0xd7, 0xf0, 0xf9, 0xdd, 0xc6, 0xe8
};

div_status_t div_cmp_decode_name_default(const char *raw_name, size_t raw_len,
                                         char *out_buf, size_t out_cap,
                                         size_t *out_len)
{
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (raw_name == NULL || out_buf == NULL) {
        return DIV_ERR_INVALID;
    }
    if (out_cap <= raw_len) {
        return DIV_ERR_BOUNDS;
    }
    for (size_t k = 0; k < raw_len; ++k) {
        out_buf[k] = (char)((uint8_t)raw_name[k] ^ DIV_CMP_KEY32[k & 31u]);
    }
    out_buf[raw_len] = '\0';
    if (out_len != NULL) {
        *out_len = raw_len;
    }
    return DIV_OK;
}

static bool cmp_name_eq_norm(const char *a, size_t alen, const char *b)
{
    for (size_t i = 0; i < alen; ++i) {
        unsigned char ac = (unsigned char)a[i];
        unsigned char bc = (unsigned char)b[i];
        if (bc == 0) {
            return false;
        }
        if (ac == '\\') {
            ac = '/';
        }
        if (bc == '\\') {
            bc = '/';
        }
        if (tolower(ac) != tolower(bc)) {
            return false;
        }
    }
    return b[alen] == '\0';
}

int32_t div_cmp_find_by_name(const div_cmp_archive_t *archive,
                             const char *target_name)
{
    if (archive == NULL || archive->entries == NULL ||
        target_name == NULL || target_name[0] == '\0') {
        return -1;
    }
    for (uint32_t i = 0; i < archive->count; ++i) {
        const div_cmp_entry_t *e = &archive->entries[i];
        char dec[DIV_MAX_NAME_LEN];
        if (div_cmp_decode_name_default(e->raw_name, e->name_len, dec,
                                        sizeof(dec), NULL) != DIV_OK) {
            continue;
        }
        if (cmp_name_eq_norm(dec, e->name_len, target_name) ||
            cmp_name_eq_norm(e->raw_name, e->name_len, target_name)) {
            return (int32_t)i;
        }
    }
    return -1;
}

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
} byte_reader_t;

typedef struct {
    size_t start;
    size_t end;
} payload_range_t;

static uint16_t read_u16_le(const uint8_t *data)
{
    return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

static uint32_t read_u32_le(const uint8_t *data)
{
    return (uint32_t)read_u16_le(data) | ((uint32_t)read_u16_le(data + 2) << 16);
}

static bool add_overflow(size_t left, size_t right, size_t *result)
{
    if (right > SIZE_MAX - left) {
        return true;
    }
    *result = left + right;
    return false;
}

static bool mul_overflow(size_t left, size_t right, size_t *result)
{
    if (left != 0 && right > SIZE_MAX / left) {
        return true;
    }
    *result = left * right;
    return false;
}

static const uint8_t *take_bytes(byte_reader_t *reader, size_t size)
{
    size_t end;
    if (add_overflow(reader->pos, size, &end) || end > reader->len) {
        return NULL;
    }
    const uint8_t *data = reader->buf + reader->pos;
    reader->pos = end;
    return data;
}

static bool take_u32(byte_reader_t *reader, uint32_t *value)
{
    const uint8_t *data = take_bytes(reader, 4);
    if (data == NULL) {
        return false;
    }
    *value = read_u32_le(data);
    return true;
}

static bool records_fit(const byte_reader_t *reader, uint32_t count,
                        uint32_t max_count, size_t min_size)
{
    size_t needed;
    return count <= max_count && !mul_overflow(count, min_size, &needed) &&
           needed <= reader->len - reader->pos;
}

static void *alloc_records(size_t count, size_t record_size)
{
    size_t bytes;
    if (mul_overflow(count, record_size, &bytes) || bytes == 0) {
        return NULL;
    }
    return calloc(1, bytes);
}

static div_status_t take_name(byte_reader_t *reader, char *out, bool ascii)
{
    uint32_t length;
    if (!take_u32(reader, &length)) {
        return DIV_ERR_BOUNDS;
    }
    if (length == 0 || length >= DIV_MAX_NAME_LEN) {
        return DIV_ERR_INVALID;
    }
    const uint8_t *bytes = take_bytes(reader, length);
    if (bytes == NULL) {
        return DIV_ERR_BOUNDS;
    }
    if (bytes[length - 1] == 0) {
        --length;
    }
    if (length == 0) {
        return DIV_ERR_INVALID;
    }
    for (uint32_t i = 0; i < length; ++i) {
        if (bytes[i] == 0 || (ascii && bytes[i] > 0x7f)) {
            return DIV_ERR_INVALID;
        }
    }
    memcpy(out, bytes, length);
    out[length] = '\0';
    return DIV_OK;
}

div_audio_payload_kind_t div_cmp_detect_format(const uint8_t *data, size_t size)
{
    if (data != NULL && size >= 4) {
        if (memcmp(data, "OggS", 4) == 0) {
            return DIV_PAYLOAD_OGG;
        }
        if (size >= 12 && memcmp(data, "RIFF", 4) == 0 &&
            memcmp(data + 8, "WAVE", 4) == 0) {
            return DIV_PAYLOAD_WAV;
        }
    }
    return DIV_PAYLOAD_UNKNOWN;
}

static div_status_t take_cmp_entry(byte_reader_t *reader, div_cmp_entry_t *entry)
{
    if (!take_u32(reader, &entry->name_len)) {
        return DIV_ERR_BOUNDS;
    }
    if (entry->name_len == 0 || entry->name_len >= DIV_MAX_NAME_LEN) {
        return DIV_ERR_INVALID;
    }

    /* The name terminator and three u32 fields follow the bounded name. */
    const uint8_t *record = take_bytes(reader, (size_t)entry->name_len + 13);
    if (record == NULL) {
        return DIV_ERR_BOUNDS;
    }
    if (record[entry->name_len] != 0) {
        return DIV_ERR_INVALID;
    }
    memcpy(entry->raw_name, record, (size_t)entry->name_len + 1);
    const uint8_t *fields = record + entry->name_len + 1;
    entry->offset = read_u32_le(fields);
    entry->size = read_u32_le(fields + 4);
    entry->reserved = read_u32_le(fields + 8);
    return entry->reserved == 0 && entry->size != 0 ? DIV_OK : DIV_ERR_INVALID;
}

static int compare_ranges(const void *left, const void *right)
{
    const payload_range_t *a = left;
    const payload_range_t *b = right;
    return (a->start > b->start) - (a->start < b->start);
}

static div_status_t validate_cmp_payloads(const uint8_t *buf, div_cmp_archive_t *archive)
{
    if (archive->count == 0) {
        return DIV_OK;
    }
    payload_range_t *ranges = alloc_records(archive->count, sizeof(*ranges));
    if (ranges == NULL) {
        return DIV_ERR_INTERNAL;
    }
    for (uint32_t i = 0; i < archive->count; ++i) {
        div_cmp_entry_t *entry = &archive->entries[i];
        if (entry->offset < archive->data_start ||
            add_overflow(entry->offset, entry->size, &ranges[i].end) ||
            ranges[i].end > archive->file_size) {
            free(ranges);
            return DIV_ERR_BOUNDS;
        }
        ranges[i].start = entry->offset;
        entry->format = div_cmp_detect_format(buf + entry->offset, entry->size);
    }

    qsort(ranges, archive->count, sizeof(*ranges), compare_ranges);
    for (uint32_t i = 1; i < archive->count; ++i) {
        if (ranges[i].start < ranges[i - 1].end) {
            free(ranges);
            return DIV_ERR_DUPLICATE;
        }
    }
    free(ranges);
    return DIV_OK;
}

div_status_t div_cmp_parse(const uint8_t *buf, size_t len,
                           div_cmp_archive_t *out_archive)
{
    if (out_archive == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_archive = (div_cmp_archive_t){0};
    if (buf == NULL) {
        return DIV_ERR_INVALID;
    }
    byte_reader_t reader = {buf, len, 0};
    div_cmp_archive_t archive = {.file_size = len};
    if (!take_u32(&reader, &archive.count) ||
        !records_fit(&reader, archive.count, DIV_MAX_ARCHIVE_ENTRIES, 18)) {
        return DIV_ERR_BOUNDS;
    }
    if (archive.count != 0) {
        archive.entries = alloc_records(archive.count, sizeof(*archive.entries));
        if (archive.entries == NULL) {
            return DIV_ERR_INTERNAL;
        }
    }
    for (uint32_t i = 0; i < archive.count; ++i) {
        div_status_t status = take_cmp_entry(&reader, &archive.entries[i]);
        if (status != DIV_OK) {
            div_cmp_free(&archive);
            return status;
        }
    }
    archive.data_start = (uint32_t)reader.pos;
    div_status_t status = validate_cmp_payloads(buf, &archive);
    if (status != DIV_OK) {
        div_cmp_free(&archive);
        return status;
    }
    *out_archive = archive;
    return DIV_OK;
}

void div_cmp_free(div_cmp_archive_t *archive)
{
    if (archive != NULL) {
        free(archive->entries);
        *archive = (div_cmp_archive_t){0};
    }
}

div_status_t div_cmp_read_entry(const div_cmp_archive_t *archive,
                                const uint8_t *buf, size_t buf_len, uint32_t index,
                                uint8_t *out_buf, size_t out_cap, size_t *out_size)
{
    if (archive == NULL || buf == NULL || out_buf == NULL || out_size == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_size = 0;
    if (index >= archive->count || buf_len < archive->file_size) {
        return DIV_ERR_BOUNDS;
    }
    if (archive->entries == NULL) {
        return DIV_ERR_INVALID;
    }
    const div_cmp_entry_t *entry = &archive->entries[index];
    size_t end;
    if (out_cap < entry->size || add_overflow(entry->offset, entry->size, &end) ||
        end > buf_len) {
        return DIV_ERR_BOUNDS;
    }
    memmove(out_buf, buf + entry->offset, entry->size);
    *out_size = entry->size;
    return DIV_OK;
}

div_status_t div_cmp_read_name(const div_cmp_entry_t *entry,
                               div_cmp_name_decode_fn decode, void *context,
                               char *out_buf, size_t out_cap, size_t *out_size)
{
    if (entry == NULL || out_buf == NULL || out_size == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_size = 0;
    if (entry->name_len == 0 || entry->name_len >= sizeof(entry->raw_name)) {
        return DIV_ERR_INVALID;
    }
    if (decode != NULL) {
        size_t decoded_size = 0;
        div_status_t status = decode(entry->raw_name, entry->name_len, out_buf,
                                     out_cap, &decoded_size, context);
        if (status != DIV_OK) {
            return status;
        }
        if (decoded_size > out_cap) {
            return DIV_ERR_BOUNDS;
        }
        *out_size = decoded_size;
        return DIV_OK;
    }
    if (out_cap < entry->name_len) {
        return DIV_ERR_BOUNDS;
    }
    memmove(out_buf, entry->raw_name, entry->name_len);
    *out_size = entry->name_len;
    return DIV_OK;
}

div_status_t div_music_parse(const uint8_t *buf, size_t len, div_music_table_t *out_table)
{
    if (out_table == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_table = (div_music_table_t){0};
    if (buf == NULL) {
        return DIV_ERR_INVALID;
    }
    byte_reader_t reader = {buf, len, 0};
    div_music_table_t table = {0};
    if (!take_u32(&reader, &table.count) ||
        !records_fit(&reader, table.count, DIV_MAX_ARCHIVE_ENTRIES, 14)) {
        return DIV_ERR_BOUNDS;
    }
    if (table.count != 0) {
        table.entries = alloc_records(table.count, sizeof(*table.entries));
        if (table.entries == NULL) {
            return DIV_ERR_INTERNAL;
        }
    }
    for (uint32_t i = 0; i < table.count; ++i) {
        div_music_entry_t *entry = &table.entries[i];
        div_status_t status = take_name(&reader, entry->cue, true);
        if (status == DIV_OK) {
            status = take_name(&reader, entry->file, true);
        }
        if (status == DIV_OK && !take_u32(&reader, &entry->flag)) {
            status = DIV_ERR_BOUNDS;
        }
        if (status != DIV_OK) {
            div_music_free(&table);
            return status;
        }
    }
    *out_table = table;
    return DIV_OK;
}

void div_music_free(div_music_table_t *table)
{
    if (table != NULL) {
        free(table->entries);
        *table = (div_music_table_t){0};
    }
}

static div_status_t take_preset(byte_reader_t *reader, div_reverb_preset_t *preset,
                                div_reverbs_t *reverbs)
{
    div_status_t status = take_name(reader, preset->name, false);
    if (status != DIV_OK) {
        return status;
    }
    if (!take_u32(reader, &preset->eax_env_id)) {
        return DIV_ERR_BOUNDS;
    }
    for (size_t i = 0; i < 12; ++i) {
        if (!take_u32(reader, &preset->property_words[i])) {
            return DIV_ERR_BOUNDS;
        }
    }
    uint32_t count;
    if (!take_u32(reader, &count) ||
        !records_fit(reader, count, DIV_MAX_REVERB_REGIONS - reverbs->region_count, 5)) {
        return DIV_ERR_BOUNDS;
    }
    preset->region_offset = reverbs->region_count;
    preset->region_count = count;
    for (uint32_t i = 0; i < count; ++i) {
        status = take_name(reader, reverbs->regions[reverbs->region_count], false);
        if (status != DIV_OK) {
            return status;
        }
        ++reverbs->region_count;
    }
    return DIV_OK;
}

div_status_t div_reverbs_parse(const uint8_t *buf, size_t len, div_reverbs_t *out_reverbs)
{
    if (out_reverbs == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_reverbs = (div_reverbs_t){0};
    if (buf == NULL) {
        return DIV_ERR_INVALID;
    }
    byte_reader_t reader = {buf, len, 0};
    div_reverbs_t reverbs = {0};
    if (!take_u32(&reader, &reverbs.preset_count) ||
        !records_fit(&reader, reverbs.preset_count, DIV_MAX_REVERB_PRESETS, 61)) {
        return DIV_ERR_BOUNDS;
    }
    if (reverbs.preset_count != 0) {
        reverbs.presets = alloc_records(reverbs.preset_count, sizeof(*reverbs.presets));
        if (reverbs.presets == NULL) {
            return DIV_ERR_INTERNAL;
        }
        reverbs.regions = alloc_records(DIV_MAX_REVERB_REGIONS, sizeof(*reverbs.regions));
        if (reverbs.regions == NULL) {
            div_reverbs_free(&reverbs);
            return DIV_ERR_INTERNAL;
        }
    }
    for (uint32_t i = 0; i < reverbs.preset_count; ++i) {
        div_status_t status = take_preset(&reader, &reverbs.presets[i], &reverbs);
        if (status != DIV_OK) {
            div_reverbs_free(&reverbs);
            return status;
        }
    }
    if (reader.pos != reader.len) {
        div_reverbs_free(&reverbs);
        return DIV_ERR_INVALID;
    }
    *out_reverbs = reverbs;
    return DIV_OK;
}

void div_reverbs_free(div_reverbs_t *reverbs)
{
    if (reverbs != NULL) {
        free(reverbs->presets);
        free(reverbs->regions);
        *reverbs = (div_reverbs_t){0};
    }
}

typedef struct {
    const char *text;
    size_t len;
    size_t pos;
} text_reader_t;

static void skip_space(text_reader_t *reader)
{
    while (reader->pos < reader->len) {
        char ch = reader->text[reader->pos];
        if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r' &&
            ch != '\v' && ch != '\f') {
            break;
        }
        ++reader->pos;
    }
}

static bool take_literal(text_reader_t *reader, const char *literal, size_t length)
{
    skip_space(reader);
    if (length > reader->len - reader->pos ||
        memcmp(reader->text + reader->pos, literal, length) != 0) {
        return false;
    }
    reader->pos += length;
    return true;
}

static bool is_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

static bool is_name_start(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_';
}

static bool take_region_name(text_reader_t *reader, char *out)
{
    skip_space(reader);
    size_t start = reader->pos;
    if (start == reader->len || !is_name_start(reader->text[start])) {
        return false;
    }
    ++reader->pos;
    while (reader->pos < reader->len) {
        char ch = reader->text[reader->pos];
        if (!is_name_start(ch) && !is_digit(ch)) {
            break;
        }
        ++reader->pos;
    }
    size_t length = reader->pos - start;
    if (length >= DIV_MAX_NAME_LEN) {
        return false;
    }
    memcpy(out, reader->text + start, length);
    out[length] = '\0';
    return true;
}

static bool take_number(text_reader_t *reader, char *token, size_t capacity)
{
    skip_space(reader);
    size_t start = reader->pos;
    while (reader->pos < reader->len) {
        char ch = reader->text[reader->pos];
        if (!is_digit(ch) && ch != '+' && ch != '-' && ch != '.' &&
            ch != 'e' && ch != 'E' && ch != 'x' && ch != 'X' &&
            ch != 'p' && ch != 'P' &&
            !(ch >= 'a' && ch <= 'f') && !(ch >= 'A' && ch <= 'F')) {
            break;
        }
        ++reader->pos;
    }
    size_t length = reader->pos - start;
    if (length == 0 || length >= capacity) {
        return false;
    }
    memcpy(token, reader->text + start, length);
    token[length] = '\0';
    return true;
}

static bool take_region_index(text_reader_t *reader, int32_t *index)
{
    char token[DIV_MAX_NAME_LEN];
    if (!take_number(reader, token, sizeof(token))) {
        return false;
    }
    char *end;
    errno = 0;
    intmax_t value = strtoimax(token, &end, 10);
    if (errno == ERANGE || *end != '\0' || value < INT32_MIN || value > INT32_MAX) {
        return false;
    }
    *index = (int32_t)value;
    return true;
}

static bool take_region_value(text_reader_t *reader, float *value)
{
    char token[DIV_MAX_NAME_LEN];
    if (!take_number(reader, token, sizeof(token))) {
        return false;
    }
    if (isspace((unsigned char)token[0])) {
        return false;
    }

    char *end;
    float parsed;
#ifdef _WIN32
    int prev_mode = _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
    if (prev_mode == -1) {
        return false;
    }
    const char *current_locale = setlocale(LC_NUMERIC, NULL);
    char saved_locale[128];
    if (current_locale == NULL || strlen(current_locale) >= sizeof(saved_locale)) {
        if (prev_mode != -1) {
            _configthreadlocale(prev_mode);
        }
        return false;
    }
    strcpy(saved_locale, current_locale);

    bool locale_set = setlocale(LC_NUMERIC, "C") != NULL;
    bool valid = false;
    if (locale_set) {
        parsed = strtof(token, &end);
        valid = end != token && *end == '\0' && isfinite(parsed);
    }
    bool locale_restored = setlocale(LC_NUMERIC, saved_locale) != NULL;
    if (prev_mode != -1) {
        _configthreadlocale(prev_mode);
    }
    if (!locale_set || !locale_restored || !valid) {
        return false;
    }
#else
    locale_t loc = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (loc == (locale_t)0) {
        return false;
    }
    parsed = strtof_l(token, &end, loc);
    freelocale(loc);
    if (end == token || *end != '\0' || !isfinite(parsed)) {
        return false;
    }
#endif
    *value = parsed;
    return true;
}

static bool take_region(text_reader_t *reader, div_reverb_region_t *region)
{
    if (!take_literal(reader, "object", 6) || !take_literal(reader, "{", 1) ||
        !take_region_name(reader, region->name) || !take_literal(reader, ",", 1) ||
        !take_region_index(reader, &region->index) || !take_literal(reader, ",", 1) ||
        !take_literal(reader, "(", 1)) {
        return false;
    }
    for (size_t i = 0; i < 4; ++i) {
        if ((i != 0 && !take_literal(reader, ",", 1)) ||
            !take_region_value(reader, &region->values[i])) {
            return false;
        }
    }
    return take_literal(reader, ")", 1) && take_literal(reader, "}", 1);
}

div_status_t div_reverb_regions_parse(const char *text, size_t len,
                                      div_reverb_region_list_t *out_list)
{
    if (out_list == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_list = (div_reverb_region_list_t){0};
    if (text == NULL) {
        return DIV_ERR_INVALID;
    }
    text_reader_t reader = {text, len, 0};
    skip_space(&reader);
    if (reader.pos == reader.len) {
        return DIV_OK;
    }

    div_reverb_region_list_t list = {0};
    list.regions = alloc_records(DIV_MAX_REVERB_REGIONS, sizeof(*list.regions));
    if (list.regions == NULL) {
        return DIV_ERR_INTERNAL;
    }
    while (reader.pos < reader.len) {
        if (list.count == DIV_MAX_REVERB_REGIONS) {
            div_reverb_regions_free(&list);
            return DIV_ERR_BOUNDS;
        }
        div_reverb_region_t *region = &list.regions[list.count];
        if (!take_region(&reader, region)) {
            div_reverb_regions_free(&list);
            return DIV_ERR_INVALID;
        }
        for (uint32_t i = 0; i < list.count; ++i) {
            if (strcmp(list.regions[i].name, region->name) == 0) {
                div_reverb_regions_free(&list);
                return DIV_ERR_DUPLICATE;
            }
        }
        ++list.count;
        skip_space(&reader);
    }
    *out_list = list;
    return DIV_OK;
}

void div_reverb_regions_free(div_reverb_region_list_t *list)
{
    if (list != NULL) {
        free(list->regions);
        *list = (div_reverb_region_list_t){0};
    }
}

static div_status_t take_sav_entry(byte_reader_t *reader, div_sav_entry_t *entry)
{
    div_status_t status = take_name(reader, entry->name, false);
    if (status != DIV_OK) {
        return status;
    }
    size_t end;
    if (!take_u32(reader, &entry->offset) || !take_u32(reader, &entry->size) ||
        add_overflow(entry->offset, entry->size, &end) || end > reader->len) {
        return DIV_ERR_BOUNDS;
    }
    return DIV_OK;
}

div_status_t div_bd_sav_parse_header(const uint8_t *buf, size_t len,
                                     div_bd_sav_header_t *out_header)
{
    if (out_header == NULL) {
        return DIV_ERR_INVALID;
    }
    *out_header = (div_bd_sav_header_t){0};
    if (buf == NULL) {
        return DIV_ERR_INVALID;
    }
    byte_reader_t reader = {buf, len, 0};
    div_bd_sav_header_t header = {0};
    if (!take_u32(&reader, &header.entry_count)) {
        return DIV_ERR_BOUNDS;
    }
    if (header.entry_count > 0 && header.entry_count <= DIV_MAX_ARCHIVE_ENTRIES &&
        (uint64_t)header.entry_count <= (len - 4u) / 264u) {
        uint64_t payload_offset = 4u + (uint64_t)header.entry_count * 264u;
        const uint8_t *name = buf + 12;
        const uint8_t *end = memchr(name, '\0', 256);
        bool valid_name = end != NULL && end != name;
        if (read_u32_le(buf + 8) == payload_offset && valid_name) {
            if (len - payload_offset > UINT32_MAX) {
                return DIV_ERR_BOUNDS;
            }
            header.entries = alloc_records(header.entry_count, sizeof(*header.entries));
            if (header.entries == NULL) {
                return DIV_ERR_INTERNAL;
            }
            for (uint32_t i = 0; i < header.entry_count; ++i) {
                const uint8_t *record = buf + 4u + (size_t)i * 264u;
                div_sav_entry_t *entry = &header.entries[i];
                name = record + 8;
                end = memchr(name, '\0', 256);
                if (end == NULL) {
                    div_bd_sav_free(&header);
                    return DIV_ERR_INVALID;
                }
                size_t name_len = (size_t)(end - name);
                if (name_len >= sizeof(entry->name)) {
                    name_len = sizeof(entry->name) - 1;
                }
                memcpy(entry->name, name, name_len);
                entry->name[name_len] = '\0';
                entry->size = read_u32_le(record);
                entry->offset = read_u32_le(record + 4);
                if (entry->offset < payload_offset || entry->offset > len ||
                    entry->size > len - entry->offset) {
                    div_bd_sav_free(&header);
                    return DIV_ERR_BOUNDS;
                }
            }
            header.payload_offset = (uint32_t)payload_offset;
            header.payload_size = (uint32_t)(len - payload_offset);
            header.first_entry_count = header.entry_count;
            *out_header = header;
            return DIV_OK;
        }
    }
    if (!records_fit(&reader, header.entry_count, DIV_MAX_ARCHIVE_ENTRIES, 13)) {
        return DIV_ERR_BOUNDS;
    }
    if (header.entry_count != 0) {
        header.entries = alloc_records(header.entry_count, sizeof(*header.entries));
        if (header.entries == NULL) {
            return DIV_ERR_INTERNAL;
        }
    }
    for (uint32_t i = 0; i < header.entry_count; ++i) {
        div_status_t status = take_sav_entry(&reader, &header.entries[i]);
        if (status != DIV_OK) {
            div_bd_sav_free(&header);
            return status;
        }
    }
    if (len - reader.pos > UINT32_MAX) {
        div_bd_sav_free(&header);
        return DIV_ERR_BOUNDS;
    }
    header.payload_offset = (uint32_t)reader.pos;
    for (uint32_t i = 0; i < header.entry_count; ++i) {
        if (header.entries[i].size != 0 && header.entries[i].offset < header.payload_offset) {
            div_bd_sav_free(&header);
            return DIV_ERR_BOUNDS;
        }
    }
    header.payload_size = (uint32_t)(len - reader.pos);
    /* This framing exposes only the leading count. */
    header.first_entry_count = header.entry_count;
    *out_header = header;
    return DIV_OK;
}

void div_bd_sav_free(div_bd_sav_header_t *header)
{
    if (header != NULL) {
        free(header->entries);
        *header = (div_bd_sav_header_t){0};
    }
}
