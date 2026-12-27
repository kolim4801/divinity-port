#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#endif
#include "divinity/editor.h"
#include <errno.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <fcntl.h>
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#define JSON_MAX (DIV_EDITOR_MAX_DELTAS * (DIV_EDITOR_TEXT_MAX * 6u + 512u) + 128u)

static size_t bounded_len(const char *s, size_t max)
{
    size_t n = 0;
    if (s != NULL) while (n < max && s[n] != '\0') ++n;
    return n;
}
static int separator(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}
static int safe_path(const char *s)
{
    size_t n = bounded_len(s, DIV_EDITOR_PATH_MAX), i = 0;
    if (s == NULL || n == 0 || n >= DIV_EDITOR_PATH_MAX) return 0;
    while (i < n) {
        size_t start;
        while (i < n && separator(s[i])) ++i;
        start = i;
        while (i < n && !separator(s[i])) ++i;
        if (i - start == 2 && s[start] == '.' && s[start + 1] == '.') return 0;
    }
    return 1;
}
static int normalize(const char *path, char *out, size_t cap)
{
    char input[DIV_EDITOR_PATH_MAX * 2u], cwd[DIV_EDITOR_PATH_MAX];
    size_t n = 0, i = 0, len;
#ifdef _WIN32
    (void)cwd;
    { DWORD count = GetFullPathNameA(path, (DWORD)sizeof input, input, NULL);
      if (count == 0 || count >= sizeof input) return 0; }
#else
    if (path[0] == '/') {
        if (snprintf(input, sizeof input, "%s", path) >= (int)sizeof input) return 0;
    } else {
        if (!getcwd(cwd, sizeof cwd)) return 0;
        if (snprintf(input, sizeof input, "%s/%s", cwd, path) >= (int)sizeof input) return 0;
    }
#endif
    len = strlen(input);
#ifdef _WIN32
    if (len >= 2 && separator(input[0]) && separator(input[1])) {
        if (cap < 3) return 0;
        out[n++] = '/'; out[n++] = '/'; i = 2;
    }
    if (len >= 2 && input[1] == ':') {
        if (cap < 3) return 0;
        out[n++] = input[0];
        out[n++] = ':'; i = 2;
    }
#endif
    if (n + 1 >= cap) return 0;
    if (n == 0 || out[n - 1] != '/') out[n++] = '/';
    while (i < len) {
        size_t start, k;
        while (i < len && separator(input[i])) ++i;
        start = i;
        while (i < len && !separator(input[i])) ++i;
        if (i == start || (i - start == 1 && input[start] == '.')) continue;
        if (i - start == 2 && input[start] == '.' && input[start + 1] == '.') {
            if (n > 1) { --n; while (n > 1 && out[n - 1] != '/') --n; }
            continue;
        }
        if (n > 0 && out[n - 1] != '/') { if (n + 1 >= cap) return 0; out[n++] = '/'; }
        if (n + i - start >= cap) return 0;
        for (k = start; k < i; ++k) {
            out[n++] = input[k];
        }
    }
    if (n > 1 && out[n - 1] == '/'
#ifdef _WIN32
        && !(n == 3 && out[1] == ':')
#endif
    ) --n;
#ifdef _WIN32
    if (n == 6 && out[0] == '/' && out[1] == '/' && out[2] == '?' &&
        out[3] == '/' && out[5] == ':' && len >= 7 && separator(input[6])) {
        if (n + 1 >= cap) return 0;
        out[n++] = '/';
    }
#endif
    out[n] = '\0';
    return 1;
}
#ifndef _WIN32
static int no_symlink_components(const char *path)
{
    char p[DIV_EDITOR_PATH_MAX * 2u];
    size_t i, n = strlen(path);
    struct stat st;
    if (n >= sizeof p) return 0;
    memcpy(p, path, n + 1);
    for (i = 1; i <= n; ++i) if (p[i] == '/' || p[i] == '\0') {
        char c = p[i]; p[i] = '\0';
        if (lstat(p, &st) == 0) { if (!S_ISDIR(st.st_mode)) return 0; }
        else if (errno != ENOENT) return 0;
        p[i] = c;
    }
    return 1;
}
static int no_symlink_tree(const char *path)
{
    struct stat st;
    DIR *dir;
    struct dirent *entry;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (S_ISLNK(st.st_mode)) return 0;
    if (!S_ISDIR(st.st_mode)) return 1;
    dir = opendir(path);
    if (dir == NULL) return 0;
    for (;;) {
        char child[DIV_EDITOR_PATH_MAX * 2u];
        int written;
        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) break;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        written = snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
        if (written < 0 || (size_t)written >= sizeof child || !no_symlink_tree(child)) { closedir(dir); return 0; }
    }
    if (errno != 0) { closedir(dir); return 0; }
    return closedir(dir) == 0;
}
static int canonical_prefix(char *path, size_t cap)
{
    char probe[DIV_EDITOR_PATH_MAX * 2u], resolved[DIV_EDITOR_PATH_MAX * 2u];
    size_t cut = strlen(path);
    if (cut >= sizeof probe) return 0;
    memcpy(probe, path, cut + 1);
    for (;;) {
        char *r = realpath(probe, NULL);
        if (r != NULL) {
            int written = snprintf(resolved, sizeof resolved, "%s%s", r, path + cut);
            free(r);
            if (written < 0 || (size_t)written >= sizeof resolved || (size_t)written >= cap) return 0;
            memcpy(path, resolved, (size_t)written + 1);
            return 1;
        }
        if (errno != ENOENT && errno != ENOTDIR) return 0;
        while (cut > 1 && probe[cut - 1] != '/') --cut;
        if (cut <= 1) { cut = 1; probe[1] = '\0'; }
        else { --cut; probe[cut] = '\0'; }
        if (cut == 1 && strcmp(probe, "/") != 0) return 0;
        if (cut == 1) {
            char *r2 = realpath(probe, NULL);
            int written;
            if (r2 == NULL) return 0;
            written = snprintf(resolved, sizeof resolved, "%s%s", r2, path + cut);
            free(r2);
            if (written < 0 || (size_t)written >= sizeof resolved || (size_t)written >= cap) return 0;
            memcpy(path, resolved, (size_t)written + 1);
            return 1;
        }
    }
}
#endif
#ifdef _WIN32
static int check_dir_components_win(const char *path, int create)
{
    char p[DIV_EDITOR_PATH_MAX * 2u];
    size_t n = strlen(path), i, first = 1;
    if (n >= sizeof p) return 0;
    memcpy(p, path, n + 1);
    if (n >= 3 && p[1] == ':' && separator(p[2])) {
        first = 3;
    } else if (n >= 2 && separator(p[0]) && separator(p[1])) {
        first = 2;
        while (first < n && !separator(p[first])) ++first;
        if (first == 2 || first == n) return 0;
        ++first;
        while (first < n && !separator(p[first])) ++first;
        if (separator(p[first - 1])) return 0;
        if (first < n) ++first;
    }
    for (i = first; i <= n; ++i) if (separator(p[i]) || p[i] == '\0') {
        char c = p[i];
        DWORD attr;
        p[i] = '\0';
        attr = GetFileAttributesA(p);
        if (attr == INVALID_FILE_ATTRIBUTES) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return 0;
            if (create) {
                if (i == first || (!CreateDirectoryA(p, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)) return 0;
                attr = GetFileAttributesA(p);
                if (attr == INVALID_FILE_ATTRIBUTES) return 0;
            }
        }
        if (attr != INVALID_FILE_ATTRIBUTES &&
            (!(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT))) return 0;
        p[i] = c;
    }
    return 1;
}
static int final_handle_path(HANDLE h, char *out, size_t cap)
{
    char resolved[DIV_EDITOR_PATH_MAX * 2u];
    DWORD n = GetFinalPathNameByHandleA(h, resolved, (DWORD)sizeof resolved, FILE_NAME_NORMALIZED);
    if (n == 0 || n >= sizeof resolved || strncmp(resolved, "\\\\?\\", 4) != 0) return 0;
    if (strncmp(resolved + 4, "UNC\\", 4) == 0) {
        char unc[sizeof resolved];
        int written = snprintf(unc, sizeof unc, "\\\\%s", resolved + 8);
        return written >= 0 && (size_t)written < sizeof unc && normalize(unc, out, cap);
    }
    return normalize(resolved + 4, out, cap);
}
static int final_path(const char *path, char *out, size_t cap)
{
    HANDLE h = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    int ok;
    if (h == INVALID_HANDLE_VALUE) return 0;
    ok = final_handle_path(h, out, cap);
    CloseHandle(h);
    return ok;
}
static int canonical_prefix_win(char *path, size_t cap)
{
    char probe[DIV_EDITOR_PATH_MAX * 2u], resolved[DIV_EDITOR_PATH_MAX * 2u];
    size_t cut = strlen(path);
    if (cut >= sizeof probe) return 0;
    memcpy(probe, path, cut + 1);
    for (;;) {
        HANDLE h = CreateFileA(probe, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            int ok = final_handle_path(h, resolved, sizeof resolved);
            int written;
            CloseHandle(h);
            if (!ok) return 0;
            written = snprintf(probe, sizeof probe, "%s%s%s", resolved,
                               cut > 0 && path[cut - 1] == '/' && path[cut] != '\0' ? "/" : "",
                               path + cut);
            if (written < 0 || (size_t)written >= sizeof probe || (size_t)written >= cap) return 0;
            memcpy(path, probe, (size_t)written + 1);
            return 1;
        }
        { DWORD error = GetLastError();
          if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return 0; }
        if (cut == 3 && probe[1] == ':' && probe[2] == '/') return 0;
        while (cut > 0 && probe[cut - 1] != '/') --cut;
        if (cut == 0) return 0;
        if (cut == 3 && probe[1] == ':') {
            probe[cut] = '\0';
        } else {
            --cut;
            if (cut == 0) return 0;
            probe[cut] = '\0';
        }
    }
}
#endif
static int contains_path(const char *parent, const char *child)
{
    size_t n = strlen(parent);
    return
#ifdef _WIN32
        _strnicmp(parent, child, n) == 0 &&
#else
        strncmp(parent, child, n) == 0 &&
#endif
        (child[n] == '\0' || (n > 0 && parent[n - 1] == '/') || child[n] == '/');
}
div_status_t div_editor_validate_path(const char *workspace_dir, const char *game_root)
{
    char work[DIV_EDITOR_PATH_MAX * 2u], game[DIV_EDITOR_PATH_MAX * 2u];
    if (!safe_path(workspace_dir) || !normalize(workspace_dir, work, sizeof work)) return DIV_ERR_INVALID;
#ifndef _WIN32
    if (!no_symlink_components(work) || !no_symlink_tree(work)) return DIV_ERR_INVALID;
#else
    if (!check_dir_components_win(work, 0)) return DIV_ERR_INVALID;
#endif
    if (game_root != NULL && game_root[0] != '\0') {
        if (bounded_len(game_root, DIV_EDITOR_PATH_MAX) >= DIV_EDITOR_PATH_MAX) return DIV_ERR_INVALID;
#ifndef _WIN32
        {
            char raw[DIV_EDITOR_PATH_MAX * 2u], cwd[DIV_EDITOR_PATH_MAX];
            int n;
            if (game_root[0] == '/') n = snprintf(raw, sizeof raw, "%s", game_root);
            else {
                if (!getcwd(cwd, sizeof cwd)) return DIV_ERR_INVALID;
                n = snprintf(raw, sizeof raw, "%s/%s", cwd, game_root);
            }
            if (n < 0 || (size_t)n >= sizeof raw || !canonical_prefix(raw, sizeof raw) ||
                !normalize(raw, game, sizeof game) || !canonical_prefix(work, sizeof work)) return DIV_ERR_INVALID;
        }
#else
        if (!final_path(game_root, game, sizeof game)) return DIV_ERR_INVALID;
        if (!canonical_prefix_win(work, sizeof work)) return DIV_ERR_INVALID;
#endif
        if (contains_path(work, game) || contains_path(game, work)) return DIV_ERR_INVALID;
    }
    return DIV_OK;
}
#ifdef _WIN32
static int make_dir(const char *path)
{
    struct stat st;
    if (_mkdir(path) == 0) return 1;
    return errno == EEXIST && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
#else
static div_status_t open_dir_path(const char *path, int create, int *out)
{
    char copy[DIV_EDITOR_PATH_MAX], *part, *save = NULL;
    const int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int fd;

    memcpy(copy, path, strlen(path) + 1);
    fd = open("/", flags);
    if (fd < 0) return DIV_ERR_INTERNAL;
    for (part = strtok_r(copy, "/", &save); part != NULL; part = strtok_r(NULL, "/", &save)) {
        int next = openat(fd, part, flags);
        if (next < 0 && errno == ENOENT && create) {
            if (mkdirat(fd, part, 0777) != 0 && errno != EEXIST) {
                close(fd);
                return DIV_ERR_INTERNAL;
            }
            next = openat(fd, part, flags);
        }
        close(fd);
        if (next < 0) return DIV_ERR_INVALID;
        fd = next;
    }
    *out = fd;
    return DIV_OK;
}
#endif
div_status_t div_editor_init(div_editor_workspace_t *ws, const char *workspace_dir, const char *game_root)
{
    div_status_t status;
    char work[DIV_EDITOR_PATH_MAX], game[DIV_EDITOR_PATH_MAX];
    if (ws == NULL) return DIV_ERR_INVALID;
    status = div_editor_validate_path(workspace_dir, game_root);
    if (status != DIV_OK) return status;
    if (!normalize(workspace_dir, work, sizeof work)) return DIV_ERR_INVALID;
    game[0] = '\0';
    if (game_root != NULL && game_root[0] != '\0') {
#ifdef _WIN32
        if (!final_path(game_root, game, sizeof game)) return DIV_ERR_INVALID;
#else
        char *resolved = realpath(game_root, NULL);
        if (resolved == NULL) return DIV_ERR_INVALID;
        if (strlen(resolved) >= sizeof game) { free(resolved); return DIV_ERR_INVALID; }
        memcpy(game, resolved, strlen(resolved) + 1);
        free(resolved);
#endif
    }
#ifdef _WIN32
    if (!check_dir_components_win(work, 1)) return DIV_ERR_INTERNAL;
    { char resolved[sizeof work];
      if (!final_path(work, resolved, sizeof resolved)) return DIV_ERR_INVALID;
      memcpy(work, resolved, strlen(resolved) + 1); }
#else
    {
        int fd;
        status = open_dir_path(work, 1, &fd);
        if (status != DIV_OK) return status;
        close(fd);
    }
#endif
    memset(ws, 0, sizeof *ws);
    memcpy(ws->workspace_dir, work, strlen(work) + 1);
    memcpy(ws->game_root, game, strlen(game) + 1);
    ws->initialized = true;
    return DIV_OK;
}
static int safe_id(const char *id)
{
    size_t i, n = bounded_len(id, DIV_EDITOR_ID_MAX);
    if (id == NULL || n == 0 || n >= DIV_EDITOR_ID_MAX) return 0;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
    }
    return 1;
}
static size_t utf8_sequence(const unsigned char *s);
static div_status_t add_delta(div_editor_workspace_t *ws, const char *id, int32_t x, int32_t y, uint32_t flags, const char *text, div_editor_delta_kind_t kind)
{
    uint32_t i;
    size_t n;
    div_editor_delta_t *d;
    if (ws == NULL || !ws->initialized || !safe_id(id)) return DIV_ERR_INVALID;
    n = bounded_len(text, DIV_EDITOR_TEXT_MAX);
    if (n >= DIV_EDITOR_TEXT_MAX) return DIV_ERR_BOUNDS;
    if (text != NULL) {
        size_t pos = 0;
        while (pos < n) {
            size_t count = utf8_sequence((const unsigned char *)text + pos);
            if (count == 0) return DIV_ERR_INVALID;
            pos += count;
        }
    }
    if (ws->delta_count > DIV_EDITOR_MAX_DELTAS) return DIV_ERR_BOUNDS;
    for (i = 0; i < ws->delta_count; ++i) if (!strcmp(ws->deltas[i].id, id)) return DIV_ERR_DUPLICATE;
    if (ws->delta_count == DIV_EDITOR_MAX_DELTAS) return DIV_ERR_BOUNDS;
    d = &ws->deltas[ws->delta_count++];
    memset(d, 0, sizeof *d);
    d->kind = kind; d->x = x; d->y = y; d->flags = flags;
    memcpy(d->id, id, strlen(id) + 1);
    if (text != NULL) memcpy(d->text, text, n + 1);
    return DIV_OK;
}
div_status_t div_editor_add_world_delta(div_editor_workspace_t *ws, const char *id, int32_t x, int32_t y, uint32_t flags, const char *note)
{ return add_delta(ws, id, x, y, flags, note, DIV_EDITOR_DELTA_WORLD); }
div_status_t div_editor_add_dialogue_delta(div_editor_workspace_t *ws, const char *id, uint32_t flags, const char *text)
{ return add_delta(ws, id, 0, 0, flags, text, DIV_EDITOR_DELTA_DIALOGUE); }

static size_t utf8_sequence(const unsigned char *s)
{
    size_t n, i;
    if (s[0] < 0x80) return 1;
    if (s[0] >= 0xc2 && s[0] <= 0xdf) n = 2;
    else if (s[0] >= 0xe0 && s[0] <= 0xef) n = 3;
    else if (s[0] >= 0xf0 && s[0] <= 0xf4) n = 4;
    else return 0;
    for (i = 1; i < n; ++i) if (s[i] == 0 || (s[i] & 0xc0) != 0x80) return 0;
    if ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] >= 0xa0) ||
        (s[0] == 0xf0 && s[1] < 0x90) || (s[0] == 0xf4 && s[1] >= 0x90)) return 0;
    return n;
}
typedef struct { char *buf; size_t cap, len; int invalid; } writer_t;
static void putc_out(writer_t *w, char c) { if (w->buf != NULL && w->len < w->cap) w->buf[w->len] = c; ++w->len; }
static void puts_out(writer_t *w, const char *s) { while (*s) putc_out(w, *s++); }
static void string_out(writer_t *w, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    putc_out(w, '"');
    while (*s) {
        if ((unsigned char)*s >= 0x80) {
            size_t n = utf8_sequence((const unsigned char *)s), i;
            if (n == 0) { w->invalid = 1; return; }
            for (i = 0; i < n; ++i) putc_out(w, *s++);
            continue;
        }
        unsigned char c = (unsigned char)*s++;
        if (c == '"' || c == '\\') { putc_out(w, '\\'); putc_out(w, (char)c); }
        else if (c == '\n' || c == '\r' || c == '\t') { putc_out(w, '\\'); putc_out(w, c == '\n' ? 'n' : c == '\r' ? 'r' : 't'); }
        else if (c < 32) { puts_out(w, "\\u00"); putc_out(w, hex[c >> 4]); putc_out(w, hex[c & 15]); }
        else putc_out(w, (char)c);
    }
    putc_out(w, '"');
}
div_status_t div_editor_serialize_json(const div_editor_workspace_t *ws, char *out_buf, size_t out_cap, size_t *out_len)
{
    writer_t w = {out_buf, out_cap, 0, 0};
    uint32_t i;
    if (ws == NULL || !ws->initialized || (out_buf == NULL && out_cap != 0)) return DIV_ERR_INVALID;
    if (ws->delta_count > DIV_EDITOR_MAX_DELTAS) return DIV_ERR_BOUNDS;
    puts_out(&w, "{\"schema\":\"divinity-editor-overlay-v1\",\"deltas\":[");
    for (i = 0; i < ws->delta_count; ++i) {
        const div_editor_delta_t *d = &ws->deltas[i];
        char nums[128];
        if (!safe_id(d->id) || bounded_len(d->text, sizeof d->text) == sizeof d->text || d->kind > DIV_EDITOR_DELTA_DIALOGUE) return DIV_ERR_INVALID;
        if (i) putc_out(&w, ',');
        puts_out(&w, "{\"kind\":"); string_out(&w, d->kind == DIV_EDITOR_DELTA_WORLD ? "world" : "dialogue");
        puts_out(&w, ",\"id\":"); string_out(&w, d->id);
        (void)snprintf(nums, sizeof nums, ",\"x\":%" PRId32 ",\"y\":%" PRId32 ",\"flags\":%" PRIu32 ",\"text\":", d->x, d->y, d->flags);
        puts_out(&w, nums); string_out(&w, d->text); putc_out(&w, '}');
    }
    puts_out(&w, "]}");
    if (w.invalid) return DIV_ERR_INVALID;
    if (out_len != NULL) *out_len = w.len;
    if (out_buf == NULL) return DIV_OK;
    if (w.len >= out_cap) return DIV_ERR_BOUNDS;
    out_buf[w.len] = '\0';
    return DIV_OK;
}

typedef struct { const char *s; size_t n, pos; } parser_t;
static void white(parser_t *p) { while (p->pos < p->n && (p->s[p->pos] == ' ' || p->s[p->pos] == '\n' || p->s[p->pos] == '\r' || p->s[p->pos] == '\t')) ++p->pos; }
static int token(parser_t *p, char c) { white(p); if (p->pos == p->n || p->s[p->pos] != c) return 0; ++p->pos; return 1; }
static int hexval(char c) { if (c >= '0' && c <= '9') return c - '0'; if (c >= 'a' && c <= 'f') return c - 'a' + 10; if (c >= 'A' && c <= 'F') return c - 'A' + 10; return -1; }
static int parse_string(parser_t *p, char *out, size_t cap)
{
    size_t n = 0;
    if (!token(p, '"')) return 0;
    while (p->pos < p->n) {
        unsigned char c = (unsigned char)p->s[p->pos++];
        if (c == '"') {
            size_t i = 0;
            if (n >= cap) return 0;
            out[n] = '\0';
            while (i < n) { size_t count = utf8_sequence((const unsigned char *)out + i); if (!count) return 0; i += count; }
            return 1;
        }
        if (c < 32) return 0;
        if (c == '\\') {
            int v = 0, k;
            if (p->pos == p->n) return 0;
            c = (unsigned char)p->s[p->pos++];
            if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
            else if (c == 'b') c = '\b'; else if (c == 'f') c = '\f';
            else if (c == 'u') {
                for (k = 0; k < 4; ++k) { int h; if (p->pos == p->n || (h = hexval(p->s[p->pos++])) < 0) return 0; v = v * 16 + h; }
                if (v >= 0xd800 && v <= 0xdbff) {
                    int low = 0;
                    if (p->n - p->pos < 6 || p->s[p->pos] != '\\' || p->s[p->pos + 1] != 'u') return 0;
                    p->pos += 2;
                    for (k = 0; k < 4; ++k) { int h = hexval(p->s[p->pos++]); if (h < 0) return 0; low = low * 16 + h; }
                    if (low < 0xdc00 || low > 0xdfff) return 0;
                    v = 0x10000 + (v - 0xd800) * 0x400 + low - 0xdc00;
                } else if (v >= 0xdc00 && v <= 0xdfff) return 0;
                if (v == 0) return 0;
                if (v > 127) {
                    size_t bytes = v < 0x800 ? 2u : v < 0x10000 ? 3u : 4u, j;
                    if (bytes >= cap - n) return 0;
                    for (j = bytes - 1; j > 0; --j) { out[n + j] = (char)(0x80 | (v & 0x3f)); v >>= 6; }
                    out[n] = (char)((bytes == 2 ? 0xc0 : bytes == 3 ? 0xe0 : 0xf0) | v);
                    n += bytes;
                    continue;
                }
                c = (unsigned char)v;
            } else if (c != '"' && c != '\\' && c != '/') return 0;
        }
        if (n + 1 >= cap) return 0;
        out[n++] = (char)c;
    }
    return 0;
}
static int number(parser_t *p, int64_t min, int64_t max, int64_t *out)
{
    uint64_t value = 0, limit;
    int neg = 0;
    white(p);
    if (p->pos < p->n && p->s[p->pos] == '-') { neg = 1; ++p->pos; }
    if (p->pos == p->n || p->s[p->pos] < '0' || p->s[p->pos] > '9') return 0;
    if (p->s[p->pos] == '0' && p->pos + 1 < p->n && p->s[p->pos + 1] >= '0' && p->s[p->pos + 1] <= '9') return 0;
    limit = neg ? (uint64_t)(-min) : (uint64_t)max;
    while (p->pos < p->n && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') {
        unsigned digit = (unsigned)(p->s[p->pos++] - '0');
        if (value > (limit - digit) / 10u || digit > limit) return 0;
        value = value * 10u + digit;
    }
    *out = neg ? -(int64_t)value : (int64_t)value;
    return *out >= min && *out <= max;
}
static int parse_delta(parser_t *p, div_editor_delta_t *d)
{
    unsigned seen = 0;
    char key[32], kind[32];
    memset(d, 0, sizeof *d);
    if (!token(p, '{')) return 0;
    do {
        unsigned bit;
        int64_t v;
        if (!parse_string(p, key, sizeof key) || !token(p, ':')) return 0;
        if (!strcmp(key, "kind")) { bit = 1; if (!parse_string(p, kind, sizeof kind)) return 0; if (!strcmp(kind, "world")) d->kind = DIV_EDITOR_DELTA_WORLD; else if (!strcmp(kind, "dialogue")) d->kind = DIV_EDITOR_DELTA_DIALOGUE; else return 0; }
        else if (!strcmp(key, "id")) { bit = 2; if (!parse_string(p, d->id, sizeof d->id) || !safe_id(d->id)) return 0; }
        else if (!strcmp(key, "x")) { bit = 4; if (!number(p, INT32_MIN, INT32_MAX, &v)) return 0; d->x = (int32_t)v; }
        else if (!strcmp(key, "y")) { bit = 8; if (!number(p, INT32_MIN, INT32_MAX, &v)) return 0; d->y = (int32_t)v; }
        else if (!strcmp(key, "flags")) { bit = 16; if (!number(p, 0, UINT32_MAX, &v)) return 0; d->flags = (uint32_t)v; }
        else if (!strcmp(key, "text")) { bit = 32; if (!parse_string(p, d->text, sizeof d->text)) return 0; }
        else return 0;
        if (seen & bit) return 0;
        seen |= bit;
        white(p);
        if (p->pos < p->n && p->s[p->pos] == ',') { ++p->pos; continue; }
        break;
    } while (1);
    return seen == 63 && token(p, '}');
}
div_status_t div_editor_load_json(div_editor_workspace_t *ws, const char *json, size_t len)
{
    parser_t p = {json, len, 0};
    div_editor_delta_t *items;
    uint32_t count = 0, i;
    unsigned seen = 0;
    char key[32], schema[64];
    div_status_t result = DIV_ERR_INVALID;
    if (ws == NULL || !ws->initialized || json == NULL || len > JSON_MAX) return DIV_ERR_INVALID;
    items = malloc(sizeof ws->deltas);
    if (items == NULL) return DIV_ERR_INTERNAL;
    if (!token(&p, '{')) goto done;
    do {
        unsigned bit;
        if (!parse_string(&p, key, sizeof key) || !token(&p, ':')) goto done;
        if (!strcmp(key, "schema")) {
            bit = 1;
            if (!parse_string(&p, schema, sizeof schema) || strcmp(schema, "divinity-editor-overlay-v1")) goto done;
        } else if (!strcmp(key, "deltas")) {
            bit = 2;
            if (!token(&p, '[')) goto done;
            white(&p);
            if (p.pos < p.n && p.s[p.pos] != ']') for (;;) {
                if (count == DIV_EDITOR_MAX_DELTAS) { result = DIV_ERR_BOUNDS; goto done; }
                if (!parse_delta(&p, &items[count])) goto done;
                for (i = 0; i < count; ++i) if (!strcmp(items[i].id, items[count].id)) { result = DIV_ERR_DUPLICATE; goto done; }
                ++count; white(&p);
                if (p.pos < p.n && p.s[p.pos] == ',') { ++p.pos; continue; }
                break;
            }
            if (!token(&p, ']')) goto done;
        } else goto done;
        if (seen & bit) goto done;
        seen |= bit; white(&p);
        if (p.pos < p.n && p.s[p.pos] == ',') { ++p.pos; continue; }
        break;
    } while (1);
    if (seen != 3 || !token(&p, '}')) goto done;
    white(&p);
    if (p.pos != p.n) goto done;
    memset(ws->deltas, 0, sizeof ws->deltas);
    memcpy(ws->deltas, items, count * sizeof *items);
    ws->delta_count = count;
    result = DIV_OK;
done:
    free(items);
    return result;
}
static int filename_ok(const char *name)
{
    size_t n = bounded_len(name, DIV_EDITOR_PATH_MAX);
    return name != NULL && n > 0 && n < DIV_EDITOR_PATH_MAX && strchr(name, '/') == NULL && strchr(name, '\\') == NULL && strstr(name, "..") == NULL && strcmp(name, ".") != 0;
}
#ifdef _WIN32
static div_status_t file_path(const div_editor_workspace_t *ws, const char *name, int exported, char *path, size_t cap)
{
    char dir[DIV_EDITOR_PATH_MAX * 2u];
    int n;
    if (ws == NULL || !ws->initialized || !filename_ok(name)) return DIV_ERR_INVALID;
    if (div_editor_validate_path(ws->workspace_dir, ws->game_root) != DIV_OK) return DIV_ERR_INVALID;
    n = snprintf(dir, sizeof dir, "%s%s", ws->workspace_dir, exported ? "/exports" : "");
    if (n < 0 || (size_t)n >= sizeof dir) return DIV_ERR_BOUNDS;
    if (exported && !make_dir(dir)) return DIV_ERR_INTERNAL;
#ifndef _WIN32
    if (!no_symlink_components(dir)) return DIV_ERR_INVALID;
#else
    if (!check_dir_components_win(dir, 0)) return DIV_ERR_INVALID;
#endif
    n = snprintf(path, cap, "%s/%s", dir, name);
    if (n < 0 || (size_t)n >= cap) return DIV_ERR_BOUNDS;
    return DIV_OK;
}
#else
static div_status_t overlay_dir(const div_editor_workspace_t *ws, const char *name, int exported, int *out)
{
    int fd, next;
    div_status_t st;
    if (ws == NULL || !ws->initialized || !filename_ok(name) ||
        div_editor_validate_path(ws->workspace_dir, ws->game_root) != DIV_OK ||
        bounded_len(ws->workspace_dir, sizeof ws->workspace_dir) >= sizeof ws->workspace_dir ||
        ws->workspace_dir[0] != '/') return DIV_ERR_INVALID;
    st = open_dir_path(ws->workspace_dir, 0, &fd);
    if (st != DIV_OK) return st;
    if (exported) {
        if (mkdirat(fd, "exports", 0777) != 0 && errno != EEXIST) { close(fd); return DIV_ERR_INTERNAL; }
        next = openat(fd, "exports", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(fd);
        if (next < 0) return DIV_ERR_INVALID;
        fd = next;
    }
    *out = fd;
    return DIV_OK;
}
static int target_at_ok(int dirfd, const char *name)
{
    struct stat st;
    if (fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT;
    return S_ISREG(st.st_mode) && st.st_nlink <= 1;
}
#endif
#ifdef _WIN32
static div_status_t open_overlay(const div_editor_workspace_t *ws, const char *name,
                                 int exported, int writing, HANDLE *out)
{
    char path[DIV_EDITOR_PATH_MAX * 3u], root[DIV_EDITOR_PATH_MAX * 2u], actual[DIV_EDITOR_PATH_MAX * 2u];
    HANDLE dir, file;
    BY_HANDLE_FILE_INFORMATION info;
    div_status_t st = file_path(ws, name, exported, path, sizeof path);
    if (st != DIV_OK) return st;
    dir = CreateFileA(ws->workspace_dir, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (dir == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    if (!GetFileInformationByHandle(dir, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !final_handle_path(dir, root, sizeof root) ||
        _stricmp(root, ws->workspace_dir) != 0) {
        CloseHandle(dir);
        return DIV_ERR_INVALID;
    }
    file = CreateFileA(path, writing ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ,
                       NULL, writing ? OPEN_ALWAYS : OPEN_EXISTING,
                       FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) { CloseHandle(dir); return DIV_ERR_INTERNAL; }
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        info.nNumberOfLinks > 1 || !final_handle_path(file, actual, sizeof actual) ||
        !contains_path(root, actual) || _stricmp(root, actual) == 0) {
        CloseHandle(file);
        CloseHandle(dir);
        return DIV_ERR_INVALID;
    }
    CloseHandle(dir);
    *out = file;
    return DIV_OK;
}
static div_status_t write_overlay(const div_editor_workspace_t *ws, const char *name, int exported)
{
    HANDLE file = INVALID_HANDLE_VALUE, dir, dest, target;
    char path[DIV_EDITOR_PATH_MAX * 3u], temp[DIV_EDITOR_PATH_MAX * 3u];
    char root[DIV_EDITOR_PATH_MAX * 2u], actual[DIV_EDITOR_PATH_MAX * 2u];
    char dest_path[DIV_EDITOR_PATH_MAX * 2u];
    struct { FILE_RENAME_INFO info; WCHAR extra[DIV_EDITOR_PATH_MAX]; } rename_info;
    BY_HANDLE_FILE_INFORMATION info;
    int wide_len;
    unsigned int attempt;
    char *buf;
    size_t len, offset = 0;
    div_status_t st = file_path(ws, name, exported, path, sizeof path);
    if (st != DIV_OK) return st;
    dir = CreateFileA(ws->workspace_dir, FILE_ADD_FILE | FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (dir == INVALID_HANDLE_VALUE) return DIV_ERR_INVALID;
    if (!GetFileInformationByHandle(dir, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !final_handle_path(dir, root, sizeof root) || _stricmp(root, ws->workspace_dir) != 0) {
        CloseHandle(dir);
        return DIV_ERR_INVALID;
    }
    dest = dir;
    if (exported) {
        size_t root_len = strlen(root);
        int n = snprintf(dest_path, sizeof dest_path, "%s%sexports", root,
                         root_len > 0 && separator(root[root_len - 1]) ? "" : "/");
        if (n < 0 || (size_t)n >= sizeof dest_path) { CloseHandle(dir); return DIV_ERR_BOUNDS; }
        dest = CreateFileA(dest_path, FILE_ADD_FILE | FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (dest == INVALID_HANDLE_VALUE) { CloseHandle(dir); return DIV_ERR_INVALID; }
        if (!GetFileInformationByHandle(dest, &info) ||
            !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            !final_handle_path(dest, actual, sizeof actual) || _stricmp(dest_path, actual) != 0) {
            CloseHandle(dest); CloseHandle(dir); return DIV_ERR_INVALID;
        }
    }
    wide_len = MultiByteToWideChar(CP_ACP, 0, name, -1, rename_info.info.FileName,
                                   DIV_EDITOR_PATH_MAX);
    if (wide_len == 0) {
        if (dest != dir) CloseHandle(dest);
        CloseHandle(dir);
        return DIV_ERR_INVALID;
    }
    st = div_editor_serialize_json(ws, NULL, 0, &len);
    if (st != DIV_OK) { if (dest != dir) CloseHandle(dest); CloseHandle(dir); return st; }
    buf = malloc(len + 1);
    if (buf == NULL) { if (dest != dir) CloseHandle(dest); CloseHandle(dir); return DIV_ERR_INTERNAL; }
    st = div_editor_serialize_json(ws, buf, len + 1, NULL);
    if (st != DIV_OK) { free(buf); if (dest != dir) CloseHandle(dest); CloseHandle(dir); return st; }
    for (attempt = 0; attempt < 100; ++attempt) {
        int n = snprintf(temp, sizeof temp, "%s/.div-editor-%lu-%u.tmp", root,
                         (unsigned long)GetCurrentProcessId(), attempt);
        if (n < 0 || (size_t)n >= sizeof temp) break;
        file = CreateFileA(temp, GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (file != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (file == INVALID_HANDLE_VALUE) { free(buf); if (dest != dir) CloseHandle(dest); CloseHandle(dir); return DIV_ERR_INTERNAL; }
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        info.nNumberOfLinks != 1 || !final_handle_path(file, actual, sizeof actual) ||
        !contains_path(root, actual) || _stricmp(root, actual) == 0) st = DIV_ERR_INVALID;
    while (st == DIV_OK && offset < len) {
        DWORD written = 0;
        DWORD chunk = len - offset > 0xffffffffu ? 0xffffffffu : (DWORD)(len - offset);
        if (!WriteFile(file, buf + offset, chunk, &written, NULL) || written == 0) st = DIV_ERR_INTERNAL;
        else offset += written;
    }
    free(buf);
    if (st == DIV_OK) {
        target = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (target != INVALID_HANDLE_VALUE) {
            if (!GetFileInformationByHandle(target, &info) ||
                (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
                info.nNumberOfLinks > 1 || !final_handle_path(target, actual, sizeof actual) ||
                !contains_path(root, actual) || _stricmp(root, actual) == 0) st = DIV_ERR_INVALID;
            CloseHandle(target);
        } else if (GetLastError() != ERROR_FILE_NOT_FOUND) st = DIV_ERR_INTERNAL;
    }
    if (st == DIV_OK) {
        rename_info.info.ReplaceIfExists = TRUE;
        rename_info.info.RootDirectory = dest;
        rename_info.info.FileNameLength = (DWORD)((wide_len - 1) * sizeof(WCHAR));
        if (!SetFileInformationByHandle(file, FileRenameInfo, &rename_info,
                (DWORD)(offsetof(FILE_RENAME_INFO, FileName) + rename_info.info.FileNameLength)))
            st = DIV_ERR_INTERNAL;
    }
    if (st != DIV_OK) {
        FILE_DISPOSITION_INFO disposition = { TRUE };
        (void)SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof disposition);
    }
    CloseHandle(file);
    if (dest != dir) CloseHandle(dest);
    CloseHandle(dir);
    return st;
}
#else
static div_status_t write_overlay(const div_editor_workspace_t *ws, const char *name, int exported)
{
    char *buf = NULL;
    char stage_dir[64];
    size_t len;
    unsigned int attempt;
    div_status_t st;
    struct stat info;
    FILE *f;
    int dirfd, stage_fd, fd;

    st = overlay_dir(ws, name, exported, &dirfd);
    if (st != DIV_OK) return st;
    st = div_editor_serialize_json(ws, NULL, 0, &len);
    if (st != DIV_OK) goto done;
    buf = malloc(len + 1);
    if (buf == NULL) { st = DIV_ERR_INTERNAL; goto done; }
    st = div_editor_serialize_json(ws, buf, len + 1, NULL);
    if (st != DIV_OK) goto done;

    st = DIV_ERR_INTERNAL;
    for (attempt = 0; attempt < 100; ++attempt) {
        int n = snprintf(stage_dir, sizeof stage_dir, ".div-editor-%ld-%u.stage", (long)getpid(), attempt);
        if (n < 0 || (size_t)n >= sizeof stage_dir) goto done;
        if (strcmp(stage_dir, name) == 0) continue;
        if (mkdirat(dirfd, stage_dir, 0700) == 0) break;
        if (errno != EEXIST) goto done;
    }
    if (attempt == 100) goto done;

    stage_fd = openat(dirfd, stage_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (stage_fd < 0) goto remove_stage;
    if (fstat(stage_fd, &info) != 0) goto close_stage;
    if (info.st_uid != geteuid() || (info.st_mode & 077) != 0) {
        st = DIV_ERR_INVALID;
        goto close_stage;
    }
    fd = openat(stage_fd, "overlay.tmp", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) goto close_stage;

    f = fdopen(fd, "wb");
    if (f == NULL) {
        close(fd);
    } else {
        if (fwrite(buf, 1, len, f) == len && fflush(f) == 0 && fsync(fd) == 0) st = DIV_OK;
        if (fclose(f) != 0) st = DIV_ERR_INTERNAL;
    }
    if (st == DIV_OK && !target_at_ok(dirfd, name)) st = DIV_ERR_INVALID;
    if (st == DIV_OK) {
        if (renameat(stage_fd, "overlay.tmp", dirfd, name) != 0) st = DIV_ERR_INTERNAL;
        else if (fsync(dirfd) != 0 && errno != EINVAL && errno != EROFS) st = DIV_ERR_INTERNAL;
    }
    if (st != DIV_OK) unlinkat(stage_fd, "overlay.tmp", 0);

close_stage:
    close(stage_fd);
remove_stage:
    unlinkat(dirfd, stage_dir, AT_REMOVEDIR);
done:
    free(buf);
    close(dirfd);
    return st;
}
#endif
div_status_t div_editor_save_overlay(const div_editor_workspace_t *ws, const char *filename)
{ return write_overlay(ws, filename, 0); }
div_status_t div_editor_export_deltas(const div_editor_workspace_t *ws, const char *export_filename)
{ return write_overlay(ws, export_filename, 1); }
div_status_t div_editor_load_overlay(div_editor_workspace_t *ws, const char *filename)
{
    char *buf;
    size_t n;
    div_status_t st;
#ifdef _WIN32
    HANDLE file;
    DWORD count = 0;
    st = open_overlay(ws, filename, 0, 0, &file);
    if (st != DIV_OK) return st;
    buf = malloc(JSON_MAX + 1u);
    if (buf == NULL) { CloseHandle(file); return DIV_ERR_INTERNAL; }
    n = 0;
    while (n < JSON_MAX + 1u) {
        DWORD chunk = (DWORD)(JSON_MAX + 1u - n);
        if (!ReadFile(file, buf + n, chunk, &count, NULL)) { st = DIV_ERR_INTERNAL; break; }
        if (count == 0) break;
        n += count;
    }
    if (st == DIV_OK) st = n > JSON_MAX ? DIV_ERR_BOUNDS : div_editor_load_json(ws, buf, n);
    if (!CloseHandle(file) && st == DIV_OK) st = DIV_ERR_INTERNAL;
#else
    FILE *f;
    int dirfd, fd;
    struct stat info;
    st = overlay_dir(ws, filename, 0, &dirfd);
    if (st != DIV_OK) return st;
    fd = openat(dirfd, filename, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    close(dirfd);
    if (fd < 0) return DIV_ERR_INTERNAL;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink > 1) { close(fd); return DIV_ERR_INVALID; }
    f = fdopen(fd, "rb");
    if (f == NULL) { close(fd); return DIV_ERR_INTERNAL; }
    buf = malloc(JSON_MAX + 1u);
    if (buf == NULL) { fclose(f); return DIV_ERR_INTERNAL; }
    n = fread(buf, 1, JSON_MAX + 1u, f);
    if (ferror(f)) st = DIV_ERR_INTERNAL;
    else if (n > JSON_MAX) st = DIV_ERR_BOUNDS;
    else st = div_editor_load_json(ws, buf, n);
    if (fclose(f) != 0 && st == DIV_OK) st = DIV_ERR_INTERNAL;
#endif
    free(buf);
    return st;
}
