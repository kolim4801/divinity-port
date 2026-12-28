/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_OSIRIS_RUNTIME_H
#define DIV_OSIRIS_RUNTIME_H

#include "divinity/osiris.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_OSI_RT_MAX_FACTS 256u
#define DIV_OSI_RT_MAX_FLAGS 128u
#define DIV_OSI_RT_MAX_DEF_DLGS 128u
#define DIV_OSI_RT_MAX_STEPS 4096u
#define DIV_OSI_RT_MAX_ACTIONS 64u
#define DIV_OSI_RT_FIRE_OOM UINT32_MAX

typedef struct {
    char pred[48];
    uint8_t pred_sha256[32];
    size_t pred_len;
    char sarg0[48];
    uint8_t sarg0_sha256[32];
    size_t sarg0_len;
    int32_t iarg0;
    uint8_t active;
    uint8_t reserved[3];
} div_osi_rt_fact_t;

typedef struct {
    char key[48];
    int32_t value;
    uint8_t active;
    uint8_t reserved[3];
} div_osi_rt_flag_t;

typedef struct {
    char npc_name[48];
    char dialog_name[48];
    uint8_t active;
    uint8_t reserved[3];
} div_osi_rt_defdlg_t;

typedef struct {
    char action_name[48];
    uint32_t rule_node_id;
} div_osi_rt_action_t;

typedef struct {
    div_osi_rt_fact_t facts[DIV_OSI_RT_MAX_FACTS];
    uint32_t fact_count;
    uint32_t fact_cursor;
    div_osi_rt_flag_t flags[DIV_OSI_RT_MAX_FLAGS];
    uint32_t flag_count;
    div_osi_rt_defdlg_t defdlgs[DIV_OSI_RT_MAX_DEF_DLGS];
    uint32_t defdlg_count;
    uint32_t total_steps;
    uint32_t total_rules_fired;
    uint32_t active_node_marks[512];
} div_osiris_runtime_t;

void div_osiris_rt_init(div_osiris_runtime_t *rt);
void div_osiris_rt_set_flag(div_osiris_runtime_t *rt, const char *key, int32_t value);
bool div_osiris_rt_get_flag(const div_osiris_runtime_t *rt, const char *key, int32_t *out_val);
void div_osiris_rt_set_default_dialog(div_osiris_runtime_t *rt, const char *npc, const char *dlg);
const char *div_osiris_rt_get_default_dialog(const div_osiris_runtime_t *rt, const char *npc);
bool div_osiris_rt_assert_fact(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0);
bool div_osiris_rt_has_fact(const div_osiris_runtime_t *rt, const char *pred);
/* Returns DIV_OSI_RT_FIRE_OOM without modifying rt or invoking callbacks if scratch allocation fails. */
uint32_t div_osiris_rt_fire_event_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                     const char *event_name, const char *sarg0, int32_t iarg0,
                                     void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user);
/* Returns DIV_OSI_RT_FIRE_OOM without modifying rt or invoking callbacks if scratch allocation fails. */
uint32_t div_osiris_rt_fire_event(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                  const char *event_name, const char *sarg0, int32_t iarg0,
                                  div_osi_rt_action_t *out_actions, uint32_t max_actions);

#ifdef __cplusplus
}
#endif

#endif
