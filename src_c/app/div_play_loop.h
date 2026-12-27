/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_PLAY_LOOP_H
#define DIV_PLAY_LOOP_H

#include "divinity/abi.h"
#include "divinity/borders.h"
#include "divinity/formats.h"
#include "divinity/ui.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    div_campaign_id_t campaign;
    const char *data_dir;
    const char *save_dir;
    const char *save_file;
    const char *import_retail_save;
    uint32_t start_map_or_act;
    uint32_t width;
    uint32_t height;
    uint32_t rules;
    uint32_t pan_speed_pct;
    uint32_t max_frames;
    int32_t start_cam_tx;
    int32_t start_cam_ty;
    bool has_cam;
    bool hd2d;
    bool headless;
    bool start_menu;
    div_ui_screen_t initial_ui_screen;
    div_aspect_mode_t aspect;
    div_border_mode_t borders;
    bool coop_host;
    bool coop_join;
    char coop_ip[64];
    uint16_t coop_port;
    const char *input_script;
} div_play_config_t;

/* Populate a view from a temporary sim and draw the specified retail UI screen over fb. */
div_status_t div_play_render_ui_overlay(const char *data_dir, bool is_bd, div_ui_screen_t screen,
                                        div_framebuffer_t *fb);

int div_play_run_interactive(const div_play_config_t *cfg);

/* Helper shared by screenshot mode in main.c to get authentic DD1 bank-1 hero + NPC overlays. */
size_t div_play_dd1_showcase_actors(int64_t hero_wx, int64_t hero_wy,
                                    div_world_actor_overlay_t *out_actors,
                                    size_t max_actors);
#endif
