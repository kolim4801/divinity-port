/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIVINITY_OSIRIS_H
#define DIVINITY_OSIRIS_H

#include "divinity/abi.h"
#include <assert.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_OSIRIS_IR_MAGIC UINT32_C(0x4F534952)
#define DIV_OSIRIS_IR_VERSION UINT32_C(1)
#define DIV_OSIRIS_MAX_FACTS 512u
#define DIV_OSIRIS_MAX_RULES 256u
#define DIV_OSIRIS_MAX_GOALS 128u
#define DIV_OSIRIS_MAX_STRINGS 1024u
#define DIV_OSIRIS_MAX_EVENTS 128u
#define DIV_OSIRIS_MAX_STRING_LEN 128u
#define DIV_OSIRIS_BANNER_LEN 96u
#define DIV_OSIRIS_RUNTIME_LEN 32u
#define DIV_OSIRIS_WORK_BUDGET 64u
#define DIV_OSIRIS_STORY_HEADER_END 0xbau
#define DIV_OSIRIS_XOR_KEY UINT8_C(0xAD)
#define DIV_OSIRIS_MAX_STORY_FILE_BYTES (64u * 1024u * 1024u)

typedef enum {
    DIV_OSIRIS_FMT_DD1_STORY000 = 1,
    DIV_OSIRIS_FMT_BD_OSINAMES000 = 2
} div_osiris_story_format_t;

typedef enum {
    DIV_OSIRIS_GOAL_INACTIVE = 0,
    DIV_OSIRIS_GOAL_ACTIVE = 1,
    DIV_OSIRIS_GOAL_COMPLETED = 2
} div_osiris_goal_state_t;

typedef enum {
    DIV_OSIRIS_ACT_NONE = 0,
    DIV_OSIRIS_ACT_ASSERT_FACT = 1,
    DIV_OSIRIS_ACT_RETRACT_FACT = 2,
    DIV_OSIRIS_ACT_COMPLETE_GOAL = 3,
    DIV_OSIRIS_ACT_EMIT_EVENT = 4
} div_osiris_action_kind_t;

typedef struct {
    uint32_t id;
    uint32_t arg0;
    uint32_t arg1;
    uint8_t active;
    uint8_t reserved[3];
} div_osiris_fact_t;

typedef struct {
    uint32_t id;
    uint32_t cond_fact_id;
    uint32_t action_kind;
    uint32_t target_id;
    uint32_t arg0;
    uint32_t arg1;
    uint8_t enabled;
    uint8_t reserved[3];
} div_osiris_rule_t;

typedef struct {
    uint32_t id;
    uint32_t state;
    uint32_t parent_id;
    uint32_t reserved;
} div_osiris_goal_t;

typedef struct {
    uint32_t event_id;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t tick;
} div_osiris_event_t;

typedef struct {
    uint32_t id;
    uint32_t length;
    uint8_t text[DIV_OSIRIS_MAX_STRING_LEN];
} div_osiris_string_t;

typedef struct {
    uint32_t format;
    uint8_t major;
    uint8_t minor;
    uint8_t reserved0[2];
    uint32_t section_offset;
    uint32_t section_word0;
    uint32_t section_word1;
    uint32_t string_count;
    uint32_t banner_len;
    uint32_t runtime_len;
    uint8_t banner[DIV_OSIRIS_BANNER_LEN];
    uint8_t runtime[DIV_OSIRIS_RUNTIME_LEN];
} div_osiris_story_info_t;

typedef struct {
    uint32_t id;
    uint32_t arity;
    uint32_t tail_count;
    uint32_t node_id;
    uint8_t func_type;
    char name[DIV_OSIRIS_MAX_STRING_LEN];
} div_osiris_compiled_func_t;

typedef struct {
    div_osiris_story_info_t info;
    uint32_t func_count;
    uint32_t rete_node_count;
    uint32_t stored_func_count;
    div_osiris_compiled_func_t *funcs;
    size_t funcs_end_offset;
} div_osiris_compiled_story_t;

#define DIV_OSIRIS_CALL_MAX_ARGS 8u
#define DIV_OSIRIS_GOAL_MAX_LINKS 8u

typedef struct {
    uint8_t tag;
    uint8_t str_sub;
    uint8_t reserved[2];
    uint32_t type_id;
    int32_t int_val;
    float float_val;
    char str_val[DIV_OSIRIS_MAX_STRING_LEN];
} div_osiris_call_arg_t;

typedef struct {
    char name[64];
    uint8_t flag;
    uint8_t argc;
    uint8_t neg;
    uint8_t is_marker;
    uint32_t goal_id;
    uint8_t is_exit;
    uint8_t reserved[3];
    div_osiris_call_arg_t args[DIV_OSIRIS_CALL_MAX_ARGS];
} div_osiris_call_t;

typedef struct {
    uint32_t id;
    char name[96];
    uint8_t completed;
    uint8_t state;
    uint8_t parent_count;
    uint8_t subgoal_count;
    uint32_t parent_ids[DIV_OSIRIS_GOAL_MAX_LINKS];
    uint32_t subgoal_ids[DIV_OSIRIS_GOAL_MAX_LINKS];
    uint32_t init_offset;
    uint32_t init_count;
    uint32_t exit_offset;
    uint32_t exit_count;
} div_osiris_goal_record_t;

typedef struct {
    char npc_name[64];
    char dialog_name[64];
    char quest_name[64];
} div_osiris_npc_dialog_bind_t;

typedef struct {
    char npc_name[64];
    char table_name[64];
    int32_t buy_pct;
    int32_t sell_pct;
    int32_t gold;
    uint8_t is_trader;
    uint8_t reserved[3];
} div_osiris_trade_bind_t;

typedef struct {
    char subject[64];
    char target[64];
    int32_t value;
    uint32_t kind; /* 0=guard, 1=alignment, 2=relation, 3=hitpoints */
} div_osiris_npc_attr_bind_t;

typedef struct {
    char dialog_name[64];
    char quest_name[64];
    char event_name[64];
    int32_t status;
} div_osiris_quest_event_bind_t;

typedef enum { DIV_OSI_VAL_NONE = 0, DIV_OSI_VAL_INT = 1, DIV_OSI_VAL_FLOAT = 2, DIV_OSI_VAL_STR = 3 } div_osiris_val_kind_t;
typedef struct { uint8_t kind; uint8_t pad[3]; int32_t i32; float f32; uint32_t str_off; } div_osiris_val_t;
typedef struct { uint8_t col; uint8_t pad[3]; div_osiris_val_t val; } div_osiris_adapter_const_t;
typedef struct { uint32_t id; uint32_t const_offset; uint8_t const_count; uint8_t o2i_len; uint8_t i2o_len; uint8_t pad; uint32_t o2i_offset; uint32_t i2o_offset; } div_osiris_adapter_t;
typedef struct { uint32_t val_offset; uint8_t col_count; uint8_t pad[3]; } div_osiris_init_fact_t;
typedef struct { uint32_t id; uint8_t arity; uint8_t pad[3]; uint32_t fact_offset; uint32_t fact_count; } div_osiris_init_db_t;
typedef struct { uint8_t is_var; uint8_t var_slot; uint8_t pad[2]; div_osiris_val_t val; } div_osiris_rete_action_arg_t;

typedef struct {
    uint32_t name_off;
    uint32_t arg0_off;
    uint32_t arg1_off;
    int32_t iarg;
    uint8_t has_iarg;
    uint8_t reserved[3];
    uint32_t arg_offset;
    uint8_t arg_count;
    uint8_t arg_pad[3];
} div_osiris_rete_action_t;

/* v4.1 parses topology, adapter bindings, RelOp operands and rule arguments. */
typedef struct {
    uint32_t id;
    uint8_t node_type; /* 1=DB/Query, 2=Event/Proc, 3=Builtin, 4=And, 5=NotAnd, 6=RelOp, 7=Rule, 8=Special */
    uint8_t edge_count;
    uint8_t is_proc;
    uint8_t arity_kind; /* 0=unspecified, 1=nullary (arity 0), 2=parameterized (arity > 0) */
    uint32_t ref;
    uint32_t target_id;
    uint32_t left_id;
    uint32_t right_id;
    char name[48];
    char action_name[48];
    char action_arg0[64];
    char action_arg1[64];
    int32_t action_iarg;
    uint8_t action_has_iarg;
    uint8_t action_pad[3];
    uint32_t action_offset;
    uint32_t action_count;
    uint8_t node_arity, has_relop, relop_op, relop_lcol, relop_rcol;
    uint8_t relop_pad[3];
    uint32_t left_adapter_id, right_adapter_id;
    div_osiris_val_t relop_lval, relop_rval;
} div_osiris_rete_node_t;

typedef struct {
    div_osiris_story_info_t info;
    uint32_t func_count;
    uint32_t rete_node_count;
    size_t funcs_end_offset;
    size_t goals_start_offset;
    size_t goals_end_offset;
    uint32_t parsed_rete_count;
    div_osiris_rete_node_t *rete_graph;
    div_osiris_rete_action_t *rete_actions;
    uint32_t rete_action_count;
    char *rete_action_strings;
    size_t rete_action_strings_len;
    div_osiris_rete_action_arg_t *rete_action_args; uint32_t rete_action_arg_count;
    div_osiris_adapter_t *adapters; uint32_t adapter_count;
    div_osiris_adapter_const_t *adapter_consts; uint32_t adapter_const_count;
    uint8_t *adapter_o2i; uint32_t adapter_o2i_count;
    uint8_t *adapter_i2o; uint32_t adapter_i2o_count;
    div_osiris_init_db_t *init_dbs; uint32_t init_db_count;
    div_osiris_init_fact_t *init_facts; uint32_t init_fact_count;
    div_osiris_val_t *init_fact_vals; uint32_t init_fact_val_count;
    uint32_t goal_count;
    div_osiris_goal_record_t *goals;
    uint32_t call_count;
    div_osiris_call_t *calls;
    uint32_t npc_dialog_count;
    div_osiris_npc_dialog_bind_t *npc_dialogs;
    uint32_t trader_count;
    div_osiris_trade_bind_t *traders;
    uint32_t npc_attr_count;
    div_osiris_npc_attr_bind_t *npc_attrs;
    uint32_t quest_event_count;
    div_osiris_quest_event_bind_t *quest_events;
    uint32_t xp_table[64];
    uint32_t xp_table_count;
} div_osiris_story_db_t;

typedef enum {
    DIV_OSI_EV_NONE = 0,
    DIV_OSI_EV_CHAR_DIED = 1,
    DIV_OSI_EV_DIALOG_STARTED = 2,
    DIV_OSI_EV_DIALOG_ENDED = 3,
    DIV_OSI_EV_ITEM_PICKED_UP = 4,
    DIV_OSI_EV_REGION_ENTERED = 5,
    DIV_OSI_EV_GLOBAL_FLAG_SET = 6,
    DIV_OSI_EV_OBJECT_USED = 7,
    DIV_OSI_EV_TELEPORT = 8,
    DIV_OSI_EV_NEW_HOUR = 9,
    DIV_OSI_EV_STORY_STARTS = 10,
    DIV_OSI_EV_REGION_LEFT = 11,
    DIV_OSI_EV_TIMER_FINISHED = 12
} div_osiris_engine_event_t;

typedef struct {
    div_osiris_ir_header_t header;
    div_osiris_story_info_t story_info;
    div_osiris_fact_t facts[DIV_OSIRIS_MAX_FACTS];
    div_osiris_rule_t rules[DIV_OSIRIS_MAX_RULES];
    div_osiris_goal_t goals[DIV_OSIRIS_MAX_GOALS];
    div_osiris_event_t events[DIV_OSIRIS_MAX_EVENTS];
    div_osiris_string_t strings[DIV_OSIRIS_MAX_STRINGS];
} div_osiris_ir_t;

static_assert(sizeof(div_osiris_fact_t) == 16, "osiris fact size");
static_assert(sizeof(div_osiris_rule_t) == 28, "osiris rule size");
static_assert(sizeof(div_osiris_goal_t) == 16, "osiris goal size");
static_assert(sizeof(div_osiris_event_t) == 16, "osiris event size");
static_assert(sizeof(div_osiris_string_t) == 136, "osiris string size");
static_assert(sizeof(div_osiris_story_info_t) == 160, "osiris story info size");
static_assert(sizeof(div_osiris_ir_t) == 158912, "osiris IR size");

void div_osiris_ir_init(div_osiris_ir_t *ir);
/* Strictly parses story.000 header, all section_word1 identifiers, and the exact func_count
 * structured function/database records (matching DD1 1175/1175 and BD1-5 612-767/100%).
 * Zeroes *out_story on every error. Does NOT fabricate executable rules or goals. */
/* Caller must pass uninitialized/zeroed *out_story; call div_story000_compiled_free() before reusing a populated struct. */
div_status_t div_story000_parse_compiled(const uint8_t *buf, size_t len,
                                         div_osiris_compiled_story_t *out_story);
void div_story000_compiled_free(div_osiris_compiled_story_t *story);
/* Parses story.000 header, identifiers, function descriptors, AND the complete goal/action
 * table (DD1: 478 goals / 5882 actions, BD: 157 goals / 620 actions), populating fast lookup
 * indices for DefaultDialog/DefaultNpcDialog, traders, quest events, alignments, and HP.
 * v4.1 strictly parses retail RETE preambles (authoritative node count), nodes (62B
 * And/NotAnd, RelOp operands, Rule action args and tail), Adapters, and Initial DB tuples;
 * incomplete pre-v4.1 stub headers with section_nc == 0 followed by nodes are rejected. */
div_status_t div_story000_parse_full(const uint8_t *buf, size_t len,
                                     div_osiris_story_db_t *out_db);
void div_story000_db_free(div_osiris_story_db_t *db);
/* Resets the Ada Osiris VM and loads up to DIV_OSIRIS_MAX_FACTS descriptors as metadata facts.
 * Sets *out_facts_loaded when non-NULL; returns DIV_ERR_BOUNDS if
 * story->stored_func_count > DIV_OSIRIS_MAX_FACTS without modifying the VM. Zero fabricated rules/goals. */
div_status_t div_story000_load_into_ada(const div_osiris_compiled_story_t *story,
                                        uint32_t *out_facts_loaded);
div_status_t div_story000_parse(const uint8_t *buf, size_t len,
                                div_osiris_story_info_t *out_info,
                                div_osiris_string_t *out_strings,
                                uint32_t max_strings);
div_status_t div_osinames000_parse(const uint8_t *buf, size_t len,
                                   div_osiris_story_info_t *out_info,
                                   div_osiris_string_t *out_strings,
                                   uint32_t max_strings);
div_status_t div_osiris_ir_from_story(const div_osiris_story_info_t *info,
                                     const div_osiris_string_t *strings,
                                     uint32_t string_count, div_osiris_ir_t *out_ir);
div_status_t div_story000_to_ir(const uint8_t *buf, size_t len, div_osiris_ir_t *out_ir);
div_status_t div_osinames000_to_ir(const uint8_t *buf, size_t len, div_osiris_ir_t *out_ir);

#ifdef __cplusplus
}
#endif

#endif
