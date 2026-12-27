// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(_WIN32) && !defined(_CRT_RAND_S)
#define _CRT_RAND_S
#endif
#include "divinity/render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <wchar.h>
#include <io.h>
#include <fcntl.h>
#include <windows.h>
#include <sddl.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#include <sys/xattr.h>
#elif defined(__APPLE__)
#include <sys/acl.h>
#endif
#endif

#if defined(__APPLE__)
static bool clear_macos_acl(int fd)
{
    acl_t empty = acl_init(0);
    if (!empty) return false;
    bool ok = (acl_set_fd_np(fd, empty, ACL_TYPE_EXTENDED) == 0 || errno == ENOTSUP);
    acl_free(empty);
    return ok;
}
#endif

static void store_be32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value >> 24);
    dst[1] = (uint8_t)(value >> 16);
    dst[2] = (uint8_t)(value >> 8);
    dst[3] = (uint8_t)value;
}

uint64_t div_render_hash_fnv1a64(const uint8_t *data, size_t size)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    if (!data) return hash;
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ data[i]) * UINT64_C(1099511628211);
    }
    return hash;
}

static uint32_t rotr32(uint32_t value, unsigned shift)
{
    return (value >> shift) | (value << (32 - shift));
}

// FIPS 180-4, SHA-256 message schedule, constants and compression.
static void sha256_compress(uint32_t state[8], const uint8_t block[64])
{
    static const uint32_t constants[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
        0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
        0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
        0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t words[64];
    for (size_t i = 0; i < 16; ++i) {
        const uint8_t *p = block + 4 * i;
        words[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                   ((uint32_t)p[2] << 8) | p[3];
    }
    for (size_t i = 16; i < 64; ++i) {
        const uint32_t x = words[i - 15];
        const uint32_t y = words[i - 2];
        const uint32_t sigma0 = rotr32(x, 7) ^ rotr32(x, 18) ^ (x >> 3);
        const uint32_t sigma1 = rotr32(y, 17) ^ rotr32(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + sigma0 + words[i - 7] + sigma1;
    }

    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (size_t i = 0; i < 64; ++i) {
        const uint32_t sigma0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const uint32_t sigma1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const uint32_t choose = (e & f) ^ (~e & g);
        const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t first = h + sigma1 + choose + constants[i] + words[i];
        const uint32_t second = sigma0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + first;
        d = c;
        c = b;
        b = a;
        a = first + second;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

void div_render_hash_sha256(const uint8_t *data, size_t size, div_sha256_t *out_digest)
{
    if (!out_digest || (!data && size != 0)) return;

    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    const uint64_t bit_length = (uint64_t)size * 8;
    while (size >= 64) {
        sha256_compress(state, data);
        data += 64;
        size -= 64;
    }

    uint8_t tail[128] = {0};
    if (size != 0) memcpy(tail, data, size);
    tail[size] = 0x80;
    const size_t padded_size = size < 56 ? 64 : 128;
    store_be32(tail + padded_size - 8, (uint32_t)(bit_length >> 32));
    store_be32(tail + padded_size - 4, (uint32_t)bit_length);
    sha256_compress(state, tail);
    if (padded_size == 128) sha256_compress(state, tail + 64);
    for (size_t i = 0; i < 8; ++i) {
        store_be32(out_digest->bytes + 4 * i, state[i]);
    }
}

// PNG uses the reflected IEEE 802.3 polynomial (0xedb88320).
static uint32_t png_crc32(const uint8_t *data, size_t size)
{
    static const uint32_t nibble_table[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ nibble_table[crc & 15u];
        crc = (crc >> 4) ^ nibble_table[crc & 15u];
    }
    return ~crc;
}

enum {
    PNG_SIGNATURE_BYTES = 8,
    PNG_CHUNK_OVERHEAD = 12,
    PNG_IHDR_BYTES = 13,
    PNG_FIXED_BYTES = PNG_SIGNATURE_BYTES + 3 * PNG_CHUNK_OVERHEAD + PNG_IHDR_BYTES,
    STORED_BLOCK_MAX = 65535,
    STORED_BLOCK_HEADER = 5,
    ZLIB_OVERHEAD = 6,
    ADLER_MODULUS = 65521
};

static uint8_t *finish_chunk(uint8_t *chunk, const char type[4], uint32_t size)
{
    store_be32(chunk, size);
    memcpy(chunk + 4, type, 4);
    store_be32(chunk + 8 + size, png_crc32(chunk + 4, (size_t)size + 4));
    return chunk + PNG_CHUNK_OVERHEAD + size;
}

// RFC 1950/1951 stored blocks over filter-zero RGBA scanlines.
static void write_idat(uint8_t *out, const div_framebuffer_t *fb, size_t row_bytes,
                       size_t remaining)
{
    *out++ = 0x78;
    *out++ = 0x01;
    uint32_t adler_a = 1;
    uint32_t adler_b = 0;
    uint32_t row = 0;
    size_t row_offset = 0;
    while (remaining != 0) {
        const size_t length = remaining < STORED_BLOCK_MAX ? remaining : STORED_BLOCK_MAX;
        remaining -= length;
        const uint16_t complement = (uint16_t)~(uint16_t)length;
        *out++ = remaining == 0 ? 1 : 0;
        *out++ = (uint8_t)length;
        *out++ = (uint8_t)(length >> 8);
        *out++ = (uint8_t)complement;
        *out++ = (uint8_t)(complement >> 8);

        uint8_t *block = out;
        size_t left = length;
        while (left != 0) {
            if (row_offset == 0) {
                *out++ = 0;
                --left;
                ++row_offset;
            }
            const size_t available = row_bytes - (row_offset - 1);
            const size_t count = left < available ? left : available;
            const uint8_t *src = fb->rgba + (size_t)row * fb->stride_bytes + row_offset - 1;
            memcpy(out, src, count);
            out += count;
            left -= count;
            row_offset += count;
            if (count == available) {
                row_offset = 0;
                ++row;
            }
        }

        for (size_t i = 0; i < length; ++i) {
            adler_a += block[i];
            if (adler_a >= ADLER_MODULUS) adler_a -= ADLER_MODULUS;
            adler_b += adler_a;
            if (adler_b >= ADLER_MODULUS) adler_b -= ADLER_MODULUS;
        }
    }
    store_be32(out, (adler_b << 16) | adler_a);
}

div_status_t div_render_encode_png_memory(const div_framebuffer_t *fb, uint8_t *dst,
                                          size_t capacity, size_t *out_size)
{
    if (!out_size) return DIV_ERR_INVALID;
    *out_size = 0;
    if (!fb || !fb->rgba || !fb->width || !fb->height || (!dst && capacity)) {
        return DIV_ERR_INVALID;
    }
    if (fb->width > INT32_MAX || fb->height > INT32_MAX ||
        (uint64_t)fb->width * 4 + 1 > SIZE_MAX) {
        return DIV_ERR_BOUNDS;
    }

    const size_t row_bytes = (size_t)fb->width * 4;
    if (fb->stride_bytes < row_bytes) return DIV_ERR_INVALID;
    if (fb->capacity_bytes < row_bytes ||
        fb->height - 1 > (fb->capacity_bytes - row_bytes) / fb->stride_bytes) {
        return DIV_ERR_BOUNDS;
    }

    const size_t scanline = row_bytes + 1;
    if (fb->height > SIZE_MAX / scanline) return DIV_ERR_BOUNDS;
    const size_t raw_size = scanline * fb->height;
    const size_t blocks = 1 + (raw_size - 1) / STORED_BLOCK_MAX;
    if (raw_size > INT32_MAX - ZLIB_OVERHEAD ||
        blocks > (INT32_MAX - ZLIB_OVERHEAD - raw_size) / STORED_BLOCK_HEADER) {
        return DIV_ERR_BOUNDS;
    }
    const size_t idat_size = ZLIB_OVERHEAD + raw_size + STORED_BLOCK_HEADER * blocks;
    if (idat_size > SIZE_MAX - PNG_FIXED_BYTES) return DIV_ERR_BOUNDS;
    *out_size = PNG_FIXED_BYTES + idat_size;
    if (!dst) return DIV_OK;
    if (capacity < *out_size) return DIV_ERR_BOUNDS;

    static const uint8_t signature[PNG_SIGNATURE_BYTES] = {137, 80, 78, 71, 13, 10, 26, 10};
    memcpy(dst, signature, sizeof(signature));
    uint8_t *chunk = dst + sizeof(signature);
    store_be32(chunk + 8, fb->width);
    store_be32(chunk + 12, fb->height);
    chunk[16] = 8;
    chunk[17] = 6;
    memset(chunk + 18, 0, 3);
    chunk = finish_chunk(chunk, "IHDR", PNG_IHDR_BYTES);

    write_idat(chunk + 8, fb, row_bytes, raw_size);
    chunk = finish_chunk(chunk, "IDAT", (uint32_t)idat_size);
    finish_chunk(chunk, "IEND", 0);
    return DIV_OK;
}

div_status_t div_render_write_png_file(const div_framebuffer_t *fb, const char *path)
{
    if (!path || !*path) return DIV_ERR_INVALID;

#ifdef _WIN32
    const int wide_len = MultiByteToWideChar(CP_ACP, 0, path, -1, NULL, 0);
    if (wide_len <= 0 || (size_t)wide_len > SIZE_MAX / sizeof(wchar_t))
        return DIV_ERR_INTERNAL;
    wchar_t *wide_path = malloc((size_t)wide_len * sizeof(*wide_path));
    // Reserve room for an extended-length Win32 path and its terminator.
    const DWORD full_capacity = 32768;
    wchar_t *full_path = malloc(full_capacity * sizeof(*full_path));
    wchar_t *dest_base = NULL;
    DWORD full_length = 0;
    if (wide_path && full_path &&
        MultiByteToWideChar(CP_ACP, 0, path, -1, wide_path, wide_len)) {
        full_length = GetFullPathNameW(wide_path, full_capacity, full_path, &dest_base);
    }
    free(wide_path);
    if (full_length == 0 || full_length >= full_capacity) {
        free(full_path);
        return DIV_ERR_INTERNAL;
    }
#endif

    size_t size;
    div_status_t status = div_render_encode_png_memory(fb, NULL, 0, &size);
    uint8_t *png = status == DIV_OK ? malloc(size) : NULL;
    if (!png) {
#ifdef _WIN32
        free(full_path);
#endif
        return status == DIV_OK ? DIV_ERR_INTERNAL : status;
    }

    status = div_render_encode_png_memory(fb, png, size, &size);
    if (status != DIV_OK) {
#ifdef _WIN32
        free(full_path);
#endif
        free(png);
        return status;
    }

    // Stage the complete PNG in the destination directory before publishing it.
#ifndef _WIN32
    const size_t path_length = strlen(path);
    size_t directory_length = 0;
    for (size_t i = 0; i < path_length; ++i) {
        if (path[i] == '/') directory_length = i + 1;
    }
    const char *dest_base = path + directory_length;
    const size_t staging_size = directory_length + sizeof(".divpng.XXXXXX");
    char *staging = malloc(staging_size);
    if (!staging) {
        free(png);
        return DIV_ERR_INTERNAL;
    }
    if (directory_length) memcpy(staging, path, directory_length);
    staging[directory_length] = '\0';
    const char *directory = directory_length ? staging : ".";
    int dirfd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const bool can_sync_dir = dirfd >= 0;
#if defined(__linux__) && defined(O_PATH)
    if (dirfd < 0) dirfd = open(directory, O_PATH | O_DIRECTORY | O_CLOEXEC);
#elif defined(__APPLE__) && defined(O_SEARCH)
    if (dirfd < 0) dirfd = open(directory, O_SEARCH | O_DIRECTORY | O_CLOEXEC);
#endif
    if (dirfd < 0) {
        free(staging);
        free(png);
        return DIV_ERR_INTERNAL;
    }
#else
    DWORD attributes = GetFileAttributesW(full_path);
    DWORD attributes_error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
    bool had_existing = attributes != INVALID_FILE_ATTRIBUTES;
    if ((!had_existing && attributes_error != ERROR_FILE_NOT_FOUND &&
         attributes_error != ERROR_PATH_NOT_FOUND) ||
        (had_existing && (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))) {
        free(full_path);
        free(png);
        return had_existing ? DIV_ERR_INVALID : DIV_ERR_INTERNAL;
    }
    if (!dest_base) {
        free(full_path);
        free(png);
        return DIV_ERR_INVALID;
    }
    const size_t directory_length = (size_t)(dest_base - full_path);
    const size_t suffix_capacity = sizeof(L".divpng.ffffffff.ffffffff.fff") / sizeof(wchar_t);
    const size_t staging_size = directory_length + suffix_capacity;
    wchar_t *staging = malloc(staging_size * sizeof(*staging));
    if (!staging) {
        free(full_path);
        free(png);
        return DIV_ERR_INTERNAL;
    }
    wmemcpy(staging, full_path, directory_length);
    size_t base_length = full_length - directory_length;
    while (base_length && (dest_base[base_length - 1] == L'.' ||
                           dest_base[base_length - 1] == L' '))
        --base_length;
#endif
    FILE *file = NULL;
#ifdef _WIN32
    HANDLE stage_h = INVALID_HANDLE_VALUE;
#else
    int stage_dirfd = -1;
#endif
#ifdef _WIN32
    unsigned random_value;
    if (rand_s(&random_value) == 0) {
    for (unsigned attempt = 0; attempt < 256 && !file; ++attempt) {
        int suffix_length = swprintf(staging + directory_length, suffix_capacity,
                                    L".divpng.%08lx.%08x.%03x",
                                    (unsigned long)GetCurrentProcessId(), random_value, attempt);
        if (suffix_length < 0 || (size_t)suffix_length >= suffix_capacity) break;
        if ((size_t)suffix_length == base_length &&
            _wcsnicmp(staging + directory_length, dest_base, base_length) == 0) continue;
        PSECURITY_DESCRIPTOR sd = NULL;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
                "D:P(A;;FA;;;OW)", SDDL_REVISION_1, &sd, NULL)) break;
        SECURITY_ATTRIBUTES sa = {sizeof(sa), sd, FALSE};
        HANDLE handle = CreateFileW(staging, GENERIC_WRITE | DELETE, 0, &sa, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, NULL);
        LocalFree(sd);
        if (handle != INVALID_HANDLE_VALUE) {
            int fd = _open_osfhandle((intptr_t)handle, _O_WRONLY | _O_BINARY);
            if (fd >= 0) {
                file = _fdopen(fd, "wb");
                if (!file) {
                    FILE_DISPOSITION_INFO disposition = {TRUE};
                    const bool delete_on_close = SetFileInformationByHandle(
                        handle, FileDispositionInfo, &disposition, sizeof(disposition)) != 0;
                    _close(fd);
                    if (!delete_on_close) (void)DeleteFileW(staging);
                } else stage_h = handle;
            } else {
                FILE_DISPOSITION_INFO disposition = {TRUE};
                const bool delete_on_close = SetFileInformationByHandle(
                    handle, FileDispositionInfo, &disposition, sizeof(disposition)) != 0;
                CloseHandle(handle);
                if (!delete_on_close) (void)DeleteFileW(staging);
            }
        }
    }
    }
#else
    memcpy(staging + directory_length, ".divpng.XXXXXX", sizeof(".divpng.XXXXXX"));
    if (mkdtemp(staging)) {
        stage_dirfd = openat(dirfd, staging + directory_length,
                             O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        if (stage_dirfd < 0) {
            unlinkat(dirfd, staging + directory_length, AT_REMOVEDIR);
        } else {
        struct stat dir_stat;
        bool private_dir = fstat(stage_dirfd, &dir_stat) == 0 &&
                           dir_stat.st_uid == geteuid() && (dir_stat.st_mode & 077) == 0;
#ifdef __linux__
        if (private_dir && fremovexattr(stage_dirfd, "system.posix_acl_access") != 0 &&
            errno != ENODATA && errno != ENOTSUP) private_dir = false;
#elif defined(__APPLE__)
        if (private_dir && !clear_macos_acl(stage_dirfd)) private_dir = false;
#endif
        if (!private_dir) {
            close(stage_dirfd);
            stage_dirfd = -1;
            unlinkat(dirfd, staging + directory_length, AT_REMOVEDIR);
        } else {
        const int fd = openat(stage_dirfd, "image",
                              O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd >= 0) {
            bool private_file = fchmod(fd, 0600) == 0;
#ifdef __linux__
            if (private_file && fremovexattr(fd, "system.posix_acl_access") != 0 &&
                errno != ENODATA && errno != ENOTSUP) private_file = false;
#elif defined(__APPLE__)
            if (private_file && !clear_macos_acl(fd)) private_file = false;
#endif
            if (private_file) file = fdopen(fd, "wb");
            if (!file) {
                close(fd);
                unlinkat(stage_dirfd, "image", 0);
            }
        }
        if (!file) {
            close(stage_dirfd);
            stage_dirfd = -1;
            unlinkat(dirfd, staging + directory_length, AT_REMOVEDIR);
        }
        }
        }
    }
#endif

    status = DIV_ERR_INTERNAL;
    if (file) {
        const bool written = fwrite(png, 1, size, file) == size;
        const bool flushed = fflush(file) == 0;
        bool published = false;
#ifdef _WIN32
        if (written && flushed) {
            const size_t name_bytes = full_length * sizeof(*full_path);
            const DWORD info_size = (DWORD)(sizeof(FILE_RENAME_INFO) + name_bytes);
            FILE_RENAME_INFO *info = malloc(info_size);
            if (info) {
                info->ReplaceIfExists = had_existing;
                info->RootDirectory = NULL;
                info->FileNameLength = (DWORD)name_bytes;
                memcpy(info->FileName, full_path, name_bytes);
                published = SetFileInformationByHandle(stage_h, FileRenameInfo, info, info_size) != 0;
                free(info);
            }
        }
        bool delete_on_close_failed = false;
        if (!published) {
            FILE_DISPOSITION_INFO disposition = {TRUE};
            delete_on_close_failed = SetFileInformationByHandle(
                stage_h, FileDispositionInfo, &disposition, sizeof(disposition)) == 0;
        }
        (void)fclose(file);
        if (delete_on_close_failed) (void)DeleteFileW(staging);
        if (published) status = DIV_OK;
#else
        const int fd = fileno(file);
        struct stat fd_stat, staging_stat;
        const bool same_stage = fstat(fd, &fd_stat) == 0 &&
            fstatat(stage_dirfd, "image", &staging_stat, AT_SYMLINK_NOFOLLOW) == 0 &&
            fd_stat.st_dev == staging_stat.st_dev && fd_stat.st_ino == staging_stat.st_ino;
        bool replace = false;
        if (written && flushed && same_stage) {
#ifdef __linux__
            published = syscall(SYS_renameat2, stage_dirfd, "image", dirfd, dest_base,
                                RENAME_NOREPLACE) == 0;
            if (!published && (errno == ENOSYS || errno == EINVAL)) {
                published = linkat(stage_dirfd, "image", dirfd, dest_base, 0) == 0;
                if (published) (void)unlinkat(stage_dirfd, "image", 0);
            }
#elif defined(__APPLE__)
            published = renameatx_np(stage_dirfd, "image", dirfd, dest_base,
                                     RENAME_EXCL) == 0;
#else
            published = linkat(stage_dirfd, "image", dirfd, dest_base, 0) == 0;
            if (published) (void)unlinkat(stage_dirfd, "image", 0);
#endif
            if (!published && errno == EEXIST) {
                struct stat existing;
                if (fstatat(dirfd, dest_base, &existing, AT_SYMLINK_NOFOLLOW) != 0 ||
                    !S_ISREG(existing.st_mode) || existing.st_uid != geteuid() ||
                    existing.st_nlink != 1) {
                    status = DIV_ERR_INVALID;
                } else {
                    replace = can_sync_dir && fsync(fd) == 0;
                }
            }
        }
        const bool closed = fclose(file) == 0;
        if (replace && closed) {
            published = renameat(stage_dirfd, "image", dirfd, dest_base) == 0;
        }
        if (published && closed &&
            (!replace || fsync(dirfd) == 0 || errno == EINVAL || errno == EROFS)) {
            status = DIV_OK;
        }
        if (!published && same_stage) (void)unlinkat(stage_dirfd, "image", 0);
#endif
    }
#ifndef _WIN32
    if (stage_dirfd >= 0) {
        close(stage_dirfd);
        unlinkat(dirfd, staging + directory_length, AT_REMOVEDIR);
    }
    close(dirfd);
#else
    free(full_path);
#endif
    free(staging);
    free(png);
    return status;
}
