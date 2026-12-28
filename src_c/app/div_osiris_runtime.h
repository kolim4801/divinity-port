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

#define DIV_OSI_RT_MAX_FACTS 1024u
#define DIV_OSI_RT_MAX_FLAGS 1024u
#define DIV_OSI_RT_MAX_DEF_DLGS 1024u
#define DIV_OSI_RT_MAX_STEPS 4096u
#define DIV_OSI_RT_MAX_ACTIONS 64u
#define DIV_OSI_RT_MAX_SERIAL_BYTES (256u * 1024u)
#define DIV_OSI_RT_FIRE_OOM UINT32_MAX

typedef struct {
    uint8_t pred_sha256[32];
    uint64_t pred_len;
    uint8_t sarg0_sha256[32];
    uint64_t sarg0_len;
    int32_t iarg0;
    uint8_t active;
    uint8_t reserved[3];
} div_osi_rt_fact_t;

typedef struct {
    uint8_t key_sha256[32];
    uint64_t key_len;
    int32_t value;
    uint8_t active;
    uint8_t reserved[3];
} div_osi_rt_flag_t;

typedef struct {
    uint8_t npc_sha256[32];
    uint64_t npc_len;
    char dialog_name[64];
    uint8_t active;
    uint8_t reserved[3];
} div_osi_rt_defdlg_t;

typedef struct {
    char action_name[48];
    uint32_t rule_node_id;
    char arg0[512];
    char arg1[512];
    int32_t iarg;
    uint8_t has_iarg;
    uint8_t reserved[3];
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

/* Initializes or resets POD runtime storage. */
void div_osiris_rt_init(div_osiris_runtime_t *rt);
/* With out == NULL and cap == 0, writes the exact required byte count to *out_len. */
div_status_t div_osiris_rt_serialize(const div_osiris_runtime_t *rt, uint8_t *out, size_t cap, size_t *out_len);
/* With out_rt == NULL, validates without mutation; errors never partially mutate out_rt. Safe on uninitialized or populated out_rt. */
div_status_t div_osiris_rt_deserialize(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len);
/* Reserves a flag/default-dialog slot (active=2) invisible to lookups and serialization; subsequent set upgrades it to active=1. */
bool div_osiris_rt_reserve_flag(div_osiris_runtime_t *rt, const char *key);
bool div_osiris_rt_reserve_default_dialog(div_osiris_runtime_t *rt, const char *npc);
bool div_osiris_rt_set_flag(div_osiris_runtime_t *rt, const char *key, int32_t value);
bool div_osiris_rt_get_flag(const div_osiris_runtime_t *rt, const char *key, int32_t *out_val);
bool div_osiris_rt_set_default_dialog(div_osiris_runtime_t *rt, const char *npc, const char *dlg);
/* Returned pointer remains valid across subsequent insertions. */
const char *div_osiris_rt_get_default_dialog(const div_osiris_runtime_t *rt, const char *npc);
bool div_osiris_rt_assert_fact(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0);
bool div_osiris_rt_has_fact(const div_osiris_runtime_t *rt, const char *pred);
/* Propositional 3-valued Kleene RETE evaluation treats RelOp and named external
 * Builtin queries as opaque predicates: TRI_UNKNOWN unless an explicit upstream
 * input is proven TRI_FALSE. Parentless named Builtins yield TRI_UNKNOWN so
 * NotAnd does not falsely fire. */
/* Returns DIV_OSI_RT_FIRE_OOM without modifying rt or invoking callbacks if scratch
 * allocation fails or persistent DB fact storage is full. Transient non-DB events
 * still evaluate and invoke callbacks without evicting active facts. */
uint32_t div_osiris_rt_fire_event_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                     const char *event_name, const char *sarg0, int32_t iarg0,
                                     void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user);
/* Returns DIV_OSI_RT_FIRE_OOM without modifying rt or invoking callbacks if scratch
 * allocation fails or persistent DB fact storage is full. Transient non-DB events
 * still evaluate and invoke callbacks without evicting active facts. */
uint32_t div_osiris_rt_fire_event(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                  const char *event_name, const char *sarg0, int32_t iarg0,
                                  div_osi_rt_action_t *out_actions, uint32_t max_actions);

#ifdef __cplusplus
}
#endif

#endif
