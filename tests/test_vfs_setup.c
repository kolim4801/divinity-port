#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#define DIV_VFS_INTERNAL
#include "divinity/setup.h"
#include "div_sha256.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define MKDIR(p) _mkdir(p)
#define RMDIR(p) _rmdir(p)
#define PID GetCurrentProcessId()
#define DEFAULT_TMP "."
#else
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(p) mkdir(p, 0700)
#define RMDIR(p) rmdir(p)
#define PID getpid()
#define DEFAULT_TMP "/srv/storage/tmp"
#endif

#define EMPTY_SHA "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
#define ABC_SHA "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __func__, __LINE__, #expr); \
        return false; \
    } \
} while (0)

typedef char path_t[DIV_VFS_MAX_PATH];
static path_t workspace;
static div_vfs_t vfs;

static bool make_workspace(void)
{
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) {
        tmp = DEFAULT_TMP;
#ifndef _WIN32
        if (access(tmp, F_OK) != 0) tmp = ".";
#endif
    }
    for (unsigned i = 0; i < 100; ++i) {
        char name[80];
        snprintf(name, sizeof name, "div port test %lu %u", (unsigned long)PID, i);
        CHECK(div_path_join(tmp, name, workspace) == DIV_OK);
        if (!MKDIR(workspace)) return true;
        if (div_fs_kind(workspace) == DIV_FS_MISSING) break;
    }
    return false;
}

static int32_t remove_child(const char *name, void *context)
{
    path_t path;
    if (div_path_join(context, name, path)) return DIV_ERR_BOUNDS;
    if (div_fs_kind(path) == DIV_FS_DIR) {
        int32_t rc = div_fs_list(path, remove_child, path);
        if (rc) return rc;
        return RMDIR(path) ? DIV_ERR_INTERNAL : DIV_OK;
    }
    return remove(path) ? DIV_ERR_INTERNAL : DIV_OK;
}

static bool directory(const char *parent, const char *name, path_t out)
{
    CHECK(div_path_join(parent, name, out) == DIV_OK);
    CHECK(MKDIR(out) == 0);
    return true;
}

static bool write_text(const char *dir, const char *name, const char *text)
{
    path_t path;
    CHECK(div_path_join(dir, name, path) == DIV_OK);
    FILE *fp = fopen(path, "wb");
    CHECK(fp);
    size_t len = strlen(text);
    size_t written = fwrite(text, 1, len, fp);
    int status = fclose(fp);
    CHECK(written == len && !status);
    return true;
}

static bool sha_vectors(void)
{
    const char *inputs[] = {"", "abc"};
    const char *expected[] = {EMPTY_SHA, ABC_SHA};
    div_sha256_t hash, parsed;
    char hex[65];
    for (size_t i = 0; i < 2; ++i) {
        div_sha256_bytes((const uint8_t *)inputs[i], strlen(inputs[i]), &hash);
        div_sha256_to_hex(&hash, hex);
        CHECK(!strcmp(hex, expected[i]));
        CHECK(div_sha256_from_hex(hex, &parsed) == DIV_OK);
        CHECK(!memcmp(hash.bytes, parsed.bytes, sizeof hash.bytes));
    }
    hex[32] = 'g';
    CHECK(div_sha256_from_hex(hex, &parsed) != DIV_OK);
    CHECK(div_sha256_from_hex("abc", &parsed) != DIV_OK);
    return true;
}

static bool winner(const char *label, int priority, size_t count)
{
    path_t path;
    char actual[DIV_VFS_MAX_LABEL];
    CHECK(div_vfs_resolve(&vfs, "hero.txt", path, sizeof path, actual, sizeof actual) == DIV_OK);
    CHECK(!strcmp(actual, label));
    uint8_t data[32];
    size_t size;
    CHECK(div_vfs_read_file(&vfs, "hero.txt", data, sizeof data, &size) == DIV_OK);
    CHECK(size == strlen(label) && !memcmp(data, label, size));
    CHECK(div_vfs_conflict_count(&vfs) == count);
    div_vfs_conflict_t conflict;
    CHECK(div_vfs_get_conflict(&vfs, 0, &conflict) == DIV_OK);
    CHECK(!strcmp(conflict.relpath, "hero.txt"));
    CHECK(!strcmp(conflict.winner_label, label) && conflict.winner_priority == priority);
    CHECK(!strcmp(conflict.overridden_label, count == 15 ? "layer 13" : "layer 15"));
    CHECK(conflict.overridden_priority == (count == 15 ? 20 : 15));
    CHECK(div_vfs_get_conflict(&vfs, count - 1, &conflict) == DIV_OK);
    CHECK(!strcmp(conflict.overridden_label, "base") && conflict.overridden_priority == 0);
    CHECK(div_vfs_get_conflict(&vfs, count, &conflict) == DIV_ERR_BOUNDS);
    return true;
}

static bool layer_stack(void)
{
    div_vfs_init(&vfs);
    path_t root;
    for (int i = 0; i < 16; ++i) {
        char label[32];
        if (i) snprintf(label, sizeof label, "layer %d", i);
        else strcpy(label, "base");
        CHECK(directory(workspace, label, root));
        CHECK(write_text(root, i % 2 ? "Hero.TXT" : "hero.txt", label));
        int priority = i == 13 || i == 14 ? 20 : i;
        CHECK(div_vfs_mount(&vfs, root, label, priority, i != 0) == DIV_OK);
        if (!i) CHECK(div_vfs_mount(&vfs, root, label, 1, true) == DIV_ERR_DUPLICATE);
    }
    CHECK(div_vfs_mount(&vfs, root, "overflow", 30, true) == DIV_ERR_BOUNDS);
    CHECK(winner("layer 14", 20, 15));
    CHECK(div_vfs_unmount(&vfs, "layer 14") == DIV_OK);
    CHECK(winner("layer 13", 20, 14));
    CHECK(div_vfs_unmount(&vfs, "layer 14") == DIV_ERR_INVALID);
    return true;
}

static bool digest_order(void)
{
    path_t a, b, c, d;
    CHECK(directory(workspace, "first base", a));
    CHECK(directory(workspace, "first mod", b));
    CHECK(directory(workspace, "second base", c));
    CHECK(directory(workspace, "second mod", d));
    div_sha256_t first, second;
    div_vfs_init(&vfs);
    CHECK(div_vfs_mount(&vfs, a, "base", -1, false) == DIV_OK);
    CHECK(div_vfs_mount(&vfs, b, "mod", 10, true) == DIV_OK);
    CHECK(div_vfs_digest(&vfs, &first) == DIV_OK);
    div_vfs_init(&vfs);
    CHECK(div_vfs_mount(&vfs, d, "mod", 10, true) == DIV_OK);
    CHECK(div_vfs_mount(&vfs, c, "base", -1, false) == DIV_OK);
    CHECK(div_vfs_digest(&vfs, &second) == DIV_OK);
    CHECK(!memcmp(first.bytes, second.bytes, sizeof first.bytes));
    CHECK(div_vfs_unmount(&vfs, "mod") == DIV_OK);
    CHECK(div_vfs_digest(&vfs, &second) == DIV_OK);
    CHECK(memcmp(first.bytes, second.bytes, sizeof first.bytes));
    return true;
}

static bool lookup_and_limits(void)
{
    path_t root, data, path;
    CHECK(directory(workspace, "lookup root", root));
    CHECK(directory(root, "data", data));
    CHECK(write_text(data, "hero.txt", "abc"));
    CHECK(write_text(root, "empty", ""));
    CHECK(write_text(workspace, "escape", "outside"));
    div_vfs_init(&vfs);
    CHECK(div_vfs_mount(&vfs, root, "base", 0, false) == DIV_OK);
    const char *aliases[] = {"Data/Hero.TXT", "DATA\\HERO.TXT"};
    uint8_t buf[3];
    size_t size;
    for (size_t i = 0; i < 2; ++i) {
        CHECK(div_vfs_resolve(&vfs, aliases[i], path, sizeof path, NULL, 0) == DIV_OK);
        CHECK(div_vfs_read_file(&vfs, aliases[i], buf, sizeof buf, &size) == DIV_OK);
        CHECK(size == 3 && !memcmp(buf, "abc", 3));
    }
    CHECK(div_vfs_read_file(&vfs, "data/hero.txt", buf, 2, &size) == DIV_ERR_BOUNDS);
    CHECK(div_vfs_read_file(&vfs, "empty", buf, 0, &size) == DIV_OK && size == 0);
    const char *bad[] = {"../escape", "/etc/passwd", "a/../../b", "C:\\Windows\\System32"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        CHECK(div_path_normalize(bad[i], strlen(bad[i]), path, false) == DIV_ERR_INVALID);
        CHECK(div_vfs_resolve(&vfs, bad[i], path, sizeof path, NULL, 0) == DIV_ERR_INVALID);
    }
#ifndef _WIN32
    CHECK(div_path_join(root, "outside", path) == DIV_OK);
    CHECK(symlink("../escape", path) == 0);
    CHECK(div_vfs_resolve(&vfs, "outside", path, sizeof path, NULL, 0) == DIV_ERR_INVALID);
    CHECK(div_path_join(root, "inside", path) == DIV_OK);
    CHECK(symlink("data/hero.txt", path) == 0);
    CHECK(div_vfs_resolve(&vfs, "inside", path, sizeof path, NULL, 0) == DIV_ERR_INVALID);
    CHECK(!div_vfs_exists(&vfs, "inside"));
    CHECK(div_vfs_read_file(&vfs, "inside", buf, sizeof buf, &size) == DIV_ERR_INVALID);
#endif
    return true;
}

static bool manifest_parsing(void)
{
    div_manifest_t m = {0};
    const char text[] = "# test\r\n\r\n" ABC_SHA "\t3  data\\hero file.txt\r\n";
    CHECK(div_manifest_parse_string(text, &m) == DIV_OK);
    bool valid = m.count == 1 && m.entries[0].size == 3 &&
                 !strcmp(m.entries[0].relpath, "data/hero file.txt");
    div_manifest_free(&m);
    CHECK(valid);
    const char dup[] = ABC_SHA " 3 Data/Hero.txt\n" ABC_SHA " 3 data\\hero.TXT\n";
    int32_t rc = div_manifest_parse_string(dup, &m);
    bool cleared = !m.entries && !m.count;
    div_manifest_free(&m);
    CHECK(rc == DIV_ERR_DUPLICATE && cleared);
    rc = div_manifest_parse_string(ABC_SHA " 3 ../outside\n", &m);
    div_manifest_free(&m);
    CHECK(rc == DIV_ERR_INVALID);
    return true;
}

static bool manifest_verification(void)
{
    path_t source, manifest;
    CHECK(directory(workspace, "installer source", source));
    CHECK(div_path_join(workspace, "installer manifest", manifest) == DIV_OK);
    CHECK(write_text(source, "setup.exe", "abc"));
    div_setup_report_t report;
    CHECK(write_text(workspace, "installer manifest", ABC_SHA " 3 Setup.EXE\n"));
    CHECK(div_setup_verify_manifest(source, manifest, true, &report) == DIV_OK);
    CHECK(report.checked == 1 && report.valid == 1 && report.total_bytes == 3);
    CHECK(write_text(workspace, "installer manifest", ABC_SHA " 4 setup.exe\n"));
    CHECK(div_setup_verify_manifest(source, manifest, true, &report) == DIV_ERR_CHECKSUM);
    CHECK(report.mismatched == 1);
    CHECK(write_text(workspace, "installer manifest", EMPTY_SHA " 3 setup.exe\n"));
    CHECK(div_setup_verify_manifest(source, manifest, true, &report) == DIV_ERR_CHECKSUM);
    CHECK(report.mismatched == 1);
    CHECK(write_text(workspace, "installer manifest",
                     ABC_SHA " 3 Setup.EXE\r\n" EMPTY_SHA " 0 Setup-1.BIN\r\n"));
    CHECK(div_setup_verify_manifest(source, manifest, true, &report) == DIV_ERR_INVALID);
    CHECK(report.missing == 1);
    CHECK(div_setup_verify_manifest(source, manifest, false, &report) == DIV_ERR_INVALID);
    CHECK(report.missing == 1);
    CHECK(write_text(source, "setup-1.bin", ""));
    CHECK(div_setup_verify_manifest(source, manifest, false, &report) == DIV_OK);
    CHECK(report.valid == 2);
    return true;
}

static bool preflight(void)
{
    path_t missing;
    CHECK(div_path_join(workspace, "future target/sub dir", missing) == DIV_OK);
    CHECK(div_setup_preflight_space(missing, 1) == DIV_OK);
    CHECK(div_setup_preflight_space(missing, UINT64_MAX / 2) == DIV_ERR_BOUNDS);
    return true;
}

static bool installed_content(const char *target)
{
    path_t path;
    CHECK(div_path_join(target, "game data/hero file.txt", path) == DIV_OK);
    FILE *fp = fopen(path, "rb");
    CHECK(fp);
    char bytes[4];
    size_t n = fread(bytes, 1, sizeof bytes, fp);
    bool ok = !ferror(fp) && n == 3 && !memcmp(bytes, "abc", 3);
    CHECK(fclose(fp) == 0 && ok);
    CHECK(div_path_join(target, "empty file", path) == DIV_OK);
    CHECK(div_fs_kind(path) == DIV_FS_FILE);
    fp = fopen(path, "rb");
    CHECK(fp);
    ok = fgetc(fp) == EOF && !ferror(fp);
    CHECK(fclose(fp) == 0 && ok);
    return true;
}

static bool stage_and_repair(void)
{
    path_t source, data, target, manifest;
    CHECK(directory(workspace, "game source", source));
    CHECK(directory(source, "game data", data));
    CHECK(write_text(data, "hero file.txt", "abc"));
    CHECK(write_text(source, "empty file", ""));
    CHECK(div_path_join(workspace, "game manifest", manifest) == DIV_OK);
    CHECK(write_text(workspace, "game manifest",
                     ABC_SHA " 3 game data/hero file.txt\n" EMPTY_SHA " 0 empty file\n"));
    CHECK(div_path_join(workspace, "installed game/", target) == DIV_OK);
    div_setup_report_t report;
    CHECK(div_setup_stage_copy(source, target, manifest, false, &report) == DIV_OK);
    CHECK(report.copied == 2);
    CHECK(installed_content(target));
    CHECK(write_text(source, "game data/hero file.txt", "bad"));
    CHECK(div_setup_stage_copy(source, target, manifest, false, &report) == DIV_ERR_CHECKSUM);
    CHECK(installed_content(target));
    CHECK(write_text(source, "game data/hero file.txt", "abc"));
    CHECK(write_text(target, "game data/hero file.txt", "bad"));
    CHECK(div_setup_stage_copy(source, target, manifest, true, &report) == DIV_OK);
    CHECK(report.repaired >= 1 && report.skipped >= 1);
    CHECK(installed_content(target));
    return true;
}

static bool optional_extras(void)
{
    path_t source, manifest;
    CHECK(directory(workspace, "optional source", source));
    CHECK(div_path_join(workspace, "extras manifest", manifest) == DIV_OK);
    CHECK(write_text(workspace, "extras manifest", ABC_SHA " 3 bonus file\n"));
    div_setup_report_t report;
    CHECK(div_setup_verify_optional_extras(source, manifest, &report) == DIV_OK);
    CHECK(report.skipped == 1);
    CHECK(write_text(source, "bonus file", "abc"));
    CHECK(div_setup_verify_optional_extras(source, manifest, &report) == DIV_OK);
    CHECK(report.valid == 1);
    CHECK(write_text(source, "bonus file", "bad"));
    CHECK(div_setup_verify_optional_extras(source, manifest, &report) == DIV_ERR_CHECKSUM);
    CHECK(report.mismatched == 1);
    return true;
}

int main(void)
{
    static const struct {
        const char *name;
        bool (*run)(void);
    } tests[] = {
        {"SHA-256 vectors and hex conversion", sha_vectors},
        {"mount limits, precedence, conflicts and unmount", layer_stack},
        {"digest independence from paths and mount order", digest_order},
        {"case lookup, path confinement and read limits", lookup_and_limits},
        {"manifest parsing and rejection", manifest_parsing},
        {"manifest checks and BD installer completeness", manifest_verification},
        {"disk space preflight", preflight},
        {"staged install, failed update and repair", stage_and_repair},
        {"optional extras", optional_extras}
    };
    if (!make_workspace()) {
        fputs("FAIL creating test workspace\n", stderr);
        return EXIT_FAILURE;
    }
    bool passed = true;
    for (size_t i = 0; i < sizeof tests / sizeof *tests; ++i) {
        bool ok = tests[i].run();
        printf("%s %s\n", ok ? "PASS" : "FAIL", tests[i].name);
        passed &= ok;
    }
    if (div_fs_list(workspace, remove_child, workspace) || RMDIR(workspace)) {
        fprintf(stderr, "FAIL cleaning workspace %s\n", workspace);
        passed = false;
    }
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
