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
