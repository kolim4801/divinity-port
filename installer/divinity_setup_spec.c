/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gogsetup_core.h"
#include "gogsetup_wizard.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INI_LIMIT (1024u * 1024u)

static bool has_file(const char *dir, const char *name)
{
    char path[GOG_MAX_PATH];
    return gog_ci_find(dir, name, path, sizeof(path)) && gog_is_file(path);
}
static bool resolve_source(const char *cand, char *out, size_t cap, bool bd_only)
{
    char app[GOG_MAX_PATH];
    const char *dirs[2] = { cand, app };
    if (!cand || !gog_path_join(app, sizeof(app), cand, "app")) return false;
    for (size_t i = 0; i < 2; ++i) {
        bool bd = has_file(dirs[i], "Acts/Act1/Dynamic/osinames.000") &&
                  has_file(dirs[i], "Acts/Act1/Voice/voice.cmp");
        bool dd = !bd_only && has_file(dirs[i], "main/startup/story.000") &&
                  has_file(dirs[i], "dat/sound.cmp");
        if ((bd || dd) && gog_canonical_dir(dirs[i], out, cap)) return true;
    }
    return false;
}
static bool resolve_data_dir(const char *cand, char *out, size_t cap)
{ return resolve_source(cand, out, cap, false); }
static bool resolve_secondary_dir(const char *cand, char *out, size_t cap)
{ return resolve_source(cand, out, cap, true); }

static const char *const gog_ids[] = { "1207658957", "1207658958", NULL };
static const char *const folder_hints[] = { "Divine Divinity", "GOG Games/Divine Divinity", "Beyond Divinity", "GOG Games/Beyond Divinity", NULL };
static const char *const exe_prefixes[] = { "setup_divine_divinity", "setup_beyond_divinity", NULL };
static const char *const secondary_hints[] = { "Beyond Divinity", "GOG Games/Beyond Divinity", NULL };
static const GogOptionSpec options[] = {
    { .key="campaign", .label="Campaign", .kind=GOG_OPT_CHOICE, .default_val="dd1", .choice_labels={"Divine Divinity", "Beyond Divinity", "LMK Museum", "Rift"}, .choice_vals={"dd1", "bd", "lmk", "rift"}, .choice_count=4 },
    { .key="rules", .label="Rules Balance", .kind=GOG_OPT_CHOICE, .default_val="modern", .choice_labels={"Modern Balance", "Vanilla 2002"}, .choice_vals={"modern", "vanilla"}, .choice_count=2 },
    { .key="resolution", .label="Resolution", .kind=GOG_OPT_CHOICE, .default_val="1280x720", .choice_labels={"1280x720", "1920x1080", "1600x900", "1024x768"}, .choice_vals={"1280x720", "1920x1080", "1600x900", "1024x768"}, .choice_count=4 },
    { .key="aspect", .label="Aspect Ratio", .kind=GOG_OPT_CHOICE, .default_val="widescreen", .choice_labels={"Widescreen", "4:3 Classic"}, .choice_vals={"widescreen", "4:3"}, .choice_count=2 },
    { .key="borders", .label="4:3 Side Borders", .kind=GOG_OPT_CHOICE, .default_val="art", .choice_labels={"Art", "Off", "Controller", "Touch"}, .choice_vals={"art", "off", "controller", "touch"}, .choice_count=4 },
    { .key="hd2d", .label="HD-2D Visuals", .kind=GOG_OPT_BOOL, .default_val="true" },
    { .key="nightmare", .label="Nightmare Mode", .kind=GOG_OPT_BOOL, .default_val="false" },
    { .key="start_menu", .label="Open Title Menu", .kind=GOG_OPT_BOOL, .default_val="true" }
};
static const char *value(const GogLauncherConfig *cfg, size_t i)
{
    const char *v = gog_cfg_get(cfg, options[i].key);
    if (options[i].kind == GOG_OPT_BOOL)
        return gog_cfg_get_bool(cfg, options[i].key, !strcmp(options[i].default_val, "true")) ? "1" : "0";
    return v ? v : options[i].default_val;
}
static bool append(char *out, size_t *used, const char *s, size_t n)
{
    if (n > INI_LIMIT - *used) return false;
    memcpy(out + *used, s, n); *used += n; return true;
}
static bool append_missing(char *out, size_t *used, int section, bool seen[8], const GogLauncherConfig *cfg)
{
    static const int sections[] = {0, 0, 1, 1, 1, 1, 0, 0};
    for (size_t i = 0; i < 8; ++i) if (sections[i] == section && !seen[i]) {
        if (*used && out[*used - 1] != '\n' && !append(out, used, "\n", 1)) return false;
        if (!append(out, used, options[i].key, strlen(options[i].key)) ||
            !append(out, used, " = ", 3) || !append(out, used, value(cfg, i), strlen(value(cfg, i))) ||
            !append(out, used, "\n", 1)) return false;
        seen[i] = true;
    }
    return true;
}
static bool write_native_config(const char *prefix, const char *data_dir, const char *secondary_dir,
                                const GogLauncherConfig *cfg, char *err, size_t err_cap)
{
    char path[GOG_MAX_PATH], saves[GOG_MAX_PATH], *input = NULL, *output = NULL;
    size_t len = 0, used = 0; bool missing = false, ok = false, seen[8] = {false};
    bool section_seen[2] = {false}; int section = -1;
    static const int sections[] = {0, 0, 1, 1, 1, 1, 0, 0};
    (void)data_dir; (void)secondary_dir;
    if (!cfg || !gog_path_join(saves, sizeof(saves), prefix, "saves") || !gog_mkdir_p(saves) ||
        !gog_path_join(path, sizeof(path), prefix, "divinity-settings.ini")) goto done;
    input = malloc(INI_LIMIT + 1u); output = malloc(INI_LIMIT + 1u);
    if (!input || !output) goto done;
    if (!gog_read_file_bounded(path, input, INI_LIMIT, &len, &missing) && !missing) goto done;
    if (memchr(input, '\0', len)) goto done;
    for (size_t pos = 0; pos < len;) {
        size_t end = pos, a, b, eq; int next = -2; bool replaced = false;
        while (end < len && input[end] != '\n') ++end;
        a = pos; b = end;
        while (a < b && isspace((unsigned char)input[a])) ++a;
        while (b > a && isspace((unsigned char)input[b-1])) --b;
        if (a < b && input[a] == '[') {
            size_t close = a + 1;
            while (close < b && input[close] != ']') ++close;
            if (close < b) {
                next = -1;
                if (close-a == 5 && !gog_strncasecmp(input+a+1, "game", 4)) next = 0;
                if (close-a == 8 && !gog_strncasecmp(input+a+1, "display", 7)) next = 1;
                if (section >= 0 && !append_missing(output, &used, section, seen, cfg)) goto done;
                section = next; if (section >= 0) section_seen[section] = true;
            }
        } else if (section >= 0 && a < b && input[a] != '#' && input[a] != ';') {
            eq = a; while (eq < b && input[eq] != '=') ++eq;
            size_t key_end = eq; while (key_end > a && isspace((unsigned char)input[key_end-1])) --key_end;
            for (size_t i = 0; eq < b && i < 8; ++i) if (sections[i] == section && strlen(options[i].key) == key_end-a && !gog_strncasecmp(input+a, options[i].key, key_end-a)) {
                size_t comment = eq + 1;
                while (comment < end && input[comment] != '#' && input[comment] != ';') ++comment;
                size_t suffix = comment;
                while (suffix > eq + 1 && (input[suffix-1] == ' ' || input[suffix-1] == '\t')) --suffix;
                if (!append(output, &used, input+pos, eq+1-pos) || !append(output, &used, " ", 1) ||
                    !append(output, &used, value(cfg, i), strlen(value(cfg, i))) ||
                    (comment < end && !append(output, &used, input+suffix, end-suffix))) goto done;
                if (comment == end && end > pos && input[end-1] == '\r' && !append(output, &used, "\r", 1)) goto done;
                if (end < len && !append(output, &used, "\n", 1)) goto done;
                seen[i] = true; replaced = true; break;
            }
        }
        if (!replaced && !append(output, &used, input+pos, end-pos+(end<len))) goto done;
        pos = end + (end < len);
    }
    if (section >= 0 && !append_missing(output, &used, section, seen, cfg)) goto done;
    for (int s = 0; s < 2; ++s) if (!section_seen[s]) {
        const char *header = s ? "[display]\n" : "[game]\n";
        if (used && output[used-1] != '\n' && !append(output, &used, "\n", 1)) goto done;
        if (!append(output, &used, header, strlen(header)) || !append_missing(output, &used, s, seen, cfg)) goto done;
    }
    ok = gog_write_file_atomic(path, output, used);
done:
    free(input); free(output);
    if (!ok && err && err_cap) snprintf(err, err_cap, "Could not write native configuration");
    return ok;
}
static size_t build_launch_argv(const char *prefix, const char *exe, const char *data_dir,
                                const char *secondary_dir, const GogLauncherConfig *cfg,
                                char *buf, size_t cap, const char **argv, size_t max)
{
    char saves[GOG_MAX_PATH], width[16], height[16], tail; unsigned w, h;
    const char *campaign, *aspect, *data;
    const char *args[24]; size_t n = 0, used = 0;
    if (!prefix || !exe || !data_dir || !cfg || !buf || !argv || !gog_path_join(saves, sizeof(saves), prefix, "saves")) return 0;
    campaign = value(cfg, 0); aspect = value(cfg, 3);
    data = !strcmp(campaign, "bd") && secondary_dir && *secondary_dir ? secondary_dir : data_dir;
    if (sscanf(value(cfg, 2), "%ux%u%c", &w, &h, &tail) != 2 || !w || !h) { w = 1280; h = 720; }
    snprintf(width, sizeof(width), "%u", w); snprintf(height, sizeof(height), "%u", h);
#define ARG(x) (args[n++] = (x))
    ARG(exe); ARG("--campaign"); ARG(campaign); ARG("--data-dir"); ARG(data); ARG("--save-dir"); ARG(saves);
    ARG("--width"); ARG(width); ARG("--height"); ARG(height); ARG("--aspect"); ARG(aspect); ARG("--borders"); ARG(value(cfg, 4));
    ARG(!strcmp(value(cfg, 1), "modern") ? "--modern-balance" : "--vanilla-rules");
    if (!strcmp(aspect, "widescreen")) ARG("--widescreen");
    if (gog_cfg_get_bool(cfg, "hd2d", true)) ARG("--hd2d");
    if (gog_cfg_get_bool(cfg, "nightmare", false)) ARG("--nightmare");
    if (gog_cfg_get_bool(cfg, "start_menu", true)) ARG("--start-menu");
#undef ARG
    if (n > max) return 0;
    for (size_t i = 0; i < n; ++i) {
        size_t length = strlen(args[i]) + 1;
        if (length > cap - used) return 0;
        memcpy(buf + used, args[i], length); argv[i] = buf + used; used += length;
    }
    return n;
}
static const GogPortSpec divinity_spec = {
    .port_id="divinity-port", .display_name="Divinity Native Port", .version="5.0.1",
    .engine_exe_name="divinity-port", .setup_exe_name="divinity-setup-gui",
    .website_url="https://goodoldgames.dev/en/page/divinity", .repo_url="https://github.com/kolim4801/divinity-port",
    .disclaimer="Clean-room software licensed under GPL-3.0-or-later. Contains no game data; requires your own copy of Divine Divinity and/or Beyond Divinity (GOG). Not affiliated with Larian Studios or GOG.",
    .default_win_dir="DivinityPort", .default_unix_dir="divinity-port",
    .source_label="Divine Divinity data", .source_hint="Select your Divine Divinity (or Beyond Divinity) install folder or GOG installer.",
    .gog_ids=gog_ids, .folder_hints=folder_hints, .gog_exe_prefixes=exe_prefixes,
    .has_secondary_source=true, .secondary_optional=true, .secondary_label="Beyond Divinity data (optional)", .secondary_folder_hints=secondary_hints,
    .options=options, .option_count=sizeof(options)/sizeof(options[0]), .resolve_data_dir=resolve_data_dir,
    .resolve_secondary_dir=resolve_secondary_dir, .write_native_config=write_native_config, .build_launch_argv=build_launch_argv
};
#ifndef DIVINITY_SETUP_SPEC_TEST
int main(int argc, char **argv) { return gogsetup_run_main(&divinity_spec, argc, argv); }
#endif
