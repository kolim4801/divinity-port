/* SPDX-License-Identifier: GPL-3.0-or-later */
#define DIVINITY_SETUP_SPEC_TEST
#include "../installer/divinity_setup_spec.c"
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto cleanup; } } while (0)

static bool make_file(const char *root, const char *relative)
{
    char path[GOG_MAX_PATH], parent[GOG_MAX_PATH];
    return gog_path_join(path, sizeof(path), root, relative) &&
           gog_parent_dir(parent, sizeof(parent), path) && gog_mkdir_p(parent) &&
           gog_write_file_atomic(path, "x", 1);
}
static bool has_arg(const char *const *argv, size_t count, const char *arg)
{
    for (size_t i = 0; i < count; ++i) if (!strcmp(argv[i], arg)) return true;
    return false;
}
int main(void)
{
    const char *base = getenv("TMPDIR"), *argv[32];
    char sandbox[GOG_MAX_PATH] = "", name[80], dd[GOG_MAX_PATH], bd[GOG_MAX_PATH];
    char wrapped[GOG_MAX_PATH], app[GOG_MAX_PATH], incomplete[GOG_MAX_PATH];
    char prefix[GOG_MAX_PATH], path[GOG_MAX_PATH], found[GOG_MAX_PATH], expected[GOG_MAX_PATH];
    char buf[8192], err[256], *text = NULL; size_t count, len; int result = 1;
    GogLauncherConfig cfg;
    if (!base || !*base) base = "/srv/storage/tmp";
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(name, sizeof(name), "divinity-setup-test-%lu-%u", (unsigned long)time(NULL), i);
        CHECK(gog_path_join(sandbox, sizeof(sandbox), base, name));
        if (!gog_is_dir(sandbox) && !gog_is_file(sandbox)) break;
        sandbox[0] = '\0';
    }
    CHECK(*sandbox && gog_mkdir_p(sandbox));
    CHECK(gog_path_join(dd, sizeof(dd), sandbox, "dd"));
    CHECK(gog_path_join(bd, sizeof(bd), sandbox, "bd"));
    CHECK(gog_path_join(wrapped, sizeof(wrapped), sandbox, "wrapped"));
    CHECK(gog_path_join(app, sizeof(app), wrapped, "app"));
    CHECK(gog_path_join(incomplete, sizeof(incomplete), sandbox, "incomplete"));
    CHECK(gog_path_join(prefix, sizeof(prefix), sandbox, "prefix") && gog_mkdir_p(prefix));
    CHECK(make_file(dd, "Main/Startup/Story.000") && make_file(dd, "Dat/Sound.cmp"));
    CHECK(make_file(bd, "Acts/Act1/Dynamic/osinames.000") && make_file(bd, "Acts/Act1/Voice/voice.cmp"));
    CHECK(make_file(app, "main/startup/story.000") && make_file(app, "dat/sound.cmp"));
    CHECK(make_file(incomplete, "main/startup/story.000"));
    CHECK(resolve_data_dir(dd, found, sizeof(found)) && gog_canonical_dir(dd, expected, sizeof(expected)) && !strcmp(found, expected));
    CHECK(resolve_data_dir(bd, found, sizeof(found)) && gog_canonical_dir(bd, expected, sizeof(expected)) && !strcmp(found, expected));
    CHECK(resolve_data_dir(wrapped, found, sizeof(found)) && gog_canonical_dir(app, expected, sizeof(expected)) && !strcmp(found, expected));
    CHECK(!resolve_data_dir(incomplete, found, sizeof(found)));
    CHECK(resolve_secondary_dir(bd, found, sizeof(found)) && !resolve_secondary_dir(dd, found, sizeof(found)));
    gog_cfg_defaults(&divinity_spec, &cfg);
    CHECK(gog_path_join(path, sizeof(path), prefix, "divinity-settings.ini"));
    { const char *initial = "[game]\ncampaign = old # comment\n[custom]\nkeep_me = yes # preserve\n";
      CHECK(gog_write_file_atomic(path, initial, strlen(initial))); }
    CHECK(gog_cfg_set(&cfg, "campaign", "bd") && gog_cfg_set(&cfg, "nightmare", "true"));
    CHECK(write_native_config(prefix, dd, bd, &cfg, err, sizeof(err)));
    text = gog_read_file_text(path, 1024 * 1024, &len);
    CHECK(text && strstr(text, "[custom]\nkeep_me = yes # preserve") && strstr(text, "campaign = bd # comment") && strstr(text, "nightmare = 1") && strstr(text, "[display]"));
    CHECK(gog_path_join(path, sizeof(path), prefix, "saves") && gog_is_dir(path));
    count = build_launch_argv(prefix, "engine", dd, bd, &cfg, buf, sizeof(buf), argv, 32);
    CHECK(count > 0 && !strcmp(argv[0], "engine") && has_arg(argv, count, bd) && !has_arg(argv, count, dd));
    CHECK(has_arg(argv, count, "--campaign") && has_arg(argv, count, "--modern-balance") && has_arg(argv, count, "--widescreen") && has_arg(argv, count, "--hd2d") && has_arg(argv, count, "--nightmare") && has_arg(argv, count, "--start-menu") && has_arg(argv, count, "1280") && has_arg(argv, count, "720"));
    result = 0;
cleanup:
    free(text);
    if (*sandbox && !gog_remove_tree(sandbox)) { fprintf(stderr, "Could not remove test directory\n"); result = 1; }
    return result;
}
