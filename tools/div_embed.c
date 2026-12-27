#ifndef _WIN32
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/xattr.h>
#endif
#else
#include <windows.h>
#include <io.h>
#endif
#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#ifdef __linux__
static int copy_access_acl(int dirfd, const char *name, const struct stat *expected,
                           int staged_fd)
{
    int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;

    struct stat st;
    int result = 0;
    if (fstat(fd, &st) != 0) {
        result = -1;
    } else if (!S_ISREG(st.st_mode) || st.st_dev != expected->st_dev ||
               st.st_ino != expected->st_ino) {
        errno = ESTALE;
        result = -1;
    } else {
        ssize_t size = fgetxattr(fd, "system.posix_acl_access", NULL, 0);
        if (size >= 0) {
            void *acl = malloc(size ? (size_t)size : 1);
            if (!acl) {
                result = -1;
            } else {
                ssize_t got = fgetxattr(fd, "system.posix_acl_access", acl, (size_t)size);
                if (got < 0 || fsetxattr(staged_fd, "system.posix_acl_access",
                                         acl, (size_t)got, 0) != 0)
                    result = -1;
                free(acl);
            }
        } else {
            result = -1;
        }
        if (result && (errno == ENODATA || errno == ENOTSUP || errno == EOPNOTSUPP))
            result = 0;
    }
    int saved_errno = errno;
    if (close(fd) != 0 && !result)
        return -1;
    errno = saved_errno;
    return result;
}
#endif

static int create_temp_at(int dirfd, const char *tag, const char *avoid,
                          mode_t mode, char name[64])
{
    for (unsigned int attempt = 0; attempt < 1024; ++attempt) {
        snprintf(name, 64, ".de.%s.%ld.%u", tag, (long)getpid(), attempt);
        if (avoid && strcasecmp(name, avoid) == 0)
            continue;
        int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    errno = EEXIST;
    return -1;
}

static int detect_umask(int dirfd, mode_t *out_mask)
{
#ifdef __linux__
    FILE *status = fopen("/proc/self/status", "r");
    unsigned int mask;
    char line[256];
    if (status) {
        while (fgets(line, sizeof line, status)) {
            if (sscanf(line, "Umask: %o", &mask) == 1 && mask <= 0777) {
                fclose(status);
                *out_mask = (mode_t)mask;
                return 0;
            }
        }
        fclose(status);
    }
#endif
    char probe_name[64];
    int fd = create_temp_at(dirfd, "probe", NULL, 0666, probe_name);
    if (fd < 0)
        return -1;

    struct stat probe_st;
    int saved_errno = fstat(fd, &probe_st) == 0 ? 0 : errno;
    if (close(fd) != 0 && !saved_errno)
        saved_errno = errno;
    if (unlinkat(dirfd, probe_name, 0) != 0 && !saved_errno)
        saved_errno = errno;
    if (saved_errno) {
        errno = saved_errno;
        return -1;
    }
    *out_mask = 0666 & ~(probe_st.st_mode & 0777);
    return 0;
}
#else
static int same_windows_name(const char *candidate, const char *output)
{
    size_t len = strlen(output);
    while (len && (output[len - 1] == '.' || output[len - 1] == ' '))
        --len;
    return strlen(candidate) == len && _strnicmp(candidate, output, len) == 0;
}

static int windows_file_missing(const char *path)
{
    return GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES &&
           GetLastError() == ERROR_FILE_NOT_FOUND;
}

static int replace_windows_output(const char *out_path, const char *tmp_path,
                                  size_t dir_len, unsigned int tmp_attempt)
{
    char *bak_path = malloc(dir_len + 64);
    if (!bak_path)
        return -1;
    memcpy(bak_path, out_path, dir_len);

    int result = -1;
    for (unsigned int attempt = 0; attempt < 1024; ++attempt) {
        snprintf(bak_path + dir_len, 64, ".de.%lu.%u.%u.bak",
                 (unsigned long)GetCurrentProcessId(), tmp_attempt, attempt);
        if (same_windows_name(bak_path + dir_len, out_path + dir_len) ||
            same_windows_name(bak_path + dir_len, tmp_path + dir_len))
            continue;
        if (GetFileAttributesA(bak_path) != INVALID_FILE_ATTRIBUTES)
            continue;
        if (GetLastError() != ERROR_FILE_NOT_FOUND)
            break;

        if (ReplaceFileA(out_path, tmp_path, bak_path, REPLACEFILE_WRITE_THROUGH, NULL, NULL)) {
            if (!DeleteFileA(bak_path) && GetLastError() != ERROR_FILE_NOT_FOUND)
                fprintf(stderr, "div_embed: cannot delete backup %s\n", bak_path);
            result = 0;
        } else if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            result = MoveFileExA(tmp_path, out_path, MOVEFILE_WRITE_THROUGH) ? 0 : -1;
        } else if (GetFileAttributesA(bak_path) != INVALID_FILE_ATTRIBUTES &&
                   (!windows_file_missing(out_path) ||
                    !MoveFileExA(bak_path, out_path, MOVEFILE_WRITE_THROUGH))) {
            fprintf(stderr, "div_embed: backup retained at %s\n", bak_path);
        }
        break;
    }
    free(bak_path);
    return result;
}
#endif

static int is_c_keyword(const char *s)
{
    static const char *const keywords[] = {
        "auto", "break", "case", "char", "const", "continue", "default", "do",
        "double", "else", "enum", "extern", "float", "for", "goto", "if",
        "inline", "int", "long", "register", "restrict", "return", "short",
        "signed", "sizeof", "static", "struct", "switch", "typedef", "union",
        "unsigned", "void", "volatile", "while", "alignas", "alignof", "bool",
        "constexpr", "false", "nullptr", "static_assert", "thread_local", "true",
        "typeof", "typeof_unqual", "_Alignas", "_Alignof", "_Atomic", "_BitInt",
        "_Bool", "_Complex", "_Decimal128", "_Decimal32", "_Decimal64",
        "_Generic", "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local",
        "size_t", "ptrdiff_t", "max_align_t", "nullptr_t", "wchar_t", "NULL",
        "offsetof", "rsize_t", "linux", "unix", "sun", "i386", "vax",
        "sparc", "mips", "asm", "fortran", "and", "and_eq", "bitand", "bitor",
        "catch", "class", "co_await", "co_return", "co_yield", "compl", "concept",
        "const_cast", "consteval", "constinit", "decltype", "delete", "dynamic_cast",
        "explicit", "export", "friend", "mutable", "namespace", "new", "noexcept",
        "not", "not_eq", "operator", "or", "or_eq", "private", "protected", "public",
        "reinterpret_cast", "requires", "static_cast", "template", "this", "throw",
        "try", "typeid", "typename", "using", "virtual", "xor", "xor_eq", "char8_t",
        "char16_t", "char32_t"
    };
    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; ++i)
        if (strcmp(s, keywords[i]) == 0)
            return 1;
    return 0;
}

int main(int argc, char **argv)
{
    const char letters[] = "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    if (argc != 4 || !argv[3][0] || !strchr(letters, argv[3][0]) ||
        argv[3][strspn(argv[3], "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")] ||
        is_c_keyword(argv[3]) ||
        (argv[3][0] == '_' && (argv[3][1] == '_' ||
                               (argv[3][1] >= 'A' && argv[3][1] <= 'Z')))) {
        fprintf(stderr, "usage: div_embed <in> <out.h> <sym>\n");
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    if (!in) {
        perror(argv[1]);
        return 1;
    }
    const char *out_path = argv[2];
#ifdef _WIN32
    HANDLE out_h = CreateFileA(argv[2], 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    BY_HANDLE_FILE_INFORMATION in_info, out_info;
    int same_file = out_h != INVALID_HANDLE_VALUE &&
                    GetFileInformationByHandle((HANDLE)_get_osfhandle(_fileno(in)), &in_info) &&
                    GetFileInformationByHandle(out_h, &out_info) &&
                    in_info.dwVolumeSerialNumber == out_info.dwVolumeSerialNumber &&
                    in_info.nFileIndexHigh == out_info.nFileIndexHigh &&
                    in_info.nFileIndexLow == out_info.nFileIndexLow;
    if (out_h != INVALID_HANDLE_VALUE)
        CloseHandle(out_h);
    if (same_file) {
        fprintf(stderr, "div_embed: input and output are the same file\n");
        fclose(in);
        return 1;
    }
#else
    const char *slash = strrchr(out_path, '/');
    const char *out_name = slash ? slash + 1 : out_path;
    char *dir_path = slash ? strndup(out_path, (size_t)(out_name - out_path)) : NULL;
    int dirfd = -1;
    if (!slash || dir_path)
        dirfd = open(slash ? dir_path : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0)
        perror(out_path);
    free(dir_path);
    if (dirfd < 0) {
        fclose(in);
        return 1;
    }

    struct stat st_in, st_out;
    int out_exists = fstatat(dirfd, out_name, &st_out, AT_SYMLINK_NOFOLLOW) == 0;
    if (!out_exists && errno != ENOENT) {
        perror(out_path);
        fclose(in);
        goto fail;
    }
    if (out_exists && !S_ISREG(st_out.st_mode)) {
        fprintf(stderr, "div_embed: output is not a regular file: %s\n", out_path);
        fclose(in);
        goto fail;
    }
    if (out_exists && fstat(fileno(in), &st_in) == 0 &&
        st_in.st_dev == st_out.st_dev && st_in.st_ino == st_out.st_ino) {
        fprintf(stderr, "div_embed: input and output are the same file\n");
        fclose(in);
        goto fail;
    }
#endif
    unsigned char *buf = NULL;
    size_t len = 0, cap = 0;
    int failed = 0;
    for (int c; (c = fgetc(in)) != EOF;) {
        if (len == cap) {
            if (cap > SIZE_MAX / 2) {
                failed = 1;
                break;
            }
            size_t new_cap = cap ? cap * 2 : 4096;
            unsigned char *new_buf = realloc(buf, new_cap);
            if (!new_buf) {
                failed = 1;
                break;
            }
            buf = new_buf;
            cap = new_cap;
        }
        buf[len++] = (unsigned char)c;
    }
    failed |= ferror(in) != 0;
    failed |= fclose(in) != 0;
    if (failed) {
        fprintf(stderr, "div_embed: I/O or allocation error reading %s\n", argv[1]);
        free(buf);
        goto fail;
    }
    int header_len = snprintf(NULL, 0, "#pragma once\n#include <stddef.h>\nstatic const unsigned char %s[] = {", argv[3]);
    char *header = header_len < 0 ? NULL : malloc((size_t)header_len + 1);
    if (!header) {
        free(buf);
        goto fail;
    }
    snprintf(header, (size_t)header_len + 1,
             "#pragma once\n#include <stddef.h>\nstatic const unsigned char %s[] = {", argv[3]);
    int footer_len = snprintf(NULL, 0, "\n};\nstatic const size_t %s_len = %zu;\n", argv[3], len);
    size_t lines = len / 12 + (len % 12 != 0);
    size_t total = (size_t)header_len;
    if (footer_len < 0 || len > (SIZE_MAX - total) / 6 ||
        (total += len * 6, lines > (SIZE_MAX - total) / 4) ||
        (total += lines * 4, (size_t)footer_len > SIZE_MAX - total - (total < SIZE_MAX))) {
        free(header);
        free(buf);
        goto fail;
    }
    total += (size_t)footer_len;
    if (!len && total < SIZE_MAX)
        ++total;
    char *generated = total == SIZE_MAX ? NULL : malloc(total + 1);
    if (!generated) {
        free(header);
        free(buf);
        goto fail;
    }
    memcpy(generated, header, (size_t)header_len);
    size_t pos = (size_t)header_len;
    free(header);
    for (size_t n = 0; n < len; ++n)
        pos += (size_t)snprintf(generated + pos, total + 1 - pos, "%s0x%02x,",
                                n % 12 ? " " : "\n    ", (unsigned)buf[n]);
    if (!len)
        generated[pos++] = '0';
    int written = snprintf(generated + pos, total + 1 - pos,
                           "\n};\nstatic const size_t %s_len = %zu;\n", argv[3], len);
    if (pos > total || written < 0 || (size_t)written >= total + 1 - pos) {
        free(generated);
        free(buf);
        goto fail;
    }
    pos += (size_t)written;
    free(buf);
    FILE *out = NULL;
#ifdef _WIN32
    size_t path_len = strlen(out_path);
    if (path_len > SIZE_MAX - 64) {
        free(generated);
        return 1;
    }
    char *tmp_path = malloc(path_len + 64);
    if (!tmp_path) {
        free(generated);
        return 1;
    }
    const char *slash = strrchr(out_path, '/');
    const char *backslash = strrchr(out_path, '\\');
    if (!slash || (backslash && backslash > slash))
        slash = backslash;
    size_t dir_len = slash ? (size_t)(slash - out_path) + 1 :
                     (isalpha((unsigned char)out_path[0]) && out_path[1] == ':' ? 2 : 0);
    memcpy(tmp_path, out_path, dir_len);
    unsigned int tmp_attempt = 0;
    errno = EEXIST;
    for (; tmp_attempt < 1024; ++tmp_attempt) {
        snprintf(tmp_path + dir_len, 64, ".de.%lu.%u.tmp",
                 (unsigned long)GetCurrentProcessId(), tmp_attempt);
        if (same_windows_name(tmp_path + dir_len, out_path + dir_len))
            continue;
        out = fopen(tmp_path, "wx");
        if (out || errno != EEXIST)
            break;
    }
#else
    mode_t eff_umask = 0;
    char tmp_path[64];
    if (out_exists || detect_umask(dirfd, &eff_umask) == 0) {
        int fd = create_temp_at(dirfd, "tmp", out_name, 0600, tmp_path);
        if (fd >= 0) {
            out = fdopen(fd, "w");
            if (!out) {
                int saved_errno = errno;
                close(fd);
                unlinkat(dirfd, tmp_path, 0);
                errno = saved_errno;
            }
        }
    }
#endif
    if (!out) {
        perror(argv[2]);
        free(generated);
#ifdef _WIN32
        free(tmp_path);
#endif
        goto fail;
    }
    failed = fwrite(generated, 1, pos, out) != pos;
    free(generated);
#ifndef _WIN32
    if (fflush(out) != 0)
        failed = 1;
    mode_t out_mode = out_exists ? (st_out.st_mode & 0777) : (0644 & ~eff_umask);
    if (!failed && fchmod(fileno(out), out_mode) != 0)
        failed = 1;
#ifdef __linux__
    if (!failed && out_exists && copy_access_acl(dirfd, out_name, &st_out, fileno(out)) != 0)
        failed = 1;
#endif
    if (fsync(fileno(out)) != 0)
        failed = 1;
#endif
    failed |= fclose(out) != 0;
    if (failed)
        fprintf(stderr, "div_embed: I/O error embedding %s\n", argv[1]);
    else {
#ifdef _WIN32
        failed = replace_windows_output(out_path, tmp_path, dir_len, tmp_attempt) != 0;
#else
        if (out_exists) {
            struct stat cur_st;
            if (fstatat(dirfd, out_name, &cur_st, AT_SYMLINK_NOFOLLOW) != 0 ||
                cur_st.st_dev != st_out.st_dev || cur_st.st_ino != st_out.st_ino)
                failed = 1;
            else
                failed = renameat(dirfd, tmp_path, dirfd, out_name) != 0;
        } else {
#if defined(__linux__)
            failed = renameat2(dirfd, tmp_path, dirfd, out_name, RENAME_NOREPLACE) != 0;
            if (failed && (errno == ENOSYS || errno == EINVAL)) {
                failed = linkat(dirfd, tmp_path, dirfd, out_name, 0) != 0;
                if (!failed && unlinkat(dirfd, tmp_path, 0) != 0)
                    failed = 1;
            }
#elif defined(__APPLE__)
            failed = renameatx_np(dirfd, tmp_path, dirfd, out_name, RENAME_EXCL) != 0;
#else
            failed = linkat(dirfd, tmp_path, dirfd, out_name, 0) != 0;
            if (!failed && unlinkat(dirfd, tmp_path, 0) != 0)
                failed = 1;
#endif
        }
#endif
        if (failed)
            fprintf(stderr, "div_embed: cannot replace %s\n", out_path);
    }
#ifdef _WIN32
    if (failed)
        remove(tmp_path);
    free(tmp_path);
#else
    if (failed)
        unlinkat(dirfd, tmp_path, 0);
    close(dirfd);
#endif
    return failed ? 1 : 0;

fail:
#ifndef _WIN32
    close(dirfd);
#endif
    return 1;
}
