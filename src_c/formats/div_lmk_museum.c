#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/museum.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

void div_lmk_museum_init_descriptor(div_lmk_museum_descriptor_t *out)
{
    if (out == NULL) return;
    *out = (div_lmk_museum_descriptor_t){
        .campaign_id = DIV_CAMPAIGN_LMK_MUSEUM,
        .save_namespace = DIV_LMK_SAVE_NAMESPACE,
        .isolated_saves = true,
        .read_only_source = true
    };
}

div_status_t div_lmk_museum_format_report(const div_lmk_museum_report_t *r,
                                          char *out_buf, size_t out_cap)
{
    if (r == NULL || out_buf == NULL) return DIV_ERR_INVALID;
    if (out_cap == 0) return DIV_ERR_BOUNDS;
    int n = snprintf(out_buf, out_cap,
                     "LMK Museum dirs=%" PRIu32 " files=%" PRIu32 " pair=%s truncated=%s"
                     " valid/total APACKEDB=%" PRIu32 "/%" PRIu32
                     " APACKEDI=%" PRIu32 "/%" PRIu32 " TGA=%" PRIu32 "/%" PRIu32
                     " WAV=%" PRIu32 "/%" PRIu32 " 000=%" PRIu32 "/%" PRIu32
                     " DIA=%" PRIu32 "/%" PRIu32 " FNT=%" PRIu32 "/%" PRIu32
                     " other=%" PRIu32 "/%" PRIu32,
                     r->dirs_scanned, r->files_scanned, r->has_apacked_pair ? "yes" : "no",
                     r->truncated ? "yes" : "no", r->apackedb.valid, r->apackedb.count,
                     r->apackedi.valid, r->apackedi.count, r->tga.valid, r->tga.count,
                     r->wav.valid, r->wav.count, r->data000.valid, r->data000.count,
                     r->dia.valid, r->dia.count, r->fnt.valid, r->fnt.count,
                     r->other.valid, r->other.count);
    if (n < 0) return DIV_ERR_INTERNAL;
    return (size_t)n < out_cap ? DIV_OK : DIV_ERR_BOUNDS;
}

#ifndef _WIN32
static DIR *open_child(DIR *parent, const char *name)
{
    int fd = openat(dirfd(parent), name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return NULL;
    DIR *child = fdopendir(fd);
    if (child == NULL) close(fd);
    return child;
}

/* Resolve each component separately so a trailing slash cannot hide a link. */
static DIR *open_root(const char *root)
{
    char path[DIV_LMK_MAX_PATH];
    memcpy(path, root, strlen(root) + 1);
    DIR *dir = opendir(root[0] == '/' ? "/" : ".");
    char *state = NULL;
    for (char *part = strtok_r(path, "/", &state); dir != NULL && part != NULL;
         part = strtok_r(NULL, "/", &state)) {
        DIR *next = open_child(dir, part);
        closedir(dir);
        dir = next;
    }
    struct stat st;
    if (dir != NULL && (lstat(root, &st) != 0 || !S_ISDIR(st.st_mode))) {
        closedir(dir);
        return NULL;
    }
    return dir;
}

static bool archive_name(const char *name, const char *ext, const char *stem)
{
    size_t len = strlen(stem);
    return (strncasecmp(name, stem, len) == 0 && (name[len] == '\0' || name[len] == '.'))
        || strcasecmp(ext, stem) == 0;
}

static div_lmk_bucket_stats_t *classify(div_lmk_museum_report_t *r, const char *name)
{
    const char *dot = strrchr(name, '.');
    const char *ext = dot == NULL ? "" : dot + 1;
    if (archive_name(name, ext, "apackedb")) return &r->apackedb;
    if (archive_name(name, ext, "apackedi")) return &r->apackedi;
    if (strcasecmp(ext, "tga") == 0) return &r->tga;
    if (strcasecmp(ext, "wav") == 0) return &r->wav;
    if (strcasecmp(ext, "000") == 0) return &r->data000;
    if (strcasecmp(ext, "dia") == 0) return &r->dia;
    if (strcasecmp(ext, "fnt") == 0) return &r->fnt;
    return &r->other;
}

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool read_at(int fd, uint64_t offset, uint8_t *buf, size_t len)
{
    size_t got = 0;
    while (got < len) {
        off_t pos = (off_t)(offset + got);
        if (pos < 0 || (uint64_t)pos != offset + got) return false;
        ssize_t n = pread(fd, buf + got, len - got, pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        got += (size_t)n;
    }
    return true;
}

static bool read_le16_at(int fd, uint64_t offset, uint16_t *value)
{
    uint8_t buf[2];
    if (!read_at(fd, offset, buf, sizeof(buf))) return false;
    *value = read_le16(buf);
    return true;
}

typedef struct { uint64_t start, end; } tga_area_t;

static int tga_compare_area(const void *a, const void *b)
{
    const tga_area_t *left = a, *right = b;
    return (left->start > right->start) - (left->start < right->start);
}

static bool tga_check_tags(int fd, uint32_t dev_offset, uint16_t tag_count,
                           uint64_t prefix, uint64_t footer_start,
                           const tga_area_t *areas, size_t area_count, uint64_t *data_end)
{
    tga_area_t *tags = tag_count == 0u ? NULL : malloc((size_t)tag_count * sizeof(*tags));
    if (tag_count != 0u && tags == NULL) return false;
    size_t count = 0;
    bool valid = true;
    for (uint32_t i = 0; i < tag_count; ++i) {
        uint8_t entry[10];
        if (!read_at(fd, (uint64_t)dev_offset + 2u + (uint64_t)i * 10u,
                     entry, sizeof(entry))) { valid = false; break; }
        uint32_t offset = read_le32(entry + 2), size = read_le32(entry + 6);
        if (offset == 0u && size == 0u) continue;
        if (offset < prefix || offset > footer_start || size > footer_start - offset) {
            valid = false; break;
        }
        if (offset < *data_end) *data_end = offset;
        if (size == 0u) continue;
        for (size_t j = 0; j < area_count; ++j)
            if (offset < areas[j].end && areas[j].start < (uint64_t)offset + size)
                valid = false;
        if (!valid) break;
        tags[count++] = (tga_area_t){offset, (uint64_t)offset + size};
    }
    if (count > 1u) {
        qsort(tags, count, sizeof(*tags), tga_compare_area);
        for (size_t i = 1; i < count; ++i)
            if (tags[i].start < tags[i - 1u].end) { valid = false; break; }
    }
    free(tags);
    return valid;
}

static bool tga_add_area(tga_area_t *areas, size_t *count, uint64_t start, uint64_t len)
{
    if (len == 0u) return true;
    for (size_t i = 0; i < *count; ++i)
        if (start < areas[i].end && areas[i].start < start + len) return false;
    areas[(*count)++] = (tga_area_t){start, start + len};
    return true;
}

static bool tga_scan_lines_in_bounds(int fd, uint32_t table, unsigned height,
                                     uint64_t start, uint64_t end, uint64_t row_bytes,
                                     const uint64_t *packet_rows, unsigned packet_row_count,
                                     bool top_to_bottom)
{
    if (table == 0u) return true;
    bool seen[4096] = {false};
    uint32_t previous = 0u;
    for (unsigned i = 0; i < height; ++i) {
        uint8_t entry[4];
        if (!read_at(fd, (uint64_t)table + (uint64_t)i * 4u, entry, sizeof(entry))) return false;
        uint32_t offset = read_le32(entry);
        if (offset < start || offset >= end) return false;
        if (i != 0u && (top_to_bottom ? offset <= previous : offset >= previous)) return false;
        previous = offset;
        unsigned row;
        if (packet_rows == NULL) {
            if (((uint64_t)offset - start) % row_bytes != 0u ||
                row_bytes > end - offset) return false;
            row = (unsigned)(((uint64_t)offset - start) / row_bytes);
        } else {
            unsigned lo = 0u, hi = packet_row_count;
            while (lo < hi) {
                unsigned mid = lo + (hi - lo) / 2u;
                if (packet_rows[mid] < offset) lo = mid + 1u;
                else hi = mid;
            }
            if (lo == packet_row_count || packet_rows[lo] != offset) return false;
            row = lo;
        }
        if (row >= height || seen[row]) return false;
        seen[row] = true;
    }
    return true;
}

static bool valid_tga_indices(int fd, uint64_t off, uint64_t count,
                              unsigned bytes_per_index, uint32_t first, uint32_t end)
{
    uint8_t buf[512];
    while (count != 0u) {
        size_t entries = count < sizeof(buf) / bytes_per_index
                       ? (size_t)count : sizeof(buf) / bytes_per_index;
        size_t bytes = entries * bytes_per_index, got = 0;
        while (got < bytes) {
            off_t pos = (off_t)(off + got);
            if (pos < 0 || (uint64_t)pos != off + got) return false;
            ssize_t n = pread(fd, buf + got, bytes - got, pos);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            got += (size_t)n;
        }
        for (size_t i = 0; i < entries; ++i) {
            const uint8_t *p = buf + i * bytes_per_index;
            uint32_t index = bytes_per_index == 1u ? p[0] : read_le16(p);
            if (index < first || index >= end) return false;
        }
        off += bytes;
        count -= entries;
    }
    return true;
}

static bool valid_tga(int fd, const uint8_t h[18], uint64_t size)
{
    unsigned w = h[12] | ((unsigned)h[13] << 8);
    unsigned height = h[14] | ((unsigned)h[15] << 8);
    unsigned type = h[2], bpp = h[16];
    uint8_t alpha_bits = (uint8_t)(h[17] & 0x0fu);
    if ((h[17] & 0xc0u) != 0u) return false;
    if (!(h[1] <= 1 && ((type >= 1 && type <= 3) || (type >= 9 && type <= 11))
        && w > 0 && w <= 4096 && height > 0 && height <= 4096)) return false;
    if ((type == 1u || type == 9u || type == 3u || type == 11u) &&
        bpp != 8u && bpp != 16u) return false;
    if ((type == 2u || type == 10u) &&
        bpp != 15u && bpp != 16u && bpp != 24u && bpp != 32u) return false;
    if (type == 2u || type == 10u) {
        if ((bpp == 24u && alpha_bits != 0u) ||
            (bpp == 32u && alpha_bits != 0u && alpha_bits != 8u) ||
            ((bpp == 15u || bpp == 16u) && alpha_bits != 0u && alpha_bits != 1u)) return false;
    } else if (alpha_bits != 0u &&
               !((type == 3u || type == 11u) && bpp == 16u && alpha_bits == 8u)) {
        return false;
    }
    uint64_t cmap_entries = h[5] | ((unsigned)h[6] << 8);
    uint32_t cmap_first = read_le16(h + 3);
    uint32_t cmap_end = cmap_first + (uint32_t)cmap_entries;
    if ((type == 1u || type == 9u) &&
        (h[1] != 1u || cmap_entries == 0u ||
         (h[7] != 15u && h[7] != 16u && h[7] != 24u && h[7] != 32u))) return false;
    uint64_t cmap_bytes = cmap_entries * ((h[7] + 7u) / 8u);
    uint64_t pixels = (uint64_t)w * height;
    uint64_t bytes_per_px = (bpp + 7u) / 8u;
    uint64_t prefix = 18u + (uint64_t)h[0] + cmap_bytes;
    uint64_t data_end = size;
    uint32_t scan_line_table = 0u;
    bool has_tga2_footer = false;
    if (size >= 44u) {
        uint8_t footer[26];
        size_t got = 0;
        while (got < sizeof(footer)) {
            uint64_t offset = size - sizeof(footer) + got;
            off_t pos = (off_t)offset;
            if (pos < 0 || (uint64_t)pos != offset) return false;
            ssize_t n = pread(fd, footer + got, sizeof(footer) - got, pos);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            got += (size_t)n;
        }
        if (memcmp(footer + 8, "TRUEVISION-XFILE.\0", 18) == 0) {
            has_tga2_footer = true;
            uint64_t footer_start = size - 26u;
            tga_area_t areas[5];
            size_t area_count = 0;
            data_end = footer_start;
            uint32_t ext_offset = read_le32(footer);
            uint32_t dev_offset = read_le32(footer + 4);
            if (ext_offset != 0u) {
                uint16_t ext_size;
                if (ext_offset < prefix || footer_start < 2u ||
                    ext_offset > footer_start - 2u ||
                    !read_le16_at(fd, ext_offset, &ext_size) || ext_size < 495u ||
                    ext_size > footer_start - ext_offset) return false;
                if (!tga_add_area(areas, &area_count, ext_offset, ext_size)) return false;
                uint8_t offsets[12];
                if (!read_at(fd, (uint64_t)ext_offset + 482u, offsets, sizeof(offsets))) return false;
                uint32_t color_corr_offset = read_le32(offsets);
                uint32_t stamp_offset = read_le32(offsets + 4);
                uint32_t scan_line_offset = read_le32(offsets + 8);
                if (color_corr_offset != 0u) {
                    if (color_corr_offset < prefix || color_corr_offset > footer_start ||
                        footer_start - color_corr_offset < 2048u) return false;
                    if (!tga_add_area(areas, &area_count, color_corr_offset, 2048u)) return false;
                    if (color_corr_offset < data_end) data_end = color_corr_offset;
                }
                if (stamp_offset != 0u) {
                    uint8_t stamp[2];
                    if (stamp_offset < prefix || stamp_offset > footer_start ||
                        footer_start - stamp_offset < 2u ||
                        !read_at(fd, stamp_offset, stamp, sizeof(stamp)) ||
                        stamp[0] > 64u || stamp[1] > 64u ||
                        (uint64_t)stamp[0] * stamp[1] * bytes_per_px >
                            footer_start - stamp_offset - 2u) return false;
                    if (!tga_add_area(areas, &area_count, stamp_offset,
                                      2u + (uint64_t)stamp[0] * stamp[1] * bytes_per_px)) return false;
                    if (stamp_offset < data_end) data_end = stamp_offset;
                }
                if (scan_line_offset != 0u) {
                    if (scan_line_offset < prefix || scan_line_offset > footer_start ||
                        (uint64_t)height * 4u > footer_start - scan_line_offset) return false;
                    if (!tga_add_area(areas, &area_count, scan_line_offset, (uint64_t)height * 4u)) return false;
                    if (scan_line_offset < data_end) data_end = scan_line_offset;
                    scan_line_table = scan_line_offset;
                }
                if (ext_offset < data_end) data_end = ext_offset;
            }
            if (dev_offset != 0u) {
                uint16_t tag_count;
                if (dev_offset < prefix || footer_start < 2u ||
                    dev_offset > footer_start - 2u ||
                    !read_le16_at(fd, dev_offset, &tag_count) ||
                    tag_count > (footer_start - dev_offset - 2u) / 10u) return false;
                if (!tga_add_area(areas, &area_count, dev_offset, 2u + (uint64_t)tag_count * 10u)) return false;
                if (!tga_check_tags(fd, dev_offset, tag_count, prefix, footer_start,
                                    areas, area_count, &data_end)) return false;
                if (dev_offset < data_end) data_end = dev_offset;
            }
        }
    }
    if (type >= 9u) {
        if (pixels > UINT64_MAX - 127u) return false;
        uint64_t min_packets = (pixels + 127u) / 128u;
        if (min_packets > UINT64_MAX / (1u + bytes_per_px)) return false;
        uint64_t min_rle_bytes = min_packets * (1u + bytes_per_px);
        if (prefix > data_end || data_end - prefix < min_rle_bytes) return false;
        uint64_t off = prefix, idx = 0;
        uint64_t packet_rows[4096];
        unsigned packet_row_count = 0u;
        while (idx < pixels) {
            if (off >= data_end) return false;
            if (idx % w == 0u) packet_rows[packet_row_count++] = off;
            off_t pos = (off_t)off;
            if (pos < 0 || (uint64_t)pos != off) return false;
            uint8_t packet;
            ssize_t n;
            do {
                n = pread(fd, &packet, 1, pos);
            } while (n < 0 && errno == EINTR);
            if (n != 1) return false;
            ++off;
            uint64_t run = (packet & 0x7fu) + 1u;
            if (run > pixels - idx) return false;
            if (has_tga2_footer && (idx % w) + run > w) return false;
            uint64_t packet_bytes = (packet & 0x80u) ? bytes_per_px : run * bytes_per_px;
            if (packet_bytes > data_end - off) return false;
            if (type == 9u && !valid_tga_indices(fd, off, packet_bytes / bytes_per_px,
                                                 (unsigned)bytes_per_px, cmap_first, cmap_end)) {
                return false;
            }
            off += packet_bytes;
            idx += run;
        }
        return tga_scan_lines_in_bounds(fd, scan_line_table, height, prefix, off, 0u,
                                        packet_rows, packet_row_count, (h[17] & 0x20u) != 0u);
    }
    if (pixels > (UINT64_MAX - prefix) / bytes_per_px ||
        prefix + pixels * bytes_per_px > data_end) return false;
    return tga_scan_lines_in_bounds(fd, scan_line_table, height, prefix,
                                    prefix + pixels * bytes_per_px, w * bytes_per_px,
                                    NULL, 0u, (h[17] & 0x20u) != 0u) &&
           (type != 1u || valid_tga_indices(fd, prefix, pixels, (unsigned)bytes_per_px,
                                            cmap_first, cmap_end));
}

static bool valid_header(int fd, uint64_t size,
                         const div_lmk_museum_report_t *r, const div_lmk_bucket_stats_t *b,
                         uint64_t *index_extent)
{
    if (b == &r->other) return true;
    size_t need = 4;
    if (b == &r->apackedb) need = 8;
    else if (b == &r->apackedi) {
        if (size < 16 || (size % 16 != 0 && (size - 4) % 16 != 0)) return false;
        need = 16;
    } else if (b == &r->tga) need = 18;
    else if (b == &r->wav) need = 12;
    else if (b == &r->fnt) need = 8;
    if (size < need) return false;

    uint8_t h[18];
    size_t got = 0;
    while (got < need) {
        ssize_t n = read(fd, h + got, need - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        got += (size_t)n;
    }
    if (b == &r->apackedb) return size > 8u &&
        (h[0] | h[1] | h[2] | h[3] | h[4] | h[5] | h[6] | h[7]) != 0;
    if (b == &r->apackedi) {
        uint64_t start = size % 16u == 0u ? 0u : 4u;
        uint64_t count = (size - start) / 16u;
        uint64_t extent = 0u;
        if (count == 0u || count > 65536u ||
            (start != 0u && read_le32(h) != count)) return false;
        for (uint64_t i = 0; i < count; ++i) {
            uint8_t record[16];
            if (!read_at(fd, start + i * 16u, record, sizeof(record))) return false;
            uint32_t offset = read_le32(record), length = read_le32(record + 4);
            if (length == 0u || (uint64_t)offset + length > UINT32_MAX) return false;
            if ((uint64_t)offset + length > extent) extent = (uint64_t)offset + length;
        }
        *index_extent = extent;
        return true;
    }
    if (b == &r->tga) return valid_tga(fd, h, size);
    if (b == &r->wav) {
        uint32_t riff_size = (uint32_t)h[4] | ((uint32_t)h[5] << 8)
                           | ((uint32_t)h[6] << 16) | ((uint32_t)h[7] << 24);
        uint64_t riff_end = 8u + (uint64_t)riff_size;
        if (memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0 ||
            riff_size < 4u || riff_end > size) return false;
        bool has_fmt = false, has_data = false, is_pcm = false, is_float = false;
        bool is_alaw_mulaw = false;
        uint64_t data_size = 0u;
        uint16_t sample_block_align = 0u, adpcm_min_size = 0u, ima_min_size = 0u;
        uint64_t off = 12u;
        unsigned chunks = 0;
        while (off < riff_end) {
            if (chunks++ >= 1024u || riff_end - off < 8u) return false;
            uint8_t chunk[8];
            size_t chunk_got = 0;
            while (chunk_got < sizeof(chunk)) {
                off_t pos = (off_t)(off + chunk_got);
                if (pos < 0 || (uint64_t)pos != off + chunk_got) return false;
                ssize_t n = pread(fd, chunk + chunk_got, sizeof(chunk) - chunk_got, pos);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) return false;
                chunk_got += (size_t)n;
            }
            uint32_t chunk_size = (uint32_t)chunk[4] | ((uint32_t)chunk[5] << 8)
                                | ((uint32_t)chunk[6] << 16) | ((uint32_t)chunk[7] << 24);
            uint64_t padded = (uint64_t)chunk_size + (chunk_size & 1u);
            if (off + 8u + padded > riff_end) return false;
            if (memcmp(chunk, "fmt ", 4) == 0) {
                if (has_fmt || chunk_size < 16u) return false;
                uint8_t fmt[40];
                size_t fmt_got = 0;
                while (fmt_got < 16u) {
                    off_t pos = (off_t)(off + 8u + fmt_got);
                    if (pos < 0 || (uint64_t)pos != off + 8u + fmt_got) return false;
                    ssize_t n = pread(fd, fmt + fmt_got, 16u - fmt_got, pos);
                    if (n < 0 && errno == EINTR) continue;
                    if (n <= 0) return false;
                    fmt_got += (size_t)n;
                }
                uint16_t audio_fmt = read_le16(fmt);
                uint16_t channels = read_le16(fmt + 2);
                uint32_t sample_rate = read_le32(fmt + 4);
                uint32_t byte_rate = read_le32(fmt + 8);
                uint16_t block_align = read_le16(fmt + 12);
                uint16_t bits_per_sample = read_le16(fmt + 14);
                if (audio_fmt == 0u || channels < 1u || channels > 8u ||
                    sample_rate < 1000u || sample_rate > 192000u ||
                    byte_rate == 0u || block_align == 0u) return false;
                is_pcm = audio_fmt == 1u;
                is_float = audio_fmt == 3u;
                is_alaw_mulaw = audio_fmt == 6u || audio_fmt == 7u;
                if (audio_fmt == 2u) {
                    adpcm_min_size = (uint16_t)(7u * channels);
                    sample_block_align = block_align;
                    if (chunk_size < 22u || !read_at(fd, off + 24u, fmt + 16, 6u)) return false;
                    uint16_t cb_size = read_le16(fmt + 16);
                    uint16_t samples = read_le16(fmt + 18);
                    uint16_t coefficients = read_le16(fmt + 20);
                    if (cb_size < 32u || chunk_size < 18u + (uint32_t)cb_size ||
                        samples < 2u || coefficients < 7u ||
                        4u + (uint32_t)coefficients * 4u > cb_size ||
                        bits_per_sample != 4u || block_align < 7u * channels ||
                        (uint32_t)samples != 2u + ((uint32_t)block_align - 7u * channels) * 2u / channels ||
                        (((uint32_t)block_align - 7u * channels) * 2u) % channels != 0u) return false;
                }
                if (audio_fmt == 0x0011u) {
                    ima_min_size = (uint16_t)(4u * channels);
                    sample_block_align = block_align;
                    if (chunk_size < 20u || !read_at(fd, off + 24u, fmt + 16, 4u)) return false;
                    uint16_t cb_size = read_le16(fmt + 16);
                    uint16_t samples = read_le16(fmt + 18);
                    if (cb_size < 2u || chunk_size < 18u + (uint32_t)cb_size ||
                        bits_per_sample != 4u || block_align < 4u * channels ||
                        block_align % (4u * channels) != 0u || samples == 0u ||
                        (uint32_t)samples !=
                            ((uint32_t)block_align - 4u * channels) * 2u / channels + 1u)
                        return false;
                }
                if (audio_fmt == 0xfffeu) {
                    static const uint8_t zero_guid[16] = {0};
                    static const uint8_t pcm_guid[16] = {
                        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                        0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
                    };
                    static const uint8_t float_guid[16] = {
                        0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                        0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
                    };
                    if (chunk_size < 40u || !read_at(fd, off + 24u, fmt + 16, 24u)) return false;
                    uint16_t cb_size = read_le16(fmt + 16);
                    uint16_t valid_bits = read_le16(fmt + 18);
                    if (cb_size < 22u || chunk_size < 18u + cb_size ||
                        valid_bits > bits_per_sample ||
                        memcmp(fmt + 24, zero_guid, sizeof(zero_guid)) == 0) return false;
                    is_pcm = memcmp(fmt + 24, pcm_guid, sizeof(pcm_guid)) == 0;
                    is_float = memcmp(fmt + 24, float_guid, sizeof(float_guid)) == 0;
                    if ((is_pcm || is_float) && valid_bits == 0u) return false;
                }
                if (is_pcm &&
                    ((bits_per_sample != 8u && bits_per_sample != 16u &&
                      bits_per_sample != 24u && bits_per_sample != 32u) ||
                     block_align != channels * (bits_per_sample / 8u) ||
                     (uint64_t)byte_rate != (uint64_t)sample_rate * (uint64_t)block_align)) return false;
                if (is_float &&
                    ((bits_per_sample != 32u && bits_per_sample != 64u) ||
                     block_align != channels * (bits_per_sample / 8u) ||
                     (uint64_t)byte_rate != (uint64_t)sample_rate * (uint64_t)block_align)) return false;
                if (is_alaw_mulaw &&
                    (bits_per_sample != 8u || block_align != channels ||
                     (uint64_t)byte_rate != (uint64_t)sample_rate * (uint64_t)block_align)) return false;
                if (is_pcm || is_float || is_alaw_mulaw) sample_block_align = block_align;
                has_fmt = true;
            }
            if (memcmp(chunk, "data", 4) == 0) {
                if (!has_fmt || has_data) return false;
                has_data = true;
                data_size = chunk_size;
            }
            off += 8u + padded;
        }
        if (ima_min_size != 0u && sample_block_align != 0u) {
            uint64_t rem = data_size % sample_block_align;
            if (rem % ima_min_size != 0u) return false;
        }
        return off == riff_end && has_fmt && has_data && data_size > 0u &&
               data_size >= adpcm_min_size && data_size >= ima_min_size &&
               (adpcm_min_size == 0u || data_size % sample_block_align == 0u ||
                data_size % sample_block_align >= adpcm_min_size) &&
               (!(is_pcm || is_float || is_alaw_mulaw) || data_size % sample_block_align == 0u);
    }
    return true;
}

/* False stops the entire traversal once another regular file exceeds the limit. */
static bool scan_dir(DIR *dir, unsigned depth, div_lmk_museum_report_t *r, bool *error,
                     bool *has_pair)
{
    uint64_t archive_size = 0u, index_extent = 0u;
    if (r->dirs_scanned == UINT32_MAX) {
        r->truncated = true;
        return false;
    }
    ++r->dirs_scanned;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (entry == NULL) {
            if (errno != 0) r->truncated = true;
            return true;
        }
        const char *name = entry->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        struct stat st;
        if (fstatat(dirfd(dir), name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;
            r->truncated = true;
            continue;
        }
        if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) continue;
        int fd = openat(dirfd(dir), name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            if (errno == ELOOP || errno == EISDIR) continue;
            if (errno == ENOENT) continue;
            r->truncated = true;
            continue;
        }
        if (fstat(fd, &st) != 0) {
            close(fd);
            r->truncated = true;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            close(fd);
            if (depth >= DIV_LMK_MAX_DEPTH) {
                r->truncated = true;
                continue;
            }
            DIR *child = open_child(dir, name);
            if (child == NULL) {
                if (errno != ENOENT && errno != ELOOP && errno != ENOTDIR)
                    r->truncated = true;
                continue;
            }
            bool more = scan_dir(child, depth + 1, r, error, has_pair);
            closedir(child);
            if (!more) return false;
            continue;
        }
        if (!S_ISREG(st.st_mode)) {
            close(fd);
            continue;
        }
        if (r->files_scanned >= DIV_LMK_MAX_FILES) {
            close(fd);
            r->truncated = true;
            return false;
        }
        ++r->files_scanned;
        div_lmk_bucket_stats_t *b = classify(r, name);
        ++b->count;
        uint64_t size = st.st_size < 0 ? 0 : (uint64_t)st.st_size;
        if (size > UINT64_MAX - b->total_bytes) {
            b->total_bytes = UINT64_MAX;
            r->truncated = true;
        } else {
            b->total_bytes += size;
        }
        if (b == &r->apackedb || b == &r->apackedi || b == &r->tga || b == &r->wav) {
            uint64_t extent = 0u;
            if (valid_header(fd, size, r, b, &extent)) {
                ++b->valid;
                if (b == &r->apackedb && size > archive_size) archive_size = size;
                if (b == &r->apackedi && (index_extent == 0u || extent < index_extent))
                    index_extent = extent;
                if (archive_size != 0u && index_extent != 0u && index_extent <= archive_size)
                    *has_pair = true;
            } else ++b->invalid;
        }
        close(fd);
    }
}
#endif

div_status_t div_lmk_museum_probe(const char *root, div_lmk_museum_report_t *out)
{
    if (out == NULL) return DIV_ERR_INVALID;
    *out = (div_lmk_museum_report_t){0};
    div_lmk_museum_init_descriptor(&out->descriptor);
#ifdef _WIN32
    (void)root;
    return DIV_ERR_UNSUPPORTED;
#else
    if (root == NULL || root[0] == '\0') return DIV_ERR_INVALID;
    size_t len = strnlen(root, sizeof(out->root));
    if (len == sizeof(out->root)) return DIV_ERR_BOUNDS;
    memcpy(out->root, root, len + 1);
    DIR *dir = open_root(out->root);
    if (dir == NULL) return DIV_ERR_INVALID;
    bool error = false;
    scan_dir(dir, 0, out, &error, &out->has_apacked_pair);
    closedir(dir);
    if (error) return DIV_ERR_INTERNAL;
    return div_lmk_museum_format_report(out, out->summary, sizeof(out->summary));
#endif
}
