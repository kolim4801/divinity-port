#if !defined(_WIN32) && defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#elif !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif
#define DIV_VFS_INTERNAL
#include "divinity/vfs.h"
#include "div_sha256.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#define PATH_CAP DIV_VFS_MAX_PATH

static char lower_ascii(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

#ifdef _WIN32
static bool lower_windows_path(char *path, UINT code_page)
{
    WCHAR original[PATH_CAP], folded[PATH_CAP];
    char utf8[PATH_CAP];
    if (!MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, path, -1,
                             original, PATH_CAP)) return false;
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, original, -1,
                       folded, PATH_CAP, NULL, NULL, 0)) return false;
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, folded, -1,
                                   utf8, PATH_CAP, NULL, NULL);
    if (!size) return false;
    memcpy(path, utf8, (size_t)size);
    return true;
}

static char *win_path_unprefix(char *path)
{
    if (!strncmp(path, "\\\\?\\UNC\\", 8)) {
        path += 6;
        *path = '\\';
    } else if (!strncmp(path, "\\\\?\\", 4)) path += 4;
    return path;
}
#endif

static bool slash(char c)
{
    return c == '/' || c == '\\';
}

static bool separator(char c)
{
#ifdef _WIN32
    return slash(c);
#else
    return c == '/';
#endif
}

int32_t div_path_normalize(const char *path, size_t len, char *out, bool fold_case)
{
    if (!path || !out || !len || slash(path[0])) return DIV_ERR_INVALID;
    if (len >= PATH_CAP) return DIV_ERR_BOUNDS;
    if (memchr(path, 0, len)) return DIV_ERR_INVALID;
    size_t n = 0;
    for (size_t i = 0; i < len;) {
        if (slash(path[i])) {
            ++i;
            continue;
        }
        size_t start = i;
        while (i < len && !slash(path[i])) ++i;
        size_t size = i - start;
        if (size == 1 && path[start] == '.') continue;
        if (size == 2 && !memcmp(path + start, "..", 2)) return DIV_ERR_INVALID;
        char first = lower_ascii(path[start]);
        if (size >= 2 && first >= 'a' && first <= 'z' && path[start + 1] == ':')
            return DIV_ERR_INVALID;
        if (n) out[n++] = '/';
        for (size_t j = start; j < i; ++j) out[n++] = path[j];
    }
    out[n] = 0;
    if (fold_case && n) {
#ifdef _WIN32
        if (lower_windows_path(out, CP_UTF8)) return DIV_OK;
#endif
        for (size_t i = 0; i < n; ++i) out[i] = lower_ascii(out[i]);
    }
    return n ? DIV_OK : DIV_ERR_INVALID;
}

int32_t div_path_join(const char *parent, const char *name, char *out)
{
    if (!parent || !name || !out) return DIV_ERR_INVALID;
    size_t n = strlen(parent);
    while (n && separator(*name)) ++name;
    bool add = n && !separator(parent[n - 1]);
    size_t m = strlen(name);
    if (n >= PATH_CAP || m >= PATH_CAP - n - add) return DIV_ERR_BOUNDS;
    char tmp[PATH_CAP];
    memcpy(tmp, parent, n);
    if (add) tmp[n++] = '/';
    memcpy(tmp + n, name, m + 1);
    memcpy(out, tmp, n + m + 1);
    return DIV_OK;
}

int32_t div_path_canonical(const char *path, char *out)
{
    if (!path || !*path || !out) return DIV_ERR_INVALID;
#ifdef _WIN32
    char full[PATH_CAP];
    DWORD n = GetFullPathNameA(path, PATH_CAP, full, NULL);
    if (!n) return DIV_ERR_INVALID;
    if (n >= PATH_CAP) return DIV_ERR_BOUNDS;
    // A full path alone does not resolve junctions or symbolic links.
    HANDLE h = CreateFileA(full, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    char final[PATH_CAP + 8];
    n = GetFinalPathNameByHandleA(h, final, sizeof final, 0);
    CloseHandle(h);
    if (!n) return DIV_ERR_INVALID;
    if (n >= sizeof final) return DIV_ERR_BOUNDS;
    const char *p = win_path_unprefix(final);
    if (strlen(p) >= PATH_CAP) return DIV_ERR_BOUNDS;
    strcpy(out, p);
#else
    char *resolved = realpath(path, NULL);
    if (!resolved) return DIV_ERR_INVALID;
    bool fits = strlen(resolved) < PATH_CAP;
    if (fits) strcpy(out, resolved);
    free(resolved);
    if (!fits) return DIV_ERR_BOUNDS;
#endif
    return DIV_OK;
}

#ifdef _WIN32
static size_t volume_prefix_len(const char *path)
{
    size_t len = strlen(path), start = 0;
    if (len >= 4 && separator(path[0]) && separator(path[1]) &&
        path[2] == '?' && separator(path[3])) {
        start = 4;
        if (len >= 8 && lower_ascii(path[4]) == 'u' &&
            lower_ascii(path[5]) == 'n' && lower_ascii(path[6]) == 'c' &&
            separator(path[7])) start = 8;
    } else if (len >= 2 && separator(path[0]) && separator(path[1])) {
        start = 2;
    }
    if ((start == 0 || start == 4) && len >= start + 2 &&
        path[start + 1] == ':') return start + 2;
    if (start != 2 && start != 8) return 0;
    size_t i = start;
    while (i < len && !separator(path[i])) ++i;
    if (i == start || i == len) return 0;
    size_t share = ++i;
    while (i < len && !separator(path[i])) ++i;
    return i == share ? 0 : i;
}
#endif

bool div_path_inside(const char *root, const char *path)
{
    if (!root || !*root || !path) return false;
    size_t n = strlen(root);
    while (n > 1 && separator(root[n - 1])) --n;
    if (strlen(path) < n) return false;
#ifdef _WIN32
    size_t volume = volume_prefix_len(root);
    if (volume != volume_prefix_len(path)) return false;
#endif
    for (size_t i = 0; i < n; ++i) {
#ifdef _WIN32
        if (separator(root[i]) && separator(path[i])) continue;
        if (i < volume ? lower_ascii(root[i]) != lower_ascii(path[i])
                       : root[i] != path[i]) return false;
#else
        if (root[i] != path[i]) return false;
#endif
    }
    return separator(root[n - 1]) || !path[n] || separator(path[n]);
}

div_fs_kind_t div_fs_kind(const char *path)
{
    if (!path || !*path) return DIV_FS_ERROR;
#ifdef _WIN32
    DWORD attrs = GetFileAttributesA(path);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND
            ? DIV_FS_MISSING : DIV_FS_ERROR;
    }
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) return DIV_FS_LINK;
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) return DIV_FS_DIR;
    return attrs & FILE_ATTRIBUTE_DEVICE ? DIV_FS_OTHER : DIV_FS_FILE;
#else
    struct stat st;
    if (lstat(path, &st))
        return errno == ENOENT || errno == ENOTDIR ? DIV_FS_MISSING : DIV_FS_ERROR;
    if (S_ISLNK(st.st_mode)) return DIV_FS_LINK;
    if (S_ISDIR(st.st_mode)) return DIV_FS_DIR;
    return S_ISREG(st.st_mode) ? DIV_FS_FILE : DIV_FS_OTHER;
#endif
}

#ifndef _WIN32
static int32_t list_open_directory(DIR *dir, div_fs_visit_t visit, void *context)
{
    int32_t rc = DIV_OK;
    while (!rc) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) rc = DIV_ERR_INTERNAL;
            break;
        }
        const char *name = entry->d_name;
        if (strcmp(name, ".") && strcmp(name, "..")) rc = visit(name, context);
    }
    if (closedir(dir) && !rc) rc = DIV_ERR_INTERNAL;
    return rc;
}
#endif

int32_t div_fs_list(const char *path, div_fs_visit_t visit, void *context)
{
    if (!path || !*path || !visit) return DIV_ERR_INVALID;
#ifdef _WIN32
    char pattern[PATH_CAP];
    int32_t rc = div_path_join(path, "*", pattern);
    if (rc) return rc;
    WIN32_FIND_DATAA entry;
    HANDLE h = FindFirstFileA(pattern, &entry);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? DIV_OK : DIV_ERR_INVALID;
    do {
        const char *name = entry.cFileName;
        if (strcmp(name, ".") && strcmp(name, "..")) rc = visit(name, context);
    } while (!rc && FindNextFileA(h, &entry));
    if (!rc && GetLastError() != ERROR_NO_MORE_FILES) rc = DIV_ERR_INTERNAL;
    if (!FindClose(h) && !rc) rc = DIV_ERR_INTERNAL;
    return rc;
#else
    DIR *dir = opendir(path);
    return dir ? list_open_directory(dir, visit, context) : DIV_ERR_INVALID;
#endif
}

#ifndef _WIN32
typedef struct {
    const char *wanted;
    char best[PATH_CAP];
} match_t;

static int32_t match_name(const char *name, void *context)
{
    match_t *m = context;
    size_t i = 0;
    while (name[i] && lower_ascii(name[i]) == lower_ascii(m->wanted[i])) ++i;
    if (!name[i] && !m->wanted[i] && strlen(name) < sizeof m->best &&
        (!*m->best || strcmp(name, m->best) < 0))
        strcpy(m->best, name);
    return DIV_OK;
}
#endif

static int32_t path_find(const char *root, const char *relative, char *out,
                         bool reject_links)
{
    if (!relative || !out) return DIV_ERR_INVALID;
    char rel[PATH_CAP], base[PATH_CAP], current[PATH_CAP], candidate[PATH_CAP];
    int32_t rc = div_path_normalize(relative, strlen(relative), rel, false);
    if (rc) return rc;
    rc = div_path_canonical(root, base);
    if (rc) return rc;
    strcpy(current, base);
    *out = 0;
    for (char *part = rel; part;) {
        char *next = strchr(part, '/');
        if (next) *next++ = 0;
        rc = div_path_join(current, part, candidate);
        if (rc) return rc;
        div_fs_kind_t kind = div_fs_kind(candidate);
#ifndef _WIN32
        if (kind == DIV_FS_MISSING) {
            match_t match = {.wanted = part};
            rc = div_fs_list(current, match_name, &match);
            if (rc || !*match.best) return rc;
            rc = div_path_join(current, match.best, candidate);
            if (rc) return rc;
            kind = div_fs_kind(candidate);
        }
#endif
        if (kind == DIV_FS_MISSING) return DIV_OK;
        if (kind == DIV_FS_ERROR) return DIV_ERR_INVALID;
        if (reject_links && kind == DIV_FS_LINK) return DIV_ERR_INVALID;
        rc = div_path_canonical(candidate, current);
        if (rc) return rc;
        if (!div_path_inside(base, current)) return DIV_ERR_INVALID;
        if (next && div_fs_kind(current) != DIV_FS_DIR) return DIV_ERR_INVALID;
        part = next;
    }
    strcpy(out, current);
    return DIV_OK;
}

int32_t div_path_find(const char *root, const char *relative, char *out)
{
    return path_find(root, relative, out, false);
}

typedef struct {
    char path[PATH_CAP];
    char orig_relpath[PATH_CAP];
    const div_vfs_layer_t *layer;
    div_fs_kind_t kind;
} file_t;

typedef struct {
    file_t *files;
    size_t count, capacity;
} catalog_t;

static int32_t catalog_key(const char *relative, size_t length, char *out)
{
#ifdef _WIN32
    // The Win32 A file APIs return names in the active file code page.
    int32_t rc = div_path_normalize(relative, length, out, false);
    if (!rc) {
        UINT code_page = AreFileApisANSI() ? CP_ACP : CP_OEMCP;
        if (!lower_windows_path(out, code_page)) {
            for (char *p = out; *p; ++p) *p = lower_ascii(*p);
        }
    }
    return rc;
#else
    return div_path_normalize(relative, length, out, true);
#endif
}

typedef struct {
    catalog_t *catalog;
    const div_vfs_layer_t *layer;
    const char *dir, *relative;
    unsigned depth;
#ifndef _WIN32
    int dir_fd;
#endif
} walk_t;

#ifndef _WIN32
static int open_layer_directory(int parent, const char *name);
static int open_layer_root(const div_vfs_layer_t *layer);
#endif
static int32_t collect(const char *name, void *context);

static int32_t collect_directory(walk_t *w)
{
#ifdef _WIN32
    // Keep the verified directory open while listing it and visiting its children.
    HANDLE dir = CreateFileA(w->dir, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                             FILE_SHARE_READ, NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                             NULL);
    if (dir == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    BY_HANDLE_FILE_INFORMATION info;
    char final[PATH_CAP + 8];
    DWORD length = GetFinalPathNameByHandleA(dir, final, sizeof final, 0);
    int32_t rc = DIV_ERR_INVALID;
    if (GetFileInformationByHandle(dir, &info) &&
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        length && length < sizeof final) {
        const char *resolved = win_path_unprefix(final);
        if (div_path_inside(w->layer->root, resolved)) {
            walk_t pinned = *w;
            pinned.dir = resolved;
            rc = div_fs_list(resolved, collect, &pinned);
        }
    }
    if (!CloseHandle(dir) && !rc) rc = DIV_ERR_INTERNAL;
    return rc;
#else
    int scan_fd = openat(w->dir_fd, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (scan_fd < 0) return DIV_ERR_INVALID;
    DIR *scan = fdopendir(scan_fd);
    if (!scan) {
        close(scan_fd);
        return DIV_ERR_INVALID;
    }
    return list_open_directory(scan, collect, w);
#endif
}

static int32_t collect(const char *name, void *context)
{
    const walk_t *w = context;
    char path[PATH_CAP], rel[PATH_CAP];
    if (strchr(name, '\\') || div_path_join(w->dir, name, path) ||
        div_path_join(w->relative, name, rel)) return DIV_OK;
#ifdef _WIN32
    div_fs_kind_t kind = div_fs_kind(path);
    if (kind == DIV_FS_MISSING) return DIV_OK;
#else
    struct stat st;
    div_fs_kind_t kind = DIV_FS_ERROR;
    if (fstatat(w->dir_fd, name, &st, AT_SYMLINK_NOFOLLOW)) {
        if (errno == ENOENT || errno == ENOTDIR) return DIV_OK;
    } else if (S_ISDIR(st.st_mode)) kind = DIV_FS_DIR;
    else if (S_ISREG(st.st_mode)) kind = DIV_FS_FILE;
    else if (S_ISLNK(st.st_mode)) kind = DIV_FS_LINK;
    else kind = DIV_FS_OTHER;
#endif
    catalog_t *c = w->catalog;
    if (c->count == c->capacity) {
        if (c->capacity > SIZE_MAX / sizeof(file_t) / 2) return DIV_ERR_BOUNDS;
        size_t cap = c->capacity ? c->capacity * 2 : 128;
        file_t *files = realloc(c->files, cap * sizeof *files);
        if (!files) return DIV_ERR_INTERNAL;
        c->files = files;
        c->capacity = cap;
    }
    file_t *f = &c->files[c->count];
    if (!catalog_key(rel, strlen(rel), f->path)) {
        strcpy(f->orig_relpath, rel);
        f->layer = w->layer;
        f->kind = kind;
        ++c->count;
    }
    if (kind != DIV_FS_DIR) return DIV_OK;
    if (w->depth >= 64) return DIV_ERR_BOUNDS;
    walk_t child = {.catalog = w->catalog, .layer = w->layer, .dir = path,
                    .relative = rel, .depth = w->depth + 1};
#ifdef _WIN32
    return collect_directory(&child);
#else
    child.dir_fd = open_layer_directory(w->dir_fd, name);
    if (child.dir_fd < 0) return DIV_ERR_INVALID;
    int32_t rc = collect_directory(&child);
    if (close(child.dir_fd) && !rc) rc = DIV_ERR_INTERNAL;
    return rc;
#endif
}

// Both pointers refer to slots in the same layer array.
static bool wins(const div_vfs_layer_t *a, const div_vfs_layer_t *b)
{
    return a->priority != b->priority ? a->priority > b->priority : a > b;
}

static int compare_path_layer(const file_t *file, const char *path,
                              const div_vfs_layer_t *layer)
{
    int cmp = strcmp(file->path, path);
    if (cmp || file->layer == layer) return cmp;
    return wins(file->layer, layer) ? -1 : 1;
}

static int compare_files(const void *a, const void *b)
{
    const file_t *x = a, *y = b;
    int cmp = compare_path_layer(x, y->path, y->layer);
    return cmp ? cmp : strcmp(x->orig_relpath, y->orig_relpath);
}

// A false return with a non-missing kind means an intermediate entry blocked lookup.
static bool catalog_find_in_layer(const catalog_t *c, const div_vfs_layer_t *layer,
                                  const char *orig_relpath, div_fs_kind_t *out_kind)
{
    char folded[PATH_CAP];
    const char *parent = NULL;
    size_t parent_length = 0;
    *out_kind = DIV_FS_MISSING;
    for (const char *part = orig_relpath;;) {
        const char *next = strchr(part, '/');
        size_t offset = (size_t)(part - orig_relpath);
        size_t length = next ? (size_t)(next - part) : strlen(part);
        if (catalog_key(orig_relpath, offset + length, folded)) return false;

        size_t lo = 0, hi = c->count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (compare_path_layer(&c->files[mid], folded, layer) < 0) lo = mid + 1;
            else hi = mid;
        }
        const file_t *match = NULL;
        for (size_t i = lo; i < c->count; ++i) {
            const file_t *f = &c->files[i];
            if (f->layer != layer || strcmp(f->path, folded)) break;
            const char *name = f->orig_relpath;
            if (parent) {
                if (strncmp(name, parent, parent_length) || name[parent_length] != '/')
                    continue;
                name += parent_length + 1;
            }
            // Entries in this range are sorted by exact spelling.
            if (!match) match = f;
            if (!strncmp(name, part, length) && !name[length]) {
                match = f;
                break;
            }
        }
        if (!match) return false;
        if (!next || match->kind != DIV_FS_DIR) {
            *out_kind = match->kind;
            return !next;
        }
        parent = match->orig_relpath;
        parent_length = strlen(parent);
        part = next + 1;
    }
}

static void precedence_order(const div_vfs_t *vfs, const div_vfs_layer_t **order);

static int32_t rebuild(div_vfs_t *vfs)
{
    catalog_t c = {0};
    for (size_t i = 0; vfs->layer_count > 1 && i < vfs->layer_count; ++i) {
        const div_vfs_layer_t *layer = &vfs->layers[i];
        walk_t w = {.catalog = &c, .layer = layer, .dir = layer->root, .relative = ""};
#ifdef _WIN32
        int32_t rc = collect_directory(&w);
#else
        w.dir_fd = open_layer_root(layer);
        int32_t rc = w.dir_fd < 0 ? DIV_ERR_INVALID : collect_directory(&w);
        if (w.dir_fd >= 0 && close(w.dir_fd) && !rc) rc = DIV_ERR_INTERNAL;
#endif
        if (rc) {
            free(c.files);
            return rc;
        }
    }
    if (c.count > 1) qsort(c.files, c.count, sizeof(file_t), compare_files);
    vfs->conflict_count = 0;
    vfs->total_conflict_count = 0;
    memset(vfs->layer_conflicts_won, 0, sizeof vfs->layer_conflicts_won);
    memset(vfs->layer_conflicts_lost, 0, sizeof vfs->layer_conflicts_lost);
    const div_vfs_layer_t *order[DIV_VFS_MAX_LAYERS];
    precedence_order(vfs, order);
    for (size_t i = 0; i < c.count;) {
        size_t end = i + 1;
        while (end < c.count && !strcmp(c.files[i].path, c.files[end].path)) ++end;
        const div_vfs_layer_t *first_file_layer = NULL;
        bool multiple_file_layers = false;
        for (size_t k = i; k < end; ++k) {
            if (c.files[k].kind != DIV_FS_FILE) continue;
            if (first_file_layer && c.files[k].layer != first_file_layer) {
                multiple_file_layers = true;
                break;
            }
            first_file_layer = c.files[k].layer;
        }
        if (!multiple_file_layers) {
            i = end;
            continue;
        }
        bool reported[DIV_VFS_MAX_LAYERS][DIV_VFS_MAX_LAYERS] = {{false}};
        for (size_t spelling = i; spelling < end; ++spelling) {
            if (c.files[spelling].kind != DIV_FS_FILE) continue;
            bool seen = false;
            for (size_t k = i; k < spelling; ++k)
                if (c.files[k].kind == DIV_FS_FILE &&
                    !strcmp(c.files[k].orig_relpath, c.files[spelling].orig_relpath)) {
                    seen = true;
                    break;
                }
            if (seen) continue;
            const div_vfs_layer_t *winner = NULL;
            for (size_t j = 0; j < vfs->layer_count; ++j) {
                const div_vfs_layer_t *layer = order[j];
                div_fs_kind_t kind;
                bool found = catalog_find_in_layer(&c, layer,
                                                   c.files[spelling].orig_relpath, &kind);
                if (kind == DIV_FS_MISSING) continue;
                if (!found || kind != DIV_FS_FILE) break;
                if (!winner) {
                    winner = layer;
                    continue;
                }
                size_t winner_index = (size_t)(winner - vfs->layers);
                size_t loser_index = (size_t)(layer - vfs->layers);
                if (reported[winner_index][loser_index]) continue;
                reported[winner_index][loser_index] = true;
                ++vfs->total_conflict_count;
                ++vfs->layer_conflicts_won[winner_index];
                ++vfs->layer_conflicts_lost[loser_index];
                if (vfs->conflict_count == DIV_VFS_MAX_CONFLICTS) continue;
                div_vfs_conflict_t *entry = &vfs->conflicts[vfs->conflict_count++];
                strcpy(entry->relpath, c.files[i].path);
                strcpy(entry->winner_label, winner->label);
                strcpy(entry->overridden_label, layer->label);
                entry->winner_priority = winner->priority;
                entry->overridden_priority = layer->priority;
                entry->winner_layer_index = winner_index;
                entry->overridden_layer_index = loser_index;
            }
        }
        i = end;
    }
    free(c.files);
    return DIV_OK;
}

void div_vfs_init(div_vfs_t *vfs)
{
    if (vfs) memset(vfs, 0, sizeof *vfs);
}

int32_t div_vfs_mount(div_vfs_t *vfs, const char *root_path,
                      const char *label, int32_t priority, bool is_mod)
{
    if (!vfs || !root_path || !*root_path || !label || !*label) return DIV_ERR_INVALID;
    if (strlen(label) >= DIV_VFS_MAX_LABEL) return DIV_ERR_BOUNDS;
    for (size_t i = 0; i < vfs->layer_count; ++i)
        if (!strcmp(label, vfs->layers[i].label)) return DIV_ERR_DUPLICATE;
    if (vfs->layer_count >= DIV_VFS_MAX_LAYERS) return DIV_ERR_BOUNDS;
    div_vfs_layer_t layer = {.priority = priority, .is_mod = is_mod};
    int32_t rc = div_path_canonical(root_path, layer.root);
    if (rc) return rc;
    if (div_fs_kind(layer.root) != DIV_FS_DIR) return DIV_ERR_INVALID;
    strcpy(layer.label, label);
    vfs->layers[vfs->layer_count++] = layer;
    rc = rebuild(vfs);
    if (rc) --vfs->layer_count;
    return rc;
}

int32_t div_vfs_unmount(div_vfs_t *vfs, const char *label)
{
    if (!vfs || !label) return DIV_ERR_INVALID;
    for (size_t i = 0; i < vfs->layer_count; ++i) {
        div_vfs_layer_t *slot = &vfs->layers[i];
        if (strcmp(slot->label, label)) continue;
        div_vfs_layer_t saved = *slot;
        size_t bytes = (--vfs->layer_count - i) * sizeof *slot;
        memmove(slot, slot + 1, bytes);
        int32_t rc = rebuild(vfs);
        if (rc) {
            memmove(slot + 1, slot, bytes);
            *slot = saved;
            ++vfs->layer_count;
        }
        return rc;
    }
    return DIV_ERR_INVALID;
}

static void precedence_order(const div_vfs_t *vfs, const div_vfs_layer_t **order)
{
    for (size_t i = 0; i < vfs->layer_count; ++i) {
        size_t j = i;
        while (j && wins(&vfs->layers[i], order[j - 1])) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = &vfs->layers[i];
    }
}

int32_t div_vfs_resolve(const div_vfs_t *vfs, const char *rel_path,
                        char *out_abs_path, size_t out_cap,
                        char *out_layer_label, size_t label_cap)
{
    if (!vfs || !rel_path || !out_abs_path) return DIV_ERR_INVALID;
    const div_vfs_layer_t *order[DIV_VFS_MAX_LAYERS];
    precedence_order(vfs, order);
    for (size_t i = 0; i < vfs->layer_count; ++i) {
        const div_vfs_layer_t *layer = order[i];
        char path[PATH_CAP];
        int32_t rc = path_find(layer->root, rel_path, path, true);
        if (rc) return rc;
        if (!*path) continue;
        if (!div_path_inside(layer->root, path) || div_fs_kind(path) != DIV_FS_FILE)
            return DIV_ERR_INVALID;
        if (strlen(path) >= out_cap || (out_layer_label && strlen(layer->label) >= label_cap))
            return DIV_ERR_BOUNDS;
        strcpy(out_abs_path, path);
        if (out_layer_label) strcpy(out_layer_label, layer->label);
        return DIV_OK;
    }
    return DIV_ERR_INVALID;
}

#ifndef _WIN32
static int open_layer_directory(int parent, const char *name)
{
    int fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 && errno == EACCES) {
#ifdef O_PATH
        fd = openat(parent, name, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
#elif defined(O_SEARCH)
        fd = openat(parent, name, O_SEARCH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
#endif
    }
    return fd;
}

static int open_layer_root(const div_vfs_layer_t *layer)
{
    int dir = open_layer_directory(AT_FDCWD, "/");
    if (dir < 0) return -1;
    char root[PATH_CAP];
    strcpy(root, layer->root);
    for (char *part = root + 1; *part;) {
        char *next = strchr(part, '/');
        if (next) *next++ = 0;
        int fd = open_layer_directory(dir, part);
        close(dir);
        if (fd < 0) return -1;
        dir = fd;
        if (!next) break;
        part = next;
    }
    return dir;
}

static int32_t open_layer_file(const div_vfs_layer_t *layer, const char *relative,
                               int *out_fd)
{
    char rel[PATH_CAP];
    int32_t rc = div_path_normalize(relative, strlen(relative), rel, false);
    if (rc) return rc;
    *out_fd = -1;
    int dir = open_layer_root(layer);
    if (dir < 0) return DIV_ERR_INVALID;
    for (char *part = rel; part;) {
        char *next = strchr(part, '/');
        if (next) *next++ = 0;
        int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC |
                    (next ? O_DIRECTORY : O_NONBLOCK);
        int fd = next ? open_layer_directory(dir, part) : openat(dir, part, flags);
        if (fd < 0 && errno == ENOENT) {
            int scan_fd = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            DIR *scan = scan_fd < 0 ? NULL : fdopendir(scan_fd);
            if (!scan) {
                if (scan_fd >= 0) close(scan_fd);
                close(dir);
                return DIV_ERR_INVALID;
            }
            match_t match = {.wanted = part};
            struct dirent *entry;
            errno = 0;
            while ((entry = readdir(scan)) != NULL) match_name(entry->d_name, &match);
            int scan_error = errno;
            if (closedir(scan) || scan_error) {
                close(dir);
                return DIV_ERR_INTERNAL;
            }
            if (*match.best) fd = next ? open_layer_directory(dir, match.best) :
                                      openat(dir, match.best, flags);
            else {
                close(dir);
                return DIV_OK;
            }
        }
        close(dir);
        if (fd < 0) return DIV_ERR_INVALID;
        if (!next) {
            struct stat st;
            if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
                close(fd);
                return DIV_ERR_INVALID;
            }
            *out_fd = fd;
            return DIV_OK;
        }
        dir = fd;
        part = next;
    }
    close(dir);
    return DIV_ERR_INVALID;
}
#endif

int32_t div_vfs_read_file(const div_vfs_t *vfs, const char *rel_path,
                          uint8_t *out_buf, size_t max_bytes, size_t *out_size)
{
    if (!vfs || !rel_path || !out_size || (!out_buf && max_bytes)) return DIV_ERR_INVALID;
    *out_size = 0;
#ifdef _WIN32
    char rel[PATH_CAP], path[PATH_CAP];
    int32_t rc = div_path_normalize(rel_path, strlen(rel_path), rel, false);
    if (rc) return rc;
    const div_vfs_layer_t *order[DIV_VFS_MAX_LAYERS];
    precedence_order(vfs, order);
    HANDLE h = INVALID_HANDLE_VALUE;
    const div_vfs_layer_t *layer = NULL;
    for (size_t i = 0; i < vfs->layer_count; ++i) {
        layer = order[i];
        rc = path_find(layer->root, rel_path, path, true);
        if (rc) return rc;
        if (!*path) continue;
        h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
            return DIV_ERR_INVALID;
    }
    if (h == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    BY_HANDLE_FILE_INFORMATION info;
    char final[PATH_CAP + 8];
    DWORD length = GetFinalPathNameByHandleA(h, final, sizeof final, 0);
    if (!GetFileInformationByHandle(h, &info) || GetFileType(h) != FILE_TYPE_DISK ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !length || length >= sizeof final) {
        CloseHandle(h);
        return DIV_ERR_INVALID;
    }
    const char *resolved = win_path_unprefix(final);
    if (!div_path_inside(layer->root, resolved)) {
        CloseHandle(h);
        return DIV_ERR_INVALID;
    }
    size_t n = 0;
    while (n < max_bytes) {
        size_t remaining = max_bytes - n;
        DWORD chunk = remaining > MAXDWORD ? MAXDWORD : (DWORD)remaining;
        DWORD got;
        if (!ReadFile(h, out_buf + n, chunk, &got, NULL)) {
            rc = DIV_ERR_INTERNAL;
            break;
        }
        if (!got) break;
        n += got;
    }
    if (!rc) {
        uint8_t extra;
        DWORD got;
        if (!ReadFile(h, &extra, 1, &got, NULL)) rc = DIV_ERR_INTERNAL;
        else if (got) rc = DIV_ERR_BOUNDS;
    }
    if (!CloseHandle(h) && !rc) rc = DIV_ERR_INTERNAL;
    if (!rc) *out_size = n;
    return rc;
#else
    const div_vfs_layer_t *order[DIV_VFS_MAX_LAYERS];
    precedence_order(vfs, order);
    int fd = -1;
    int32_t rc = DIV_OK;
    for (size_t i = 0; i < vfs->layer_count; ++i) {
        rc = open_layer_file(order[i], rel_path, &fd);
        if (rc || fd >= 0) break;
    }
    if (rc) return rc;
    if (fd < 0) return DIV_ERR_INVALID;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        return DIV_ERR_INVALID;
    }
    if (st.st_size < 0 || (uintmax_t)st.st_size > max_bytes) {
        close(fd);
        return DIV_ERR_BOUNDS;
    }
    FILE *fp = fdopen(fd, "rb");
    if (!fp) {
        close(fd);
        return DIV_ERR_INVALID;
    }
    size_t n = max_bytes ? fread(out_buf, 1, max_bytes, fp) : 0;
    if (fgetc(fp) != EOF) rc = DIV_ERR_BOUNDS;
    if (ferror(fp)) rc = DIV_ERR_INTERNAL;
    if (fclose(fp) && !rc) rc = DIV_ERR_INTERNAL;
    if (!rc) *out_size = n;
    return rc;
#endif
}

bool div_vfs_exists(const div_vfs_t *vfs, const char *rel_path)
{
    char path[PATH_CAP];
    return div_vfs_resolve(vfs, rel_path, path, sizeof path, NULL, 0) == DIV_OK;
}

size_t div_vfs_conflict_count(const div_vfs_t *vfs)
{
    return vfs ? vfs->conflict_count : 0;
}

int32_t div_vfs_get_conflict(const div_vfs_t *vfs, size_t index,
                             div_vfs_conflict_t *out_conflict)
{
    if (!vfs || !out_conflict) return DIV_ERR_INVALID;
    if (index >= vfs->conflict_count) return DIV_ERR_BOUNDS;
    *out_conflict = vfs->conflicts[index];
    return DIV_OK;
}

static void hash_le32(div_sha256_ctx_t *ctx, uint32_t value)
{
    uint8_t bytes[4];
    for (unsigned i = 0; i < 4; ++i) bytes[i] = (uint8_t)(value >> (8 * i));
    div_sha256_update(ctx, bytes, sizeof bytes);
}

int32_t div_vfs_digest(const div_vfs_t *vfs, div_sha256_t *out_digest)
{
    if (!vfs || !out_digest) return DIV_ERR_INVALID;
    const div_vfs_layer_t *order[DIV_VFS_MAX_LAYERS];
    precedence_order(vfs, order);
    div_sha256_ctx_t ctx;
    div_sha256_init(&ctx);
    hash_le32(&ctx, (uint32_t)vfs->layer_count);
    for (size_t i = 0; i < vfs->layer_count; ++i) {
        // Hash weakest to strongest to retain the digest format for distinct priorities.
        const div_vfs_layer_t *layer = order[vfs->layer_count - 1 - i];
        uint8_t mod = layer->is_mod;
        size_t len = strlen(layer->label);
        hash_le32(&ctx, (uint32_t)layer->priority);
        div_sha256_update(&ctx, &mod, 1);
        hash_le32(&ctx, (uint32_t)len);
        div_sha256_update(&ctx, (const uint8_t *)layer->label, len);
    }
    div_sha256_final(&ctx, out_digest);
    return DIV_OK;
}
