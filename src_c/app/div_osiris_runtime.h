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
#define DIV_OSI_RT_FACT_STR_CAP 512u
#define DIV_OSI_RT_FACT_LONG_POOL_BYTES (512u * 1024u)
#define DIV_OSI_RT_MAX_FLAGS 1024u
#define DIV_OSI_RT_MAX_DEF_DLGS 1024u
#define DIV_OSI_RT_MAX_STEPS 4096u
#define DIV_OSI_RT_MAX_ACTIONS 64u
#define DIV_OSI_RT_MAX_ACTION_ARGS 32u
#define DIV_OSI_RT_MAX_SERIAL_BYTES (2u * 1024u * 1024u)
#define DIV_OSI_RT_FIRE_OOM UINT32_MAX

typedef struct {
    uint8_t pred_sha256[32];
    uint64_t pred_len;
    uint8_t sarg0_sha256[32];
    uint64_t sarg0_len;
    int32_t iarg0;
    uint8_t active;
    /* 0 is absent/digest-only. 1 is inline in fact_sarg0[slot] (< 512 B).
     * 16..(16 + DIV_OSI_RT_FACT_LONG_POOL_BYTES - 1) is a 16-based byte offset
     * into fact_sarg0_long (>= 512 B). UINT32_MAX - 1 and UINT32_MAX mark empty tuples. */
    uint32_t sarg0_off;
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

typedef enum { DIV_OSI_Q_FALSE = 0, DIV_OSI_Q_TRUE = 1, DIV_OSI_Q_UNKNOWN = 2 } div_osi_query_res_t;
/* Represents string arguments known only by digest (legacy DVOS1/DVOS2 saves
 * or digest-only asserted facts) or bound strings emitted by relational actions
 * that are at least sizeof(val.str) bytes (512 or more). Carries the case-folded
 * SHA-256 digest and exact byte length (digest_len), preserving argument slot
 * alignment without truncating identifiers. Also used when passing digest-only
 * facts or bound strings >= sizeof(val.str) (512+ bytes) into
 * div_osi_rt_builtin_query_fn. */
#define DIV_OSI_RT_VAL_DIGEST 250u
typedef struct {
    uint8_t kind;
    uint8_t pad[3];
    int32_t i32;
    float f32;
    char str[512];
    uint8_t digest[32];
    uint64_t digest_len;
} div_osi_rt_val_t;

typedef struct {
    char action_name[48];
    uint32_t rule_node_id;
    char arg0[512];
    char arg1[512];
    int32_t iarg;
    int32_t iarg1;
    float farg;
    uint8_t has_iarg;
    uint8_t has_iarg1;
    uint8_t has_farg;
    uint8_t extra_arg_count;
    div_osi_rt_val_t args[DIV_OSI_RT_MAX_ACTION_ARGS];
    uint8_t arg_count;
} div_osi_rt_action_t;

typedef div_osi_query_res_t (*div_osi_rt_builtin_query_fn)(
    void *user, const char *name, const div_osi_rt_val_t *args, uint8_t argc,
    div_osi_rt_val_t *out_args, uint8_t *out_argc);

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
    char fact_sarg0[DIV_OSI_RT_MAX_FACTS][DIV_OSI_RT_FACT_STR_CAP];
    char fact_sarg0_long[DIV_OSI_RT_FACT_LONG_POOL_BYTES];
    uint32_t fact_sarg0_long_used;
} div_osiris_runtime_t;

/* Initializes or resets POD runtime storage. */
void div_osiris_rt_init(div_osiris_runtime_t *rt);
bool div_osiris_rt_has_stored_strings(const div_osiris_runtime_t *rt);
/* Emits the base DVOS2 payload when div_osiris_rt_has_stored_strings(rt) is
 * false, or DVOS3 (base plus a trailing DVFS1 section) when it is true.
 * Callers framing the payload MUST write "DVOS3\0\0\0" when it is true and
 * "DVOS2\0\0\0" otherwise. With out == NULL and cap == 0, writes the exact
 * required byte count to *out_len. Every valid runtime serializes within
 * DIV_OSI_RT_MAX_SERIAL_BYTES (2 MiB). */
div_status_t div_osiris_rt_serialize(const div_osiris_runtime_t *rt, uint8_t *out, size_t cap, size_t *out_len);
/* Accepts DVOS1, DVOS2, and DVOS3 payloads. Safe on
 * uninitialized or populated out_rt. Writes out_rt only on success and accepts
 * out_rt == NULL for validation alone. */
div_status_t div_osiris_rt_deserialize(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len);
/* Strictly loads legacy DVOS1 payloads (rejects arity-tagged fact states > 1). */
div_status_t div_osiris_rt_deserialize_v1(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len);
/* Strictly loads base-only DVOS2 (arity tags 0..3, rejects DVFS1). */
div_status_t div_osiris_rt_deserialize_v2(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len);
/* Strictly loads DVOS3 (arity tags 0..3, requires a valid trailing DVFS1 section). */
div_status_t div_osiris_rt_deserialize_v3(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len);
/* Reserves a flag/default-dialog slot (active=2) invisible to lookups and serialization; subsequent set upgrades it to active=1. */
bool div_osiris_rt_reserve_flag(div_osiris_runtime_t *rt, const char *key);
bool div_osiris_rt_reserve_default_dialog(div_osiris_runtime_t *rt, const char *npc);
bool div_osiris_rt_set_flag(div_osiris_runtime_t *rt, const char *key, int32_t value);
bool div_osiris_rt_get_flag(const div_osiris_runtime_t *rt, const char *key, int32_t *out_val);
bool div_osiris_rt_get_flag_digest(const div_osiris_runtime_t *rt, const uint8_t digest[32],
                                   uint64_t key_len, int32_t *out_val);
bool div_osiris_rt_set_default_dialog(div_osiris_runtime_t *rt, const char *npc, const char *dlg);
/* Returned pointer remains valid across subsequent insertions. */
const char *div_osiris_rt_get_default_dialog(const div_osiris_runtime_t *rt, const char *npc);
/* Asserts a DB fact directly without a RETE graph. Empty args (NULL/"" and 0)
 * satisfy nullary (arity 0) DB nodes as well as empty-tuple lookups; non-empty
 * args assert a parameterized (arity > 0) fact and do not satisfy nullary
 * (arity 0) DB nodes. Returns false without mutating rt if the fact is already
 * present or fact storage is full. Non-empty strings shorter than
 * DIV_OSI_RT_FACT_STR_CAP always use their dedicated fact_sarg0[slot] buffer
 * without pool contention. Strings at least that long use the runtime's inline
 * DIV_OSI_RT_FACT_LONG_POOL_BYTES (512 KiB) POD pool and fall back to digest-only
 * storage (sarg0_off = 0) if the pool lacks space. Inserting a new relational DB
 * fact through div_osiris_rt_fire_event variants still returns DIV_OSI_RT_FIRE_OOM
 * when the pool lacks space; reasserting an already-present digest-only fact (for
 * example, after loading a DVOS2 save) skips optional plaintext enrichment instead
 * of aborting dispatch. Init, deserialize, rollback, and freeing the
 * runtime reclaim pool space automatically. */
bool div_osiris_rt_assert_fact(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0);
bool div_osiris_rt_has_fact(const div_osiris_runtime_t *rt, const char *pred);
/* Propositional 3-valued Kleene RETE evaluation treats RelOp and named external
 * Builtin queries as opaque predicates: TRI_UNKNOWN unless an explicit upstream
 * input is proven TRI_FALSE. Parentless named Builtins yield TRI_UNKNOWN so
 * NotAnd does not falsely fire. */
/* All div_osiris_rt_fire_event variants use the same per-slot buffers and inline
 * long-string pool as div_osiris_rt_assert_fact.
 * When inserting a new fact with a string argument at least DIV_OSI_RT_FACT_STR_CAP
 * bytes long that cannot fit in fact_sarg0_long, non-relational DB events fall back
 * to digest-only storage, while relational DB events return DIV_OSI_RT_FIRE_OOM
 * without modifying rt. Reasserting an already-present digest-only fact (such as one
 * loaded from DVOS2) enriches it in place when space permits and otherwise leaves
 * the existing digest-only slot intact without aborting dispatch.
 * Returns DIV_OSI_RT_FIRE_OOM without modifying rt or invoking callbacks if scratch
 * or string allocation fails or persistent DB fact storage is full.
 * Transient non-DB events still evaluate and invoke callbacks without evicting active facts. */
uint32_t div_osiris_rt_fire_event_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                     const char *event_name, const char *sarg0, int32_t iarg0,
                                     void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user);
uint32_t div_osiris_rt_fire_event(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                  const char *event_name, const char *sarg0, int32_t iarg0,
                                  div_osi_rt_action_t *out_actions, uint32_t max_actions);

/* Arity-disambiguated variants: arity_kind 0=auto (for shared-name nullary +
 * parameterized DB overloads, sarg0==NULL && iarg0==0 targets nullary while
 * non-NULL sarg0 or nonzero iarg0 targets parameterized), 1=nullary (arity 0
 * only), 2=parameterized (arity > 0 only). */
uint32_t div_osiris_rt_fire_event_with_arity_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                                const char *event_name, uint8_t arity_kind,
                                                const char *sarg0, int32_t iarg0,
                                                void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user);
uint32_t div_osiris_rt_fire_event_with_arity_cb_q(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                                  const char *event_name, uint8_t arity_kind,
                                                  const char *sarg0, int32_t iarg0,
                                                  void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user,
                                                  div_osi_rt_builtin_query_fn query_cb, void *query_user);
uint32_t div_osiris_rt_fire_event_q(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                    const char *event_name, const char *sarg0, int32_t iarg0,
                                    div_osi_rt_action_t *out_actions, uint32_t max_actions,
                                    div_osi_rt_builtin_query_fn query_cb, void *query_user);
uint32_t div_osiris_rt_fire_event_with_arity(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                             const char *event_name, uint8_t arity_kind,
                                             const char *sarg0, int32_t iarg0,
                                             div_osi_rt_action_t *out_actions, uint32_t max_actions);

#ifdef __cplusplus
}
#endif

#endif
