#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif

#include "divinity/setup.h"
#include "divinity/abi.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/statvfs.h>
#endif

static void usage(void)
{
    puts("Usage: divinity-setup [--unattended] [--source DIR] [--target DIR]"
         " [--manifest FILE] [--extras-manifest FILE] [--repair] [--verify-only]\n"
         "       divinity-setup --help | --version");
}

static bool is_option_token(const char *arg)
{
    return arg[0] == '-' && (arg[1] == '-' ||
           !strcmp(arg, "-h"));
}

static bool prompt(const char *label, char buffer[DIV_VFS_MAX_PATH])
{
    printf("%s: ", label);
    fflush(stdout);
    if (!fgets(buffer, DIV_VFS_MAX_PATH, stdin)) {
        fprintf(stderr, "Error: could not read %s.\n", label);
        return false;
    }
    size_t n = strlen(buffer);
    if (n && buffer[n - 1] != '\n' && !feof(stdin)) {
        int c = getchar();
        if (c != '\n' && c != EOF) {
            fprintf(stderr, "Error: %s is too long.\n", label);
            return false;
        }
    }
    while (n && (buffer[n - 1] == '\n' || buffer[n - 1] == '\r')) buffer[--n] = '\0';
    if (!buffer[0]) {
        fprintf(stderr, "Error: %s cannot be empty.\n", label);
        return false;
    }
    return true;
}

static bool separator(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

static bool available_space(const char *target, uint64_t *available)
{
    for (const char *p = target; *p;) {
        while (separator(*p)) ++p;
        const char *part = p;
        while (*p && !separator(*p)) ++p;
        if (p - part == 2 && part[0] == '.' && part[1] == '.') return false;
    }
    char path[DIV_VFS_MAX_PATH];
    size_t n = strlen(target);
    if (!n || n >= sizeof path) return false;
    memcpy(path, target, n + 1);
#ifdef _WIN32
    size_t unc_root_len = 0;
    while (n >= 2 && separator(path[n - 2]) && path[n - 1] == '.') {
        if (n == 2) {
            path[1] = '\0';
            n = 1;
            break;
        }
        if (n == 4 && path[1] == ':') {
            path[3] = '\0';
            n = 3;
            break;
        }
        if (n == 8 && separator(path[0]) && separator(path[1]) &&
            path[2] == '?' && separator(path[3]) && path[5] == ':') {
            path[7] = '\0';
            n = 7;
            break;
        }
        n -= 2;
        path[n] = '\0';
        while (n > 2 && separator(path[n - 1]) &&
               !(n == 3 && path[1] == ':') &&
               !(n == 7 && separator(path[0]) && separator(path[1]) &&
                 path[2] == '?' && separator(path[3]) && path[5] == ':')) {
            path[--n] = '\0';
        }
    }
    bool volume_guid_root = n >= 12 && separator(path[0]) && separator(path[1]) &&
                            path[2] == '?' && separator(path[3]) &&
                            path[4] == 'V' && path[5] == 'o' && path[6] == 'l' &&
                            path[7] == 'u' && path[8] == 'm' && path[9] == 'e' &&
                            path[10] == '{';
    if (volume_guid_root) {
        char *guid_end = strchr(path + 11, '}');
        if (!guid_end || !separator(guid_end[1])) return false;
        unc_root_len = (size_t)(guid_end + 1 - path) + 1;
        if (unc_root_len >= sizeof path) return false;
        if (guid_end[1] == '/') guid_end[1] = '\\';
    }
    bool extended_drive = n >= 7 && separator(path[0]) && separator(path[1]) &&
                          path[2] == '?' && separator(path[3]) &&
                          ((path[4] >= 'A' && path[4] <= 'Z') ||
                           (path[4] >= 'a' && path[4] <= 'z')) &&
                          path[5] == ':' && separator(path[6]);
    if (extended_drive) {
        for (size_t i = 0; i < n; ++i) {
            if (path[i] == '/') path[i] = '\\';
        }
    }
    if (n >= 2 && separator(path[0]) && separator(path[1]) && !extended_drive &&
        !volume_guid_root) {
        char *server = path + 2;
        if ((server[0] == '?' || server[0] == '.') && separator(server[1])) {
            server += 2;
            if (server[0] == 'U' && server[1] == 'N' && server[2] == 'C' &&
                separator(server[3])) server += 4;
            else return false;
        }
        char *server_end = strpbrk(server, "\\/");
        if (!server_end || server_end == server || !server_end[1]) return false;
        char *share_end = strpbrk(server_end + 1, "\\/");
        if (share_end == server_end + 1) return false;
        unc_root_len = share_end ? (size_t)(share_end - path) : strlen(path);
        if (unc_root_len >= sizeof path) return false;
        if (path[unc_root_len] == '\0') {
            if (unc_root_len + 1 >= sizeof path) return false;
            path[unc_root_len++] = '\\';
            path[unc_root_len] = '\0';
        } else {
            ++unc_root_len;
        }
    }
#endif
    for (;;) {
#ifdef _WIN32
        if (unc_root_len && strlen(path) == unc_root_len) {
            ULARGE_INTEGER bytes;
            if (!GetDiskFreeSpaceExA(path, &bytes, NULL, NULL)) return false;
            *available = (uint64_t)bytes.QuadPart;
            return true;
        }
        DWORD attr = GetFileAttributesA(path);
        if (attr != INVALID_FILE_ATTRIBUTES) {
            if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) return false;
            ULARGE_INTEGER bytes;
            if (!GetDiskFreeSpaceExA(path, &bytes, NULL, NULL)) return false;
            *available = (uint64_t)bytes.QuadPart;
            return true;
        }
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
#else
        struct stat st;
        if (stat(path, &st) == 0) {
            if (!S_ISDIR(st.st_mode)) return false;
            struct statvfs fs;
            if (statvfs(path, &fs) != 0 || !fs.f_frsize) return false;
            if (fs.f_bavail > UINT64_MAX / fs.f_frsize) *available = UINT64_MAX;
            else *available = (uint64_t)fs.f_bavail * (uint64_t)fs.f_frsize;
            return true;
        }
        if (errno != ENOENT) return false;
#endif
        char previous[DIV_VFS_MAX_PATH];
        strcpy(previous, path);
        n = strlen(path);
        while (n > 1 && separator(path[n - 1])) {
#ifdef _WIN32
            if (unc_root_len && n <= unc_root_len + 1) break;
#endif
#ifdef _WIN32
            if (n == 3 && path[1] == ':') break;
#endif
            path[--n] = '\0';
        }
        while (n && !separator(path[n - 1])) --n;
#ifdef _WIN32
        if (unc_root_len && n <= unc_root_len) {
            if (strlen(path) == unc_root_len + 1 && separator(path[unc_root_len])) {
                path[unc_root_len] = '\0';
            } else {
                if (strlen(path) == unc_root_len) return false;
                if (n == unc_root_len && separator(path[unc_root_len - 1])) {
                    path[unc_root_len] = '\0';
                }
            }
        } else
#endif
        if (!n) {
#ifdef _WIN32
            if (path[0] && path[1] == ':') {
                path[2] = '.';
                path[3] = '\0';
            } else
#endif
                strcpy(path, ".");
        } else if (n == 1) path[1] = '\0';
#ifdef _WIN32
        else if (extended_drive && n == 7) path[7] = '\0';
        else if (n == 3 && path[1] == ':') path[3] = '\0';
#endif
        else path[n - 1] = '\0';
        if (!strcmp(path, previous)) return false;
    }
}

static void show_report(const div_setup_report_t *report)
{
    printf("%s: checked=%zu valid=%zu missing=%zu mismatched=%zu copied=%zu "
           "repaired=%zu skipped=%zu bytes=%" PRIu64 "\n", report->message,
           report->checked, report->valid, report->missing, report->mismatched,
           report->copied, report->repaired, report->skipped, report->total_bytes);
}

int main(int argc, char **argv)
{
    const char *source = NULL, *target = NULL, *manifest = NULL, *extras = NULL;
    bool unattended = false, repair = false, verify_only = false;
    char source_input[DIV_VFS_MAX_PATH], target_input[DIV_VFS_MAX_PATH];
    char manifest_input[DIV_VFS_MAX_PATH];
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) { usage(); return 0; }
        if (!strcmp(arg, "--version")) { puts("divinity-setup 1.0.0"); return 0; }
        if (!strcmp(arg, "--unattended")) { unattended = true; continue; }
        if (!strcmp(arg, "--repair")) { repair = true; continue; }
        if (!strcmp(arg, "--verify-only")) { verify_only = true; continue; }
        const char **slot = NULL;
        if (!strcmp(arg, "--source")) slot = &source;
        else if (!strcmp(arg, "--target")) slot = &target;
        else if (!strcmp(arg, "--manifest")) slot = &manifest;
        else if (!strcmp(arg, "--extras-manifest")) slot = &extras;
        if (slot) {
            if (i + 1 >= argc || !argv[i + 1][0] ||
                is_option_token(argv[i + 1])) {
                fprintf(stderr, "Error: %s requires a nonempty value.\n", arg);
                return 1;
            }
            *slot = argv[++i];
        } else {
            fprintf(stderr, "Error: unexpected argument or unknown option: %s\n", arg);
            return 1;
        }
    }
    if (unattended && (!source || !manifest || (!verify_only && !target))) {
        fputs("Error: --source, --manifest, and (unless verifying only) --target are required in unattended mode.\n", stderr);
        return 1;
    }
    if (!source) { if (!prompt("Source directory", source_input)) return 1; source = source_input; }
    if (!manifest) { if (!prompt("Manifest file", manifest_input)) return 1; manifest = manifest_input; }
    if (!verify_only && !target) { if (!prompt("Target directory", target_input)) return 1; target = target_input; }

    unsigned step = 1, total = (verify_only ? 2u : 4u) + (extras ? 1u : 0u);
    printf("[%u/%u] Reading manifest\n", step++, total);
    div_manifest_t parsed = {0};
    int32_t rc = div_manifest_parse_file(manifest, &parsed);
    if (rc != DIV_OK) {
        fprintf(stderr, "Error: cannot parse manifest (status=%" PRId32 ").\n", rc);
        return 1;
    }
    uint64_t required = 0;
    for (size_t i = 0; i < parsed.count; ++i) {
        if (parsed.entries[i].size > UINT64_MAX - required) {
            div_manifest_free(&parsed);
            fputs("Error: manifest byte count overflows uint64.\n", stderr);
            return 1;
        }
        required += parsed.entries[i].size;
    }
    printf("Manifest: %zu entries, %" PRIu64 " bytes\n", parsed.count, required);
    div_manifest_free(&parsed);
    div_setup_report_t report = {0};
    printf("[%u/%u] Verifying source\n", step++, total);
    rc = div_setup_verify_manifest(source, manifest, true, &report);
    show_report(&report);
    if (rc != DIV_OK) { fputs("Error: source verification failed.\n", stderr); return 1; }
    if (extras) {
        printf("[%u/%u] Verifying optional extras\n", step++, total);
        memset(&report, 0, sizeof report);
        rc = div_setup_verify_optional_extras(source, extras, &report);
        show_report(&report);
        if (rc != DIV_OK) { fputs("Error: optional extras verification failed.\n", stderr); return 1; }
    }
    if (!verify_only) {
        uint64_t available;
        printf("[%u/%u] Checking target disk space\n", step++, total);
        if (!available_space(target, &available)) {
            fputs("Error: cannot determine target disk space.\n", stderr);
            return 1;
        }
        printf("Available: %" PRIu64 " bytes; full manifest: %" PRIu64 " bytes%s\n",
               available, required, repair ? " (repair checks its actual requirements during copy)" : "");
        if (!repair && available < required) {
            fputs("Error: insufficient disk space.\n", stderr);
            return 1;
        }
        printf("[%u/%u] %s files\n", step++, total, repair ? "Repairing" : "Copying");
        memset(&report, 0, sizeof report);
        rc = div_setup_stage_copy(source, target, manifest, repair, &report);
        show_report(&report);
        if (rc != DIV_OK) { fputs("Error: staging failed.\n", stderr); return 1; }
    }
    return 0;
}
