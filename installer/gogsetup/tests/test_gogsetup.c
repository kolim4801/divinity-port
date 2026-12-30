/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#define SDL_MAIN_HANDLED
#include "../gogsetup_core.h"
#include "../gogsetup_ui.h"
#include "../gogsetup_wizard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static bool resolve_data(const char *candidate, char *out, size_t cap)
{
    char file[GOG_MAX_PATH];
    return gog_ci_find(candidate, "test.dat", file, sizeof(file)) &&
           gog_canonical_dir(candidate, out, cap);
}

static bool write_native(const char *prefix, const char *data, const char *secondary,
                         const GogLauncherConfig *cfg, char *err, size_t err_cap)
{
    char path[GOG_MAX_PATH], content[GOG_MAX_PATH + 128];
    const char *mode = gog_cfg_get(cfg, "mode");
    const char *vsync = gog_cfg_get(cfg, "vsync");
    int n;
    (void)secondary;
    if (!mode || !vsync || !gog_path_join(path, sizeof(path), prefix, "native.ini"))
        return false;
    n = snprintf(content, sizeof(content), "data=%s\nmode=%s\nvsync=%s\n", data, mode, vsync);
    if (n < 0 || (size_t)n >= sizeof(content) ||
        !gog_write_file_atomic(path, content, (size_t)n)) {
        if (err_cap) snprintf(err, err_cap, "native config write failed");
        return false;
    }
    return true;
}

static bool nonempty_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

int main(int argc, char **argv)
{
    static const GogOptionSpec options[] = {
        { .key = "mode", .label = "Mode", .kind = GOG_OPT_CHOICE,
          .default_val = "slow", .choice_labels = { "Slow", "Fast" },
          .choice_vals = { "slow", "fast" }, .choice_count = 2 },
        { .key = "vsync", .label = "Vsync", .kind = GOG_OPT_BOOL, .default_val = "1" }
    };
    static const char *const hints[] = { "TestGame", NULL };
#ifdef _WIN32
    const char *default_base = ".";
#else
    const char *default_base = "/srv/storage/tmp";
#endif
    const char *base = default_base, *shots = NULL;
    char sandbox[GOG_MAX_PATH], home[GOG_MAX_PATH], xdg[GOG_MAX_PATH];
    char source[GOG_MAX_PATH], prefix[GOG_MAX_PATH], prefix2[GOG_MAX_PATH], path[GOG_MAX_PATH];
    char pkg[GOG_MAX_PATH], bin[GOG_MAX_PATH];
    char other[GOG_MAX_PATH], found[GOG_MAX_PATH], exe[GOG_MAX_PATH];
    char tiny[2], *text;
    const char *name;
    size_t len;
#ifndef _WIN32
    ssize_t exe_len;
#endif
    GogLauncherConfig cfg, loaded;
    GogDetected det;
    GogPortSpec spec = {0};

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--gui-shots") && i + 1 < argc && !shots)
            shots = argv[++i];
        else if (argv[i][0] != '-' && base == default_base)
            base = argv[i];
        else {
            fprintf(stderr, "Usage: %s [sandbox-dir] [--gui-shots dir]\n", argv[0]);
            return 1;
        }
    }
    CHECK(gog_mkdir_p(base));
    CHECK(gog_canonical_dir(base, path, sizeof(path)));
#ifdef _WIN32
    {
        char dir[64];
        int n = snprintf(dir, sizeof(dir), "gogsetup-test-%lu", (unsigned long)GetCurrentProcessId());
        CHECK(n > 0 && (size_t)n < sizeof(dir));
        CHECK(gog_path_join(sandbox, sizeof(sandbox), path, dir));
        CHECK(!gog_is_dir(sandbox) && gog_mkdir_p(sandbox));
    }
#else
    CHECK(gog_path_join(sandbox, sizeof(sandbox), path, "gogsetup-test-XXXXXX"));
    CHECK(mkdtemp(sandbox) != NULL);
#endif
    CHECK(gog_path_join(home, sizeof(home), sandbox, "home"));
    CHECK(gog_path_join(xdg, sizeof(xdg), sandbox, "xdg"));
    CHECK(gog_mkdir_p(home) && gog_mkdir_p(xdg));
#ifdef _WIN32
    {
        char env[GOG_MAX_PATH + 32];
        int n = snprintf(env, sizeof(env), "HOME=%s", home);
        CHECK(n > 0 && (size_t)n < sizeof(env) && _putenv(env) == 0);
        n = snprintf(env, sizeof(env), "XDG_DATA_HOME=%s", xdg);
        CHECK(n > 0 && (size_t)n < sizeof(env) && _putenv(env) == 0);
    }
    {
        DWORD n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
        CHECK(n > 0 && n < sizeof(exe));
    }
#else
    CHECK(setenv("HOME", home, 1) == 0 && setenv("XDG_DATA_HOME", xdg, 1) == 0);

    exe_len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    CHECK(exe_len > 0 && (size_t)exe_len < sizeof(exe) - 1);
    exe[exe_len] = '\0';
#endif
    name = gog_basename(exe);
    CHECK(name && *name);
    spec.port_id = "gogsetup-test";
    spec.display_name = "Gogsetup Test";
    spec.version = "1";
    spec.engine_exe_name = name;
    spec.setup_exe_name = name;
    spec.default_unix_dir = "gogsetup-test";
    spec.source_label = "Game data";
    spec.source_hint = "Select game data";
    spec.folder_hints = hints;
    spec.options = options;
    spec.option_count = sizeof(options) / sizeof(options[0]);
    spec.resolve_data_dir = resolve_data;
    spec.write_native_config = write_native;

    CHECK(gog_path_join(path, sizeof(path), sandbox, "Mixed/Case"));
    CHECK(gog_mkdir_p(path));
    CHECK(gog_parent_dir(other, sizeof(other), path));
    CHECK(!strcmp(gog_basename(other), "Mixed") && !strcmp(gog_basename(path), "Case"));
    CHECK(!gog_path_join(tiny, sizeof(tiny), sandbox, "long"));
    CHECK(gog_strcasecmp("TeSt", "test") == 0 && gog_strcasecmp("a", "b") < 0);
    CHECK(gog_strcasestr("Hello World", "wOR") != NULL && !gog_strcasestr("abc", "xyz"));
    CHECK(gog_ci_find(sandbox, "mixed/cASE", found, sizeof(found)) && !strcmp(found, path));
    CHECK(!gog_ci_find(sandbox, "../escape", found, sizeof(found)));

    CHECK(gog_path_join(path, sizeof(path), sandbox, "atomic.txt"));
    CHECK(gog_path_join(other, sizeof(other), sandbox, "copy.txt"));
    CHECK(gog_write_file_atomic(path, "first", 5));
    CHECK(gog_write_file_atomic(path, "second\n", 7));
    text = gog_read_file_text(path, 64, &len);
    CHECK(text && len == 7 && !memcmp(text, "second\n", 7));
    free(text);
    CHECK(gog_copy_file_atomic(path, other));
    text = gog_read_file_text(other, 64, &len);
    CHECK(text && len == 7 && !memcmp(text, "second\n", 7));
    free(text);

    CHECK(gog_path_join(prefix, sizeof(prefix), sandbox, "config"));
    CHECK(gog_mkdir_p(prefix));
    gog_cfg_defaults(&spec, &cfg);
    CHECK(cfg.copy_data == false);
    CHECK(gog_cfg_get(&cfg, "mode") && !strcmp(gog_cfg_get(&cfg, "mode"), "slow"));
    CHECK(gog_cfg_get_bool(&cfg, "vsync", false));
    CHECK(gog_cfg_set(&cfg, "mode", "fast") && gog_cfg_set(&cfg, "vsync", "0"));
    CHECK(!gog_cfg_get_bool(&cfg, "vsync", true) && gog_cfg_get_bool(&cfg, "missing", true));
    CHECK(gog_path_join(cfg.data_dir, sizeof(cfg.data_dir), sandbox, "data"));
    cfg.copy_data = false;
    CHECK(gog_save_launcher_config(prefix, &cfg));
    CHECK(gog_load_launcher_config(prefix, &loaded));
    CHECK(loaded.copy_data == false);
    CHECK(!strcmp(loaded.data_dir, cfg.data_dir) && !loaded.copy_data);
    CHECK(gog_cfg_get(&loaded, "mode") && !strcmp(gog_cfg_get(&loaded, "mode"), "fast"));
    CHECK(!gog_cfg_get_bool(&loaded, "vsync", true));

    CHECK(gog_path_join(source, sizeof(source), home, "GOG Games/TestGame/GameData"));
    CHECK(gog_mkdir_p(source));
    CHECK(gog_path_join(path, sizeof(path), source, "test.dat"));
    CHECK(gog_write_file_atomic(path, "fixture", 7));
    gog_auto_detect(&spec, &det);
#ifndef _WIN32
    CHECK(det.count >= 1);
#endif

    CHECK(gog_path_join(prefix, sizeof(prefix), sandbox, "install"));
    {
        char *args[] = { "gogsetup-test", "--auto-install", "--prefix", prefix,
                         "--source", source, "--opt", "mode=fast", "--opt", "vsync=0",
#ifdef _WIN32
                         "--no-shortcuts",
#endif
                         NULL };
        CHECK(gogsetup_run_main(&spec, (int)(sizeof(args) / sizeof(args[0])) - 1, args) == 0);
    }
    CHECK(gog_path_join(path, sizeof(path), prefix, "native.ini") && nonempty_file(path));
    text = gog_read_file_text(path, GOG_MAX_PATH + 128, &len);
    CHECK(text && strstr(text, "mode=fast\n") && strstr(text, "vsync=0\n"));
    free(text);
    CHECK(gog_path_join(path, sizeof(path), prefix, ".gogsetup-launcher.ini") && nonempty_file(path));
    CHECK(gog_load_launcher_config(prefix, &loaded));
    CHECK(loaded.copy_data == false);
    CHECK(gog_canonical_dir(source, found, sizeof(found)) && !strcmp(loaded.data_dir, found));
    CHECK(gog_path_join(path, sizeof(path), prefix, "gamedata") && !gog_is_dir(path));
    CHECK(gog_cfg_get(&loaded, "mode") && !strcmp(gog_cfg_get(&loaded, "mode"), "fast"));
    CHECK(!gog_cfg_get_bool(&loaded, "vsync", true));
#if defined(__linux__)
    CHECK(gog_path_join(path, sizeof(path), xdg, "applications/gogsetup-test.desktop") && nonempty_file(path));
    CHECK(gog_path_join(path, sizeof(path), home, ".local/bin/gogsetup-test") && nonempty_file(path));
#endif
    CHECK(gog_path_join(pkg, sizeof(pkg), sandbox, "pkg"));
    CHECK(gog_path_join(bin, sizeof(bin), pkg, "bin") && gog_mkdir_p(bin));
    spec.engine_exe_name = "test-engine.exe";
    spec.setup_exe_name = "test-setup.exe";
    CHECK(gog_path_join(path, sizeof(path), bin, spec.engine_exe_name));
    CHECK(gog_write_file_atomic(path, "engine", 6));
#ifndef _WIN32
    CHECK(chmod(path, 0755) == 0);
#endif
    CHECK(gog_path_join(path, sizeof(path), bin, spec.setup_exe_name));
    CHECK(gog_write_file_atomic(path, "setup", 5));
#ifndef _WIN32
    CHECK(chmod(path, 0755) == 0);
#endif
    CHECK(gog_path_join(path, sizeof(path), pkg, "CREDITS.md"));
    CHECK(gog_write_file_atomic(path, "credits", 7));
    CHECK(gog_path_join(path, sizeof(path), pkg, "manifests") && gog_mkdir_p(path));
    CHECK(gog_path_join(path, sizeof(path), pkg, "manifests/test.sha256"));
    CHECK(gog_write_file_atomic(path, "manifest", 8));
#ifdef _WIN32
    {
        char env[GOG_MAX_PATH + 32];
        int n = snprintf(env, sizeof(env), "GOGSETUP_PKG_DIR=%s", pkg);
        CHECK(n > 0 && (size_t)n < sizeof(env) && _putenv(env) == 0);
    }
#else
    CHECK(setenv("GOGSETUP_PKG_DIR", pkg, 1) == 0);
#endif
    CHECK(gog_path_join(prefix2, sizeof(prefix2), sandbox, "install-pkg"));
    {
        char *args[] = { "gogsetup-test", "--auto-install", "--prefix", prefix2,
                         "--source", source, "--no-shortcuts", NULL };
        CHECK(gogsetup_run_main(&spec, (int)(sizeof(args) / sizeof(args[0])) - 1, args) == 0);
    }
    CHECK(gog_path_join(bin, sizeof(bin), prefix2, "bin"));
    CHECK(gog_path_join(path, sizeof(path), bin, spec.engine_exe_name) && nonempty_file(path));
#ifndef _WIN32
    CHECK(access(path, X_OK) == 0);
#endif
    CHECK(gog_path_join(path, sizeof(path), bin, spec.setup_exe_name) && nonempty_file(path));
#ifndef _WIN32
    CHECK(access(path, X_OK) == 0);
#endif
    CHECK(gog_path_join(path, sizeof(path), prefix2, "CREDITS.md") && nonempty_file(path));
    CHECK(gog_path_join(path, sizeof(path), prefix2, "manifests/test.sha256") && nonempty_file(path));
    spec.engine_exe_name = name;
    spec.setup_exe_name = name;
#ifdef _WIN32
    CHECK(_putenv("GOGSETUP_PKG_DIR=") == 0);
#else
    CHECK(unsetenv("GOGSETUP_PKG_DIR") == 0);
#endif
    if (shots) {
        CHECK(gog_mkdir_p(shots));
        for (int i = 0; i < 3; ++i) {
            char step[2], filename[32];
            char *args[] = { "gogsetup-test", "--prefix", prefix, "--source", source,
                             "--step", step, "--screenshot", path, "--exit-after-ms", "100", NULL };
            step[0] = (char)('0' + i); step[1] = '\0';
            CHECK(snprintf(filename, sizeof(filename), "step%d.bmp", i) > 0);
            CHECK(gog_path_join(path, sizeof(path), shots, filename));
            CHECK(remove(path) == 0 || !gog_is_file(path));
            CHECK(gogsetup_run_main(&spec, 11, args) == 0);
            CHECK(nonempty_file(path));
        }
    }
    printf("PASS: paths, atomic files, config, detection, auto-install%s (sandbox: %s)\n",
           shots ? ", GUI screenshots" : "", sandbox);
    return 0;
}
