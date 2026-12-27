#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#ifdef __linux__
#define _DEFAULT_SOURCE 1
#endif
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#define DIV_VFS_INTERNAL
#include "divinity/setup.h"
#include "div_sha256.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#define make_dir(p) _mkdir(p)
#define remove_dir(p) _rmdir(p)
#define process_id() GetCurrentProcessId()
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/file.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#endif
#include <unistd.h>
#define make_dir(p) mkdir(p, 0755)
#define process_id() getpid()
#endif

#define CAP DIV_VFS_MAX_PATH
#define MANIFEST_LIMIT (16u * 1024u * 1024u)

#ifndef _WIN32
static mode_t detect_umask(int probe_dir_fd)
{
#ifdef __linux__
    FILE *status = fopen("/proc/self/status", "r");
    if (status) {
        char line[256];
        unsigned int mask;
        while (fgets(line, sizeof line, status)) {
            if (sscanf(line, "Umask: %o", &mask) == 1 && mask <= 0777) {
                fclose(status);
                return (mode_t)mask;
            }
        }
        fclose(status);
    }
#endif
    char name[sizeof ".div-umask-probe-999"] = ".div-umask-probe";
    for (unsigned int suffix = 0; suffix < 1000; ++suffix) {
        if (suffix) snprintf(name, sizeof name, ".div-umask-probe-%u", suffix);
        if (mkdirat(probe_dir_fd, name, 0777)) {
            if (errno == EEXIST) continue;
            break;
        }
        struct stat probe_st;
        int rc = fstatat(probe_dir_fd, name, &probe_st, AT_SYMLINK_NOFOLLOW);
        unlinkat(probe_dir_fd, name, AT_REMOVEDIR);
        if (!rc) return 0777 & ~(probe_st.st_mode & 0777);
        break;
    }
    return 0022;
}
#endif

static int folded_compare(const char *a, const char *b)
{
    for (;;) {
        unsigned char x = (unsigned char)*a++, y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y || !x) return (int)x - (int)y;
    }
}

static int compare_names(const void *a, const void *b)
{
    return folded_compare(*(const char *const *)a, *(const char *const *)b);
}

void div_manifest_free(div_manifest_t *manifest)
{
    if (!manifest) return;
    free(manifest->entries);
    *manifest = (div_manifest_t){0};
}

static const char *skip_space(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    return p;
}

static int32_t parse_line(const char *p, const char *end, div_manifest_entry_t *entry)
{
    if (end - p < 65 || (p[64] != ' ' && p[64] != '\t')) return DIV_ERR_INVALID;
    char hex[65] = {0};
    memcpy(hex, p, 64);
    if (div_sha256_from_hex(hex, &entry->sha256)) return DIV_ERR_INVALID;
    p = skip_space(p + 64, end);
    if (p == end || *p < '0' || *p > '9') return DIV_ERR_INVALID;
    uint64_t size = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        unsigned digit = (unsigned)(*p++ - '0');
        if (size > (UINT64_MAX - digit) / 10) return DIV_ERR_BOUNDS;
        size = size * 10 + digit;
    }
    entry->size = size;
    if (p == end || (*p != ' ' && *p != '\t')) return DIV_ERR_INVALID;
    p = skip_space(p, end);
    return div_path_normalize(p, (size_t)(end - p), entry->relpath, false);
}

int32_t div_manifest_parse_string(const char *text, div_manifest_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    *out = (div_manifest_t){0};
    if (!text) return DIV_ERR_INVALID;
    size_t capacity = 0;
    int32_t rc = DIV_OK;
    while (*text) {
        const char *end = text + strcspn(text, "\r\n");
        const char *p = skip_space(text, end);
        text = end + strspn(end, "\r\n");
        if (p == end || *p == '#') continue;
        if (out->count == capacity) {
            if (capacity > SIZE_MAX / sizeof *out->entries / 2) {
                rc = DIV_ERR_BOUNDS;
                break;
            }
            capacity = capacity ? capacity * 2 : 16;
            void *entries = realloc(out->entries, capacity * sizeof *out->entries);
            if (!entries) {
                rc = DIV_ERR_INTERNAL;
                break;
            }
            out->entries = entries;
        }
        rc = parse_line(p, end, &out->entries[out->count]);
        if (rc) break;
        ++out->count;
    }
    if (!rc && out->count > 1) {
        const char **names = malloc(out->count * sizeof *names);
        if (!names) rc = DIV_ERR_INTERNAL;
        else {
            for (size_t i = 0; i < out->count; ++i) names[i] = out->entries[i].relpath;
            qsort(names, out->count, sizeof *names, compare_names);
            for (size_t i = 1; i < out->count; ++i)
                if (!folded_compare(names[i - 1], names[i])) {
                    rc = DIV_ERR_DUPLICATE;
                    break;
                }
            free(names);
        }
    }
    if (rc) div_manifest_free(out);
    return rc;
}

int32_t div_manifest_parse_file(const char *path, div_manifest_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    *out = (div_manifest_t){0};
    if (div_fs_kind(path) != DIV_FS_FILE) return DIV_ERR_INVALID;
    FILE *fp = fopen(path, "rb");
    if (!fp) return DIV_ERR_INVALID;
    int32_t rc = DIV_ERR_INVALID;
    char *text = NULL;
    if (!fseek(fp, 0, SEEK_END)) {
        long len = ftell(fp);
        if (len > (long)MANIFEST_LIMIT) rc = DIV_ERR_BOUNDS;
        else if (len >= 0 && !fseek(fp, 0, SEEK_SET)) {
            text = malloc((size_t)len + 1);
            if (!text) rc = DIV_ERR_INTERNAL;
            else if (fread(text, 1, (size_t)len, fp) == (size_t)len &&
                     fgetc(fp) == EOF && !ferror(fp) && !memchr(text, 0, (size_t)len)) {
                text[len] = 0;
                rc = DIV_OK;
            }
        }
    }
    if (fclose(fp)) rc = DIV_ERR_INVALID;
    if (!rc) rc = div_manifest_parse_string(text, out);
    free(text);
    return rc;
}

static int32_t directory_path(const char *path, char *out)
{
    if (!path || !*path) return DIV_ERR_INVALID;
    size_t n = strlen(path);
    if (n >= CAP) return DIV_ERR_BOUNDS;
    strcpy(out, path);
#ifdef _WIN32
    for (size_t i = 0; i < n; ++i)
        if (out[i] == '\\') out[i] = '/';
#endif
    while (n > 1 && out[n - 1] == '/') {
#ifdef _WIN32
        if (n == 3 && out[1] == ':') break;
#endif
        out[--n] = 0;
    }
    return DIV_OK;
}

static void parent_path(char *path)
{
    char *last = strrchr(path, '/');
    if (!last) strcpy(path, ".");
    else if (last == path) path[1] = 0;
#ifdef _WIN32
    else if (last == path + 2 && path[1] == ':') last[1] = 0;
#endif
    else *last = 0;
}

int32_t div_setup_preflight_space(const char *target_dir, uint64_t required_bytes)
{
    char path[CAP];
    int32_t rc = directory_path(target_dir, path);
    if (rc) return rc;
    while (div_fs_kind(path) == DIV_FS_MISSING) {
        char prev[CAP];
        strcpy(prev, path);
        parent_path(path);
        if (!strcmp(path, prev)) return DIV_ERR_INVALID;
        if (!strcmp(path, ".")) break;
    }
    if (div_fs_kind(path) != DIV_FS_DIR) return DIV_ERR_INVALID;
#ifdef _WIN32
    ULARGE_INTEGER available;
    if (!GetDiskFreeSpaceExA(path, &available, NULL, NULL)) return DIV_ERR_INVALID;
    return available.QuadPart < required_bytes ? DIV_ERR_BOUNDS : DIV_OK;
#else
    struct statvfs fs;
    if (statvfs(path, &fs) || !fs.f_frsize) return DIV_ERR_INVALID;
    if (fs.f_bavail > UINT64_MAX / fs.f_frsize) return DIV_OK;
    return (uint64_t)fs.f_bavail * fs.f_frsize < required_bytes ? DIV_ERR_BOUNDS : DIV_OK;
#endif
}

static bool suffix(const char *path, const char *ending)
{
    size_t n = strlen(path), m = strlen(ending);
    return n >= m && !folded_compare(path + n - m, ending);
}

#ifdef _WIN32
static int32_t check_file(const char *path, const div_manifest_entry_t *entry)
{
    if (div_fs_kind(path) != DIV_FS_FILE) return DIV_ERR_INVALID;
    div_sha256_t hash;
    uint64_t size;
    int32_t rc = div_sha256_file(path, &hash, &size);
    if (rc) return rc;
    if (size != entry->size || memcmp(hash.bytes, entry->sha256.bytes, sizeof hash.bytes))
        return DIV_ERR_CHECKSUM;
    return DIV_OK;
}
#endif

typedef enum { ALL, PARTIAL, EXTRAS } verify_mode_t;

#ifndef _WIN32
static int32_t check_source(const char *root, const div_manifest_entry_t *entry, bool *missing);
#endif

static int32_t verify(const char *source, const char *manifest_path, verify_mode_t mode,
                      div_manifest_t *manifest, char *root, div_setup_report_t *report)
{
    int32_t rc = div_manifest_parse_file(manifest_path, manifest);
    if (rc) return rc;
    if (!manifest->count) return DIV_ERR_INVALID;
    rc = div_path_canonical(source, root);
    if (rc) return rc;
    if (div_fs_kind(root) != DIV_FS_DIR) return DIV_ERR_INVALID;
    bool exe = false, bin = false;
    for (size_t i = 0; i < manifest->count; ++i) {
        exe |= suffix(manifest->entries[i].relpath, ".exe");
        bin |= suffix(manifest->entries[i].relpath, "-1.bin");
    }
    int32_t result = DIV_OK;
    for (size_t i = 0; i < manifest->count; ++i) {
        const div_manifest_entry_t *entry = &manifest->entries[i];
        ++report->checked;
#ifdef _WIN32
        char path[CAP];
        rc = div_path_find(root, entry->relpath, path);
        if (rc) return rc;
        bool missing = !*path;
#else
        bool missing = false;
        rc = check_source(root, entry, &missing);
#endif
        if (missing) {
            ++report->missing;
            bool pair = exe && bin && (suffix(entry->relpath, ".exe") ||
                                       suffix(entry->relpath, "-1.bin"));
            if (mode == ALL || (mode == PARTIAL && pair)) result = DIV_ERR_INVALID;
            else ++report->skipped;
            continue;
        }
#ifndef _WIN32
        /* check_source has already hashed the opened descriptor. */
#else
        rc = check_file(path, entry);
#endif
        if (rc == DIV_ERR_CHECKSUM) {
            ++report->mismatched;
            if (!result) result = rc;
        } else if (rc) return rc;
        else {
            if (entry->size > UINT64_MAX - report->total_bytes) return DIV_ERR_BOUNDS;
            report->total_bytes += entry->size;
            ++report->valid;
        }
    }
    return result;
}

static int32_t finish(div_manifest_t *manifest, div_setup_report_t *report,
                      div_setup_report_t *out, int32_t rc, const char *operation)
{
    div_manifest_free(manifest);
    if (out) {
        snprintf(report->message, sizeof report->message, "%s %s (status=%d)",
                 operation, rc ? "failed" : "complete", (int)rc);
        *out = *report;
    }
    return rc;
}

static int32_t verify_only(const char *source, const char *path, verify_mode_t mode,
                           div_setup_report_t *out)
{
    div_manifest_t manifest = {0};
    div_setup_report_t report = {0};
    char root[CAP];
    int32_t rc = verify(source, path, mode, &manifest, root, &report);
    return finish(&manifest, &report, out, rc, "verification");
}

int32_t div_setup_verify_manifest(const char *source, const char *path, bool require_all,
                                  div_setup_report_t *out)
{
    return verify_only(source, path, require_all ? ALL : PARTIAL, out);
}

int32_t div_setup_verify_optional_extras(const char *source, const char *path,
                                         div_setup_report_t *out)
{
    return verify_only(source, path, EXTRAS, out);
}

typedef struct {
    char (*paths)[CAP];
    size_t count, capacity;
} created_dirs_t;

static int32_t reserve_dir(created_dirs_t *dirs)
{
    if (!dirs || dirs->count < dirs->capacity) return DIV_OK;
    if (dirs->capacity > SIZE_MAX / sizeof *dirs->paths / 2) return DIV_ERR_BOUNDS;
    size_t capacity = dirs->capacity ? dirs->capacity * 2 : 16;
    void *paths = realloc(dirs->paths, capacity * sizeof *dirs->paths);
    if (!paths) return DIV_ERR_INTERNAL;
    dirs->paths = paths;
    dirs->capacity = capacity;
    return DIV_OK;
}

// Inspect each prefix before creating or descending into a directory.
static int32_t directories(char *path, bool create, created_dirs_t *created)
{
    char *start = path;
#ifdef _WIN32
    for (char *p = path; *p; ++p) if (*p == '\\') *p = '/';
    if (path[0] && path[1] == ':') {
        if (path[2] != '/') return DIV_ERR_INVALID;
        start += 3;
    } else if (path[0] == '/' && path[1] == '/') {
        char *server_end = strchr(path + 2, '/');
        if (!server_end || server_end == path + 2 || !server_end[1]) return DIV_ERR_INVALID;
        char *share_end = strchr(server_end + 1, '/');
        if (share_end == server_end + 1) return DIV_ERR_INVALID;
        if (!share_end) return div_fs_kind(path) == DIV_FS_DIR ? DIV_OK : DIV_ERR_INVALID;
        start = share_end + 1;
    }
#endif
    while (*start) {
        if (*start == '/') {
            ++start;
            continue;
        }
        char *end = strchr(start, '/');
        if (end) *end = 0;
        bool invalid = !strcmp(start, "..");
#ifdef _WIN32
        size_t len = strlen(start);
        if (strchr(start, ':') || start[len - 1] == ' ' ||
            (start[len - 1] == '.' && strcmp(start, "."))) invalid = true;
#endif
        div_fs_kind_t kind = div_fs_kind(path);
        if (!invalid && create && kind == DIV_FS_MISSING) {
            int32_t rc = reserve_dir(created);
            if (rc) { if (end) *end = '/'; return rc; }
            if (!make_dir(path)) {
                if (created) strcpy(created->paths[created->count++], path);
                kind = div_fs_kind(path);
            }
        }
        if (end) *end = '/';
        if (invalid || (kind != DIV_FS_DIR && (create || kind != DIV_FS_MISSING)))
            return DIV_ERR_INVALID;
        if (!end) break;
        start = end + 1;
    }
    return DIV_OK;
}

#ifdef _WIN32
static int32_t tree_action(char *path);

static int32_t visit_tree(const char *name, void *context)
{
    char path[CAP];
    int32_t rc = div_path_join(context, name, path);
    return rc ? rc : tree_action(path);
}

static int32_t tree_action(char *path)
{
    HANDLE h = CreateFileA(path, DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    BY_HANDLE_FILE_INFORMATION info;
    int32_t rc = DIV_OK;
    if (!GetFileInformationByHandle(h, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) rc = DIV_ERR_INVALID;
    if (!rc && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        rc = div_fs_list(path, visit_tree, path);
    if (!rc && (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
        FILE_BASIC_INFO basic;
        if (!GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof basic))
            rc = DIV_ERR_INTERNAL;
        else {
            basic.FileAttributes &= ~FILE_ATTRIBUTE_READONLY;
            if (!basic.FileAttributes) basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
            if (!SetFileInformationByHandle(h, FileBasicInfo, &basic, sizeof basic))
                rc = DIV_ERR_INTERNAL;
        }
    }
    if (!rc) {
        FILE_DISPOSITION_INFO disposition = { .DeleteFile = TRUE };
        if (!SetFileInformationByHandle(h, FileDispositionInfo, &disposition,
                                        sizeof disposition)) rc = DIV_ERR_INTERNAL;
    }
    if (!CloseHandle(h) && !rc) rc = DIV_ERR_INTERNAL;
    return rc;
}
#else
#define DIR_FLAGS (O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)

static bool matches_fd(int parent_fd, const char *name, int fd)
{
    struct stat cur, open_st;
    return fd >= 0 &&
           !fstat(fd, &open_st) &&
           !fstatat(parent_fd, name, &cur, AT_SYMLINK_NOFOLLOW) &&
           cur.st_dev == open_st.st_dev &&
           cur.st_ino == open_st.st_ino;
}

static int open_directory(const char *path)
{
    char relative[CAP];
    strcpy(relative, path);
    int fd = open(*path == '/' ? "/" : ".", DIR_FLAGS);
    for (char *part = relative; fd >= 0 && *part;) {
        part += strspn(part, "/");
        if (!*part) break;
        char *next = strchr(part, '/');
        if (next) *next++ = 0;
        int child = openat(fd, part, DIR_FLAGS);
        close(fd);
        fd = child;
        if (!next) break;
        part = next;
    }
    return fd;
}

static int32_t visit_tree(int parent, const char *name);

static int32_t remove_tree(int parent, const char *name, const struct stat *before)
{
    int fd = openat(parent, name, DIR_FLAGS);
    if (fd < 0) return DIV_ERR_INVALID;
    DIR *dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return DIV_ERR_INTERNAL;
    }
    struct stat opened, current;
    int32_t rc = DIV_OK;
    if (fstat(fd, &opened) || opened.st_dev != before->st_dev ||
        opened.st_ino != before->st_ino) rc = DIV_ERR_INVALID;
    while (!rc) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) rc = DIV_ERR_INTERNAL;
            break;
        }
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            rc = visit_tree(dirfd(dir), entry->d_name);
    }
    if (!rc && (fstatat(parent, name, &current, AT_SYMLINK_NOFOLLOW) ||
                opened.st_dev != current.st_dev || opened.st_ino != current.st_ino ||
                unlinkat(parent, name, AT_REMOVEDIR))) rc = DIV_ERR_INTERNAL;
    if (closedir(dir) && !rc) rc = DIV_ERR_INTERNAL;
    return rc;
}

static int32_t visit_tree(int parent, const char *name)
{
    struct stat st;
    if (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) return DIV_ERR_INVALID;
    if (S_ISDIR(st.st_mode)) return remove_tree(parent, name, &st);
    return unlinkat(parent, name, 0) ? DIV_ERR_INTERNAL : DIV_OK;
}

static int32_t publish_fresh(int parent, const char *name, int stage, bool *rollback_failed)
{
    if (mkdirat(parent, name, 0755))
        return errno == EEXIST ? DIV_ERR_DUPLICATE : DIV_ERR_INTERNAL;
    int target = openat(parent, name, DIR_FLAGS);
    int scan = openat(stage, ".", DIR_FLAGS);
    DIR *dir = scan < 0 ? NULL : fdopendir(scan);
    if (!dir && scan >= 0) close(scan);
    int32_t rc = target < 0 || !dir ? DIV_ERR_INTERNAL : DIV_OK;
    char **names = NULL;
    size_t count = 0, capacity = 0;
    while (!rc) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) rc = DIV_ERR_INTERNAL;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (count == capacity) {
            if (capacity > SIZE_MAX / sizeof *names / 2) {
                rc = DIV_ERR_BOUNDS;
                break;
            }
            size_t next_capacity = capacity ? capacity * 2 : 16;
            char **next = realloc(names, next_capacity * sizeof *names);
            if (!next) {
                rc = DIV_ERR_INTERNAL;
                break;
            }
            names = next;
            capacity = next_capacity;
        }
        char *entry_name = strdup(entry->d_name);
        if (!entry_name) {
            rc = DIV_ERR_INTERNAL;
            break;
        }
        names[count++] = entry_name;
    }
    if (dir && closedir(dir)) rc = DIV_ERR_INTERNAL;
    size_t moved = 0;
    while (!rc && moved < count) {
        const char *entry_name = names[moved];
        if (renameat(stage, entry_name, target, entry_name)) rc = DIV_ERR_INTERNAL;
        else ++moved;
    }
    if (!rc && !matches_fd(parent, name, target)) rc = DIV_ERR_INTERNAL;
    if (rc) {
        while (moved) {
            const char *entry_name = names[--moved];
            if (renameat(target, entry_name, stage, entry_name)) *rollback_failed = true;
        }
    }
    while (count) free(names[--count]);
    free(names);
    if (rc && ((target >= 0 && !matches_fd(parent, name, target)) ||
               unlinkat(parent, name, AT_REMOVEDIR))) *rollback_failed = true;
    if (target >= 0) close(target);
    return rc;
}

#endif

static int32_t prepare_target(const char *target_dir, const char *source, char *target,
                              bool *exists)
{
    char path[CAP], parent[CAP], base[CAP];
    int32_t rc = directory_path(target_dir, path);
    if (rc) return rc;
    size_t read_pos = 0, write_pos = 0;
    if (path[0] == '/') {
        path[write_pos++] = '/';
#ifdef _WIN32
        if (path[1] == '/') path[write_pos++] = '/';
#endif
        while (path[read_pos] == '/') ++read_pos;
    }
    while (path[read_pos]) {
        size_t start = read_pos;
        while (path[read_pos] && path[read_pos] != '/') ++read_pos;
        size_t len = read_pos - start;
        if (!(len == 1 && path[start] == '.')) {
            if (write_pos && path[write_pos - 1] != '/') path[write_pos++] = '/';
            memmove(path + write_pos, path + start, len);
            write_pos += len;
        }
        while (path[read_pos] == '/') ++read_pos;
    }
    if (!write_pos) path[write_pos++] = '.';
    path[write_pos] = 0;
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..")) return DIV_ERR_INVALID;
    strcpy(parent, path);
    parent_path(parent);
    for (const char *p = parent; *p;) {
        while (*p == '/') ++p;
        const char *part = p;
        while (*p && *p != '/') ++p;
        if (p - part == 2 && part[0] == '.' && part[1] == '.')
            return DIV_ERR_INVALID;
    }
    char ancestor[CAP];
    strcpy(ancestor, parent);
    while (div_fs_kind(ancestor) == DIV_FS_MISSING) {
        char prev[CAP];
        strcpy(prev, ancestor);
        parent_path(ancestor);
        if (!strcmp(ancestor, prev)) return DIV_ERR_INVALID;
    }
    rc = div_path_canonical(ancestor, base);
    if (rc) return rc;
#ifdef _WIN32
    for (char *p = base; *p; ++p)
        if (*p == '\\') *p = '/';
#endif
    size_t ancestor_len = strlen(ancestor);
    const char *remainder;
    if (!strcmp(ancestor, ".")) {
        if (!strcmp(parent, ".")) remainder = "";
        else {
            if (parent[0] == '/') return DIV_ERR_INVALID;
#ifdef _WIN32
            if (parent[0] && parent[1] == ':') return DIV_ERR_INVALID;
#endif
            remainder = parent;
            while (remainder[0] == '.' && remainder[1] == '/') remainder += 2;
        }
    } else {
        if (strncmp(parent, ancestor, ancestor_len) ||
            (parent[ancestor_len] && ancestor[ancestor_len - 1] != '/' &&
             parent[ancestor_len] != '/')) return DIV_ERR_INVALID;
        remainder = parent + ancestor_len;
    }
    while (*remainder == '/') ++remainder;
    if (*remainder) {
        rc = div_path_join(base, remainder, parent);
        if (rc) return rc;
    } else strcpy(parent, base);
    rc = directories(parent, true, NULL);
    if (rc) return rc;
    strcpy(base, parent);
    rc = div_path_join(base, name, target);
    if (rc) return rc;
    rc = directories(target, false, NULL);
    if (rc) return rc;
    div_fs_kind_t kind = div_fs_kind(target);
    *exists = kind == DIV_FS_DIR;
    if (!*exists) return kind == DIV_FS_MISSING ? DIV_OK : DIV_ERR_INVALID;
    char resolved[CAP];
    rc = div_path_canonical(target, resolved);
    if (rc) return rc;
    if (div_path_inside(resolved, source) || div_path_inside(resolved, base))
        return DIV_ERR_INVALID;
    return DIV_OK;
}

#ifdef _WIN32
static int32_t start_stage(const char *target, char *stage, char *backup)
{
    unsigned long pid = (unsigned long)process_id();
    for (unsigned seq = 0; seq < 1024; ++seq) {
        int a = snprintf(stage, CAP, "%s.staging-%lu-%u", target, pid, seq);
        int b = snprintf(backup, CAP, "%s.bak-%lu-%u", target, pid, seq);
        if (a < 0 || b < 0 || a >= CAP || b >= CAP) return DIV_ERR_BOUNDS;
        if (div_fs_kind(stage) != DIV_FS_MISSING || div_fs_kind(backup) != DIV_FS_MISSING)
            continue;
        if (make_dir(stage) == 0) return DIV_OK;
        if (div_fs_kind(stage) == DIV_FS_MISSING) return DIV_ERR_INTERNAL;
    }
    return DIV_ERR_DUPLICATE;
}
#endif

typedef struct {
    char name[CAP];
#ifndef _WIN32
    int parent;
#endif
} location_t;

#ifdef _WIN32
static int32_t open_location(const char *root, const char *relative, bool create,
                             bool fold, location_t *file, created_dirs_t *created, int root_fd)
{
    (void)root_fd;
    int32_t rc = fold ? div_path_find(root, relative, file->name) :
                        div_path_join(root, relative, file->name);
    if (rc) return rc;
    if (!*file->name) return DIV_ERR_INVALID;
    char parent[CAP];
    strcpy(parent, file->name);
    parent_path(parent);
    if (!fold && div_fs_kind(file->name) == DIV_FS_LINK) return DIV_ERR_INVALID;
    return directories(parent, create, created);
}

static void close_location(location_t *file)
{
    (void)file;
}

static int32_t file_exists(const location_t *file, bool *exists)
{
    div_fs_kind_t kind = div_fs_kind(file->name);
    *exists = kind == DIV_FS_FILE;
    return *exists || kind == DIV_FS_MISSING ? DIV_OK : DIV_ERR_INVALID;
}

static bool rename_file(const location_t *from, const location_t *to, bool replace)
{
    HANDLE handle = CreateFileA(from->name, DELETE | FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (handle == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info;
    bool ok = GetFileInformationByHandle(handle, &info) &&
              !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    int length = MultiByteToWideChar(CP_ACP, 0, to->name, -1, NULL, 0);
    FILE_RENAME_INFO *rename_info = NULL;
    if (ok && length > 0) {
        size_t bytes = (size_t)(length - 1) * sizeof(WCHAR);
        size_t allocation = sizeof *rename_info + (size_t)length * sizeof(WCHAR);
        rename_info = malloc(allocation);
        if (rename_info) {
            rename_info->ReplaceIfExists = replace ? TRUE : FALSE;
            rename_info->RootDirectory = NULL;
            rename_info->FileNameLength = (DWORD)bytes;
            ok = MultiByteToWideChar(CP_ACP, 0, to->name, -1,
                                     rename_info->FileName, length) == length;
            for (int i = 0; ok && i < length - 1; ++i)
                if (rename_info->FileName[i] == L'/') rename_info->FileName[i] = L'\\';
            if (ok) ok = SetFileInformationByHandle(handle, FileRenameInfo, rename_info,
                                                     (DWORD)allocation) != 0;
        } else ok = false;
    } else ok = false;
    free(rename_info);
    CloseHandle(handle);
    return ok;
}

static bool replace_file(const location_t *from, const location_t *to)
{
    return rename_file(from, to, true);
}

static bool delete_file(const location_t *file)
{
    return DeleteFileA(file->name) != 0;
}
#else
// Match the VFS lookup rule: prefer the exact name, then the first folded match.
static int32_t select_name(int parent, char *name)
{
    struct stat st;
    if (!fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) return DIV_OK;
    if (errno != ENOENT) return DIV_ERR_INVALID;
    int fd = openat(parent, ".", DIR_FLAGS);
    if (fd < 0) return DIV_ERR_INVALID;
    DIR *dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return DIV_ERR_INTERNAL;
    }
    char best[CAP] = "";
    int32_t rc = DIV_OK;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) rc = DIV_ERR_INTERNAL;
            break;
        }
        if (!folded_compare(entry->d_name, name) &&
            (!*best || strcmp(entry->d_name, best) < 0))
            strcpy(best, entry->d_name);
    }
    if (closedir(dir) && !rc) rc = DIV_ERR_INTERNAL;
    if (*best) strcpy(name, best);
    return rc;
}

static int32_t open_location(const char *root, const char *relative, bool create,
                             bool fold, location_t *file, created_dirs_t *created, int root_fd)
{
    char path[CAP];
    char current[CAP];
    strcpy(path, relative);
    strcpy(current, root);
    file->parent = root_fd >= 0 ? openat(root_fd, ".", DIR_FLAGS) : open_directory(root);
    if (file->parent < 0) return DIV_ERR_INVALID;
    for (char *part = path;;) {
        char *next = strchr(part, '/');
        if (next) *next++ = 0;
        strcpy(file->name, part);
        if (fold) {
            int32_t rc = select_name(file->parent, file->name);
            if (rc) return rc;
        }
        if (!next) return DIV_OK;
        int child = openat(file->parent, file->name, DIR_FLAGS);
        if (child < 0 && errno == ENOENT && create) {
            int32_t rc = reserve_dir(created);
            if (rc) return rc;
            char full[CAP];
            rc = div_path_join(current, file->name, full);
            if (rc) return rc;
            if (!mkdirat(file->parent, file->name, 0755)) {
                if (created) strcpy(created->paths[created->count++], full);
                child = openat(file->parent, file->name, DIR_FLAGS);
            } else if (errno == EEXIST) child = openat(file->parent, file->name, DIR_FLAGS);
        }
        if (child < 0) return DIV_ERR_INVALID;
        char full[CAP];
        int32_t rc = div_path_join(current, file->name, full);
        if (rc) { close(child); return rc; }
        strcpy(current, full);
        close(file->parent);
        file->parent = child;
        part = next;
    }
}

static void close_location(location_t *file)
{
    if (file->parent >= 0) close(file->parent);
}

static int32_t file_exists(const location_t *file, bool *exists)
{
    struct stat st;
    if (!fstatat(file->parent, file->name, &st, AT_SYMLINK_NOFOLLOW)) {
        *exists = true;
        return S_ISREG(st.st_mode) ? DIV_OK : DIV_ERR_INVALID;
    }
    *exists = false;
    return errno == ENOENT ? DIV_OK : DIV_ERR_INVALID;
}

static int32_t check_source(const char *root, const div_manifest_entry_t *entry, bool *missing)
{
    location_t file = {.parent = -1};
    int32_t rc = open_location(root, entry->relpath, false, true, &file, NULL, -1);
    int fd = rc ? -1 : openat(file.parent, file.name,
                               O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) *missing = true;
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) rc = DIV_ERR_INVALID;
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    uint64_t size = 0;
    div_sha256_init(&ctx);
    unsigned char buf[8192];
    while (!rc) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { rc = DIV_ERR_INTERNAL; break; }
        if (!n) break;
        if (UINT64_MAX - size < (uint64_t)n) { rc = DIV_ERR_BOUNDS; break; }
        size += (uint64_t)n;
        div_sha256_update(&ctx, buf, (size_t)n);
    }
    div_sha256_final(&ctx, &hash);
    if (!rc && (size != entry->size || memcmp(hash.bytes, entry->sha256.bytes, sizeof hash.bytes)))
        rc = DIV_ERR_CHECKSUM;
    if (fd >= 0 && close(fd) && !rc) rc = DIV_ERR_INTERNAL;
    close_location(&file);
    return rc;
}

#ifdef __linux__
static bool copy_xattrs(int in, int out)
{
    ssize_t size = flistxattr(in, NULL, 0);
    if (size < 0) return errno == ENOTSUP || errno == EOPNOTSUPP;
    if (!size) return true;
    char *names = malloc((size_t)size);
    if (!names) return false;
    ssize_t count = flistxattr(in, names, (size_t)size);
    bool ok = count >= 0;
    for (ssize_t pos = 0; ok && pos < count;) {
        size_t remaining = (size_t)(count - pos);
        size_t length = strnlen(names + pos, remaining);
        if (length == remaining || !length) { ok = false; break; }
        const char *name = names + pos;
        ssize_t value_size = fgetxattr(in, name, NULL, 0);
        if (value_size < 0) {
            if (errno != EACCES && errno != EPERM && errno != ENOTSUP && errno != EOPNOTSUPP)
                ok = false;
        } else {
            void *value = malloc(value_size ? (size_t)value_size : 1);
            if (!value) ok = false;
            else {
                ssize_t got = fgetxattr(in, name, value, (size_t)value_size);
                if (got != value_size) ok = false;
                else if (fsetxattr(out, name, value, (size_t)value_size, 0) &&
                         errno != EACCES && errno != EPERM && errno != ENOTSUP &&
                         errno != EOPNOTSUPP) ok = false;
                free(value);
            }
        }
        pos += (ssize_t)length + 1;
    }
    free(names);
    return ok;
}
#endif

static bool save_file(const location_t *from, const location_t *to)
{
    if (!linkat(from->parent, from->name, to->parent, to->name, 0)) return true;
    if (errno != EPERM && errno != ENOTSUP && errno != EOPNOTSUPP &&
        errno != EXDEV && errno != EMLINK) return false;
    int in = openat(from->parent, from->name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (in < 0) return false;
    struct stat st;
    if (fstat(in, &st) || !S_ISREG(st.st_mode)) { close(in); return false; }
    int out = openat(to->parent, to->name,
                     O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (out < 0) { close(in); return false; }
    bool ok = true;
    unsigned char buf[8192];
    while (ok) {
        ssize_t n = read(in, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { ok = false; break; }
        if (!n) break;
        ssize_t offset = 0;
        while (offset < n) {
            ssize_t written = write(out, buf + offset, (size_t)(n - offset));
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) { ok = false; break; }
            offset += written;
        }
    }
    if (ok && fchown(out, st.st_uid, st.st_gid)) {
        struct stat owner;
        if (fstat(out, &owner) || owner.st_uid != st.st_uid || owner.st_gid != st.st_gid)
            ok = false;
    }
#ifdef __linux__
    if (ok && !copy_xattrs(in, out)) ok = false;
#endif
    if (ok && fchmod(out, st.st_mode & 07777)) ok = false;
    struct stat saved_st;
    if (ok && (fstat(out, &saved_st) ||
               (saved_st.st_mode & 07777) != (st.st_mode & 07777))) ok = false;
#ifdef __APPLE__
    struct timespec times[2] = {st.st_atimespec, st.st_mtimespec};
#else
    struct timespec times[2] = {st.st_atim, st.st_mtim};
#endif
    if (ok && futimens(out, times)) ok = false;
    if (close(out)) ok = false;
    if (close(in)) ok = false;
    if (!ok) unlinkat(to->parent, to->name, 0);
    return ok;
}

static bool replace_file(const location_t *from, const location_t *to)
{
    return renameat(from->parent, from->name, to->parent, to->name) == 0;
}

static bool publish_new_file(const location_t *from, const location_t *to)
{
#if defined(__linux__) && defined(SYS_renameat2)
    if (!syscall(SYS_renameat2, from->parent, from->name,
                 to->parent, to->name, RENAME_NOREPLACE)) return true;
    if (errno != ENOSYS && errno != EINVAL) return false;
#endif
#ifdef __APPLE__
    return renameatx_np(from->parent, from->name, to->parent, to->name, RENAME_EXCL) == 0;
#else
    if (linkat(from->parent, from->name, to->parent, to->name, 0)) return false;
    // Stage cleanup handles any source link left after successful publication.
    unlinkat(from->parent, from->name, 0);
    return true;
#endif
}

static bool delete_file(const location_t *file)
{
    return unlinkat(file->parent, file->name, 0) == 0;
}
#endif

static bool target_matches(const char *target, const div_manifest_entry_t *entry, int target_fd)
{
    location_t file = {0};
#ifndef _WIN32
    file.parent = -1;
#endif
    bool matches = false;
#ifdef _WIN32
    (void)target_fd;
    if (!div_path_join(target, entry->relpath, file.name)) {
        char parent[CAP];
        strcpy(parent, file.name);
        parent_path(parent);
        if (!directories(parent, false, NULL) && div_fs_kind(file.name) == DIV_FS_FILE)
            matches = check_file(file.name, entry) == DIV_OK;
    }
#else
    if (!open_location(target, entry->relpath, false, false, &file, NULL, target_fd)) {
        int fd = openat(file.parent, file.name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (fd >= 0) {
            struct stat st;
            div_sha256_ctx_t ctx;
            div_sha256_t hash;
            uint64_t size = 0;
            bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode);
            div_sha256_init(&ctx);
            unsigned char buf[8192];
            ssize_t n = 0;
            while (ok && (n = read(fd, buf, sizeof buf)) > 0) {
                if (UINT64_MAX - size < (uint64_t)n) { ok = false; break; }
                size += (uint64_t)n;
                div_sha256_update(&ctx, buf, (size_t)n);
            }
            if (n < 0) ok = false;
            div_sha256_final(&ctx, &hash);
            matches = ok && size == entry->size &&
                      !memcmp(hash.bytes, entry->sha256.bytes, sizeof hash.bytes);
            close(fd);
        }
    }
#endif
    close_location(&file);
    return matches;
}

static int32_t stage_entry(const div_manifest_entry_t *entry, const char *source,
                           const char *stage, bool repair, div_setup_report_t *report,
                           int stage_fd, unsigned int eff_umask)
{
    location_t from = {0}, to = {0};
#ifdef _WIN32
    (void)eff_umask;
#else
    from.parent = -1;
    to.parent = -1;
    struct stat st;
#endif
    int32_t rc = open_location(source, entry->relpath, false, true, &from, NULL, -1);
    if (!rc) rc = open_location(stage, entry->relpath, true, false, &to, NULL, stage_fd);
    int input = -1, output = -1;
    if (!rc) {
#ifdef _WIN32
        size_t n = strlen(to.name);
        const char *leaf = strrchr(to.name, '/');
        leaf = leaf ? leaf + 1 : to.name;
        if (strchr(leaf, ':') || to.name[n - 1] == '.' || to.name[n - 1] == ' ')
            rc = DIV_ERR_INVALID;
        if (!rc) input = _open(from.name, _O_RDONLY | _O_BINARY);
        if (input >= 0) output = _open(to.name, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                                       _S_IREAD | _S_IWRITE);
#else
        input = openat(from.parent, from.name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (input >= 0 && (fstat(input, &st) || !S_ISREG(st.st_mode))) {
            close(input);
            input = -1;
        }
        if (input >= 0) {
            output = openat(to.parent, to.name,
                O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        }
#endif
        if (input < 0 || output < 0) rc = DIV_ERR_INVALID;
    }
    div_sha256_ctx_t ctx;
    div_sha256_t digest;
    div_sha256_init(&ctx);
    uint64_t total = 0;
    unsigned char buf[32768];
    while (!rc) {
#ifdef _WIN32
        int count = _read(input, buf, sizeof buf);
#else
        ssize_t count = read(input, buf, sizeof buf);
#endif
        if (count < 0) {
            if (errno == EINTR) continue;
            rc = DIV_ERR_INTERNAL;
            break;
        }
        if (!count) break;
        if ((uint64_t)count > entry->size - total) {
            rc = DIV_ERR_CHECKSUM;
            break;
        }
        div_sha256_update(&ctx, buf, (size_t)count);
        total += (uint64_t)count;
        size_t written = 0;
        while (written < (size_t)count) {
#ifdef _WIN32
            int n = _write(output, buf + written, (unsigned)((size_t)count - written));
#else
            ssize_t n = write(output, buf + written, (size_t)count - written);
#endif
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { rc = DIV_ERR_INTERNAL; break; }
            written += (size_t)n;
        }
    }
    div_sha256_final(&ctx, &digest);
    if (!rc && (total != entry->size ||
        memcmp(digest.bytes, entry->sha256.bytes, sizeof digest.bytes))) rc = DIV_ERR_CHECKSUM;
#ifndef _WIN32
    if (!rc && output >= 0 && fchmod(output, ((st.st_mode & 0755) | 0400) & ~eff_umask))
        rc = DIV_ERR_INTERNAL;
#endif
#ifdef _WIN32
    if (input >= 0 && _close(input)) rc = DIV_ERR_INTERNAL;
    if (output >= 0 && _close(output)) rc = DIV_ERR_INTERNAL;
#else
    if (input >= 0 && close(input)) rc = DIV_ERR_INTERNAL;
    if (output >= 0 && close(output)) rc = DIV_ERR_INTERNAL;
#endif
    close_location(&from);
    close_location(&to);
    if (rc == DIV_ERR_CHECKSUM) ++report->mismatched;
    if (!rc) {
        if (repair) ++report->repaired;
        else ++report->copied;
    }
    return rc;
}

static int32_t update_entry(const char *relative, const char *stage, const char *target,
                            const char *backup, bool restore, created_dirs_t *created,
                            bool *rollback_failed, int stage_fd, int target_fd, int backup_fd)
{
    location_t dest, saved, staged;
    int32_t rc = open_location(target, relative, !restore, false, &dest, created, target_fd);
    if (rc) {
        close_location(&dest);
        return rc;
    }
    rc = open_location(backup, relative, !restore, false, &saved, NULL, backup_fd);
    if (!rc) {
        bool exists;
        if (restore) {
            rc = file_exists(&saved, &exists);
            if (!rc && !(exists ? replace_file(&saved, &dest) : delete_file(&dest)))
                rc = DIV_ERR_INTERNAL;
        } else {
            rc = open_location(stage, relative, false, false, &staged, NULL, stage_fd);
            if (!rc) rc = file_exists(&dest, &exists);
#ifdef _WIN32
            if (!rc && exists && !ReplaceFileA(dest.name, staged.name, saved.name,
                                               REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL)) {
                DWORD attributes = GetFileAttributesA(saved.name);
                if (attributes != INVALID_FILE_ATTRIBUTES) {
                    if (!MoveFileExA(saved.name, dest.name, MOVEFILE_WRITE_THROUGH))
                        *rollback_failed = true;
                } else if (GetLastError() != ERROR_FILE_NOT_FOUND &&
                           GetLastError() != ERROR_PATH_NOT_FOUND) {
                    *rollback_failed = true;
                }
                rc = DIV_ERR_INTERNAL;
            }
            if (!rc && !exists && !rename_file(&staged, &dest, false)) rc = DIV_ERR_INTERNAL;
#else
            (void)rollback_failed;
            if (!rc && exists && !save_file(&dest, &saved)) rc = DIV_ERR_INTERNAL;
            if (!rc && !(exists ? replace_file(&staged, &dest) : publish_new_file(&staged, &dest)))
                rc = DIV_ERR_INTERNAL;
#endif
            close_location(&staged);
        }
    }
    close_location(&saved);
    close_location(&dest);
    return rc;
}

int32_t div_setup_stage_copy(const char *source_dir, const char *target_dir,
                             const char *manifest_path, bool repair_mode,
                             div_setup_report_t *out)
{
    div_manifest_t manifest = {0};
    div_setup_report_t report = {0};
    char source[CAP], target[CAP], stage[CAP], backup[CAP], lock[CAP];
    int stage_fd = -1, target_fd = -1, backup_fd = -1;
    unsigned int eff_umask = 0;
    bool exists = false;
    bool *skipped = NULL;
    const char *context = "setup";
    char source_path[CAP];
    int32_t rc = directory_path(source_dir, source_path);
    if (!rc) {
        for (const char *p = source_path; *p; ++p) {
            if ((p == source_path || p[-1] == '/') && p[0] == '.' && p[1] == '.' &&
                (!p[2] || p[2] == '/')) {
                rc = DIV_ERR_INVALID;
                break;
            }
        }
    }
    if (!rc) rc = verify(source_path, manifest_path, ALL, &manifest, source, &report);
    if (!rc) rc = prepare_target(target_dir, source, target, &exists);
    if (rc) return finish(&manifest, &report, out, rc, "setup");
    const char *target_name = strrchr(target, '/');
    target_name = target_name ? target_name + 1 : target;
#ifdef _WIN32
    if (!folded_compare(target_name, ".divinity-setup.lock"))
#else
    if (!strcmp(target_name, ".divinity-setup.lock"))
#endif
        return finish(&manifest, &report, out, DIV_ERR_INVALID, "setup");
    strcpy(lock, target);
    parent_path(lock);
    char lock_path[CAP];
    rc = div_path_join(lock, ".divinity-setup.lock", lock_path);
    if (rc) return finish(&manifest, &report, out, rc, "setup");
#ifdef _WIN32
    HANDLE lock_handle = CreateFileA(lock_path, GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                     OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (lock_handle == INVALID_HANDLE_VALUE)
        return finish(&manifest, &report, out, DIV_ERR_INTERNAL, "setup");
    OVERLAPPED ov = {0};
    if (!LockFileEx(lock_handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                    0, 1, 0, &ov)) {
        DWORD error = GetLastError();
        CloseHandle(lock_handle);
        return finish(&manifest, &report, out,
                      error == ERROR_LOCK_VIOLATION ? DIV_ERR_DUPLICATE : DIV_ERR_INTERNAL,
                      "setup");
    }
#else
    int parent_fd = open_directory(lock);
    if (parent_fd < 0) return finish(&manifest, &report, out, DIV_ERR_INVALID, "setup");
    int lock_fd = openat(parent_fd, ".divinity-setup.lock",
                         O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
    struct stat lock_st;
    if (lock_fd < 0 || fstat(lock_fd, &lock_st) || !S_ISREG(lock_st.st_mode)) {
        if (lock_fd >= 0) close(lock_fd);
        close(parent_fd);
        return finish(&manifest, &report, out,
                      errno == EEXIST ? DIV_ERR_DUPLICATE : DIV_ERR_INTERNAL, "setup");
    }
    if (flock(lock_fd, LOCK_EX | LOCK_NB)) {
        int32_t lock_rc = (errno == EWOULDBLOCK || errno == EAGAIN) ?
                          DIV_ERR_DUPLICATE : DIV_ERR_INTERNAL;
        close(lock_fd);
        close(parent_fd);
        return finish(&manifest, &report, out, lock_rc, "setup");
    }
#endif
#ifdef _WIN32
    rc = prepare_target(target_dir, source, target, &exists);
#else
    struct stat parent_st, target_st;
    if (fstat(parent_fd, &parent_st)) rc = DIV_ERR_INVALID;
    else {
        target_fd = openat(parent_fd, target_name, DIR_FLAGS);
        if (target_fd >= 0) {
            exists = true;
            if (fstat(target_fd, &target_st)) rc = DIV_ERR_INVALID;
            else if (parent_st.st_dev != target_st.st_dev) rc = DIV_ERR_UNSUPPORTED;
        } else if (errno == ENOENT) exists = false;
        else rc = DIV_ERR_INVALID;
    }
#endif
    if (!rc) {
        skipped = calloc(manifest.count, sizeof *skipped);
        if (!skipped) rc = DIV_ERR_INTERNAL;
    }
    uint64_t required = report.total_bytes;
    if (!rc && repair_mode && exists) {
        required = 0;
        for (size_t i = 0; !rc && i < manifest.count; ++i) {
            const div_manifest_entry_t *entry = &manifest.entries[i];
            if (target_matches(target, entry, target_fd)) {
                skipped[i] = true;
                ++report.skipped;
            } else if (!rc) {
                if (UINT64_MAX - required < entry->size) rc = DIV_ERR_BOUNDS;
                else required += entry->size;
            }
        }
    }
#ifdef _WIN32
    if (!rc) rc = div_setup_preflight_space(target, required);
    if (!rc) rc = start_stage(target, stage, backup);
#else
    struct statvfs fs;
    if (!rc && (fstatvfs(exists ? target_fd : parent_fd, &fs) || !fs.f_frsize))
        rc = DIV_ERR_INVALID;
    if (!rc && fs.f_bavail <= UINT64_MAX / fs.f_frsize &&
        (uint64_t)fs.f_bavail * fs.f_frsize < required) rc = DIV_ERR_BOUNDS;
    if (!rc) {
        rc = DIV_ERR_DUPLICATE;
        for (unsigned seq = 0; seq < 1024; ++seq) {
            int a = snprintf(stage, CAP, "%s.staging-%lu-%u", target, (unsigned long)process_id(), seq);
            int b = snprintf(backup, CAP, "%s.bak-%lu-%u", target, (unsigned long)process_id(), seq);
            if (a < 0 || b < 0 || a >= CAP || b >= CAP) { rc = DIV_ERR_BOUNDS; break; }
            const char *stage_name = strrchr(stage, '/') + 1;
            const char *backup_name = strrchr(backup, '/') + 1;
            struct stat st;
            if (!fstatat(parent_fd, backup_name, &st, AT_SYMLINK_NOFOLLOW)) continue;
            if (errno != ENOENT) { rc = DIV_ERR_INVALID; break; }
            if (mkdirat(parent_fd, stage_name, 0700)) {
                if (errno == EEXIST) continue;
                rc = DIV_ERR_INTERNAL; break;
            }
            stage_fd = openat(parent_fd, stage_name, DIR_FLAGS);
            if (stage_fd < 0) { unlinkat(parent_fd, stage_name, AT_REMOVEDIR); rc = DIV_ERR_INTERNAL; }
            else {
                eff_umask = detect_umask(stage_fd);
                rc = DIV_OK;
            }
            break;
        }
    }
#endif
    if (rc) goto unlock;

    for (size_t i = 0; !rc && i < manifest.count; ++i)
        if (!skipped[i])
            rc = stage_entry(&manifest.entries[i], source, stage, repair_mode, &report,
                             stage_fd, eff_umask);

    bool backup_created = false, rollback_failed = false;
    created_dirs_t created = {0};
    if (!rc && exists) {
#ifdef _WIN32
        if (make_dir(backup)) rc = DIV_ERR_INTERNAL;
        else backup_created = true;
#else
        if (mkdirat(parent_fd, strrchr(backup, '/') + 1, 0700)) rc = DIV_ERR_INTERNAL;
        else {
            backup_created = true;
            backup_fd = openat(parent_fd, strrchr(backup, '/') + 1, DIR_FLAGS);
            if (backup_fd < 0) rc = DIV_ERR_INTERNAL;
        }
#endif
        size_t published = 0;
        while (!rc && published < manifest.count) {
            if (!skipped[published])
                rc = update_entry(manifest.entries[published].relpath, stage, target, backup,
                                  false, &created, &rollback_failed, stage_fd, target_fd, backup_fd);
            if (!rc) ++published;
        }
#ifndef _WIN32
        if (!rc && !matches_fd(parent_fd, target_name, target_fd)) rc = DIV_ERR_INTERNAL;
#endif
        // Rollback is best-effort: SIGKILL during publication or rollback can
        // leave a partially updated target and a backup requiring recovery.
        if (rc) {
            while (published) {
                --published;
                if (!skipped[published] &&
                    update_entry(manifest.entries[published].relpath, stage, target, backup,
                                 true, NULL, &rollback_failed, stage_fd, target_fd, backup_fd))
                    rollback_failed = true;
            }
            while (created.count) {
                const char *path = created.paths[--created.count];
#ifdef _WIN32
                if (remove_dir(path)) rollback_failed = true;
#else
                location_t dir = {.parent = -1};
                const char *relative = path + strlen(target);
                while (*relative == '/') ++relative;
                if (open_location(target, relative, false, false, &dir, NULL, target_fd) ||
                    unlinkat(dir.parent, dir.name, AT_REMOVEDIR)) rollback_failed = true;
                close_location(&dir);
#endif
            }
        }
    }
    free(created.paths);
#ifndef _WIN32
    if (!rc && !exists) {
        if (fchmod(stage_fd, 0755 & ~eff_umask)) rc = DIV_ERR_INTERNAL;
    }
#endif
    if (!rc && !exists) {
#ifdef _WIN32
        if (div_fs_kind(target) == DIV_FS_MISSING && !rename(stage, target))
            goto unlock;
        rc = DIV_ERR_INTERNAL;
#elif defined(__linux__) && defined(SYS_renameat2)
        if (!matches_fd(parent_fd, strrchr(stage, '/') + 1, stage_fd)) rc = DIV_ERR_INTERNAL;
        else if (!syscall(SYS_renameat2, parent_fd, strrchr(stage, '/') + 1,
                          parent_fd, target_name, RENAME_NOREPLACE))
            goto unlock;
        else if (errno == ENOSYS || errno == EINVAL)
            rc = publish_fresh(parent_fd, target_name, stage_fd, &rollback_failed);
        else rc = DIV_ERR_INTERNAL;
#elif defined(__APPLE__)
        (void)publish_fresh;
        if (matches_fd(parent_fd, strrchr(stage, '/') + 1, stage_fd) &&
            !renameatx_np(parent_fd, strrchr(stage, '/') + 1,
                          parent_fd, target_name, RENAME_EXCL))
            goto unlock;
        rc = DIV_ERR_INTERNAL;
#else
        if (!matches_fd(parent_fd, strrchr(stage, '/') + 1, stage_fd)) rc = DIV_ERR_INTERNAL;
        else rc = publish_fresh(parent_fd, target_name, stage_fd, &rollback_failed);
#endif
    }
#ifdef _WIN32
    if (tree_action(stage)) rc = DIV_ERR_INTERNAL;
#else
    if (!matches_fd(parent_fd, strrchr(stage, '/') + 1, stage_fd) ||
        visit_tree(parent_fd, strrchr(stage, '/') + 1)) rc = DIV_ERR_INTERNAL;
#endif
    if (rollback_failed) {
        rc = DIV_ERR_INTERNAL;
        context = "rollback (backup retained)";
    } else if (backup_created &&
#ifdef _WIN32
               tree_action(backup)) {
#else
               (!matches_fd(parent_fd, strrchr(backup, '/') + 1, backup_fd) ||
                visit_tree(parent_fd, strrchr(backup, '/') + 1))) {
#endif
        rc = DIV_ERR_INTERNAL;
        context = "setup (backup cleanup)";
    }
unlock:
    free(skipped);
#ifdef _WIN32
    if (!CloseHandle(lock_handle)) rc = DIV_ERR_INTERNAL;
#else
    if (backup_fd >= 0) close(backup_fd);
    if (target_fd >= 0) close(target_fd);
    if (stage_fd >= 0) close(stage_fd);
    if (close(lock_fd)) rc = DIV_ERR_INTERNAL;
    if (close(parent_fd)) rc = DIV_ERR_INTERNAL;
#endif
    return finish(&manifest, &report, out, rc, context);
}
