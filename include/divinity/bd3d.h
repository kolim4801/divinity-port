/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIVINITY_BD3D_H
#define DIVINITY_BD3D_H

#include "divinity/abi.h"
#include "divinity/render.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_BD_GR2_MAGIC_SIZE 16u
#define DIV_BD_GR2_MAGIC_HDR_SIZE 32u
#define DIV_BD_GR2_VERSION_6 6u
#define DIV_BD_GR2_SECTION_HDR_SIZE 44u
#define DIV_BD_GR2_MAX_SECTIONS 64u
#define DIV_BD_GR2_FMT_NONE 0u
#define DIV_BD_GR2_FMT_OODLE0 1u

/* Palette ceiling for Mali-G31 MP2 GLES2. The shader may impose a lower limit. */
#define DIV_BD_MAX_BONES_PER_BATCH 24u
#define DIV_BD_MAX_BONES_PER_SKELETON 96u
#define DIV_BD_MAX_SKIN_WEIGHTS 4u

#define DIV_BD_MAX_CLASSES 256u
#define DIV_BD_MAX_CREATURE_CACHE 16u

typedef struct {
    char class_name[64], creature_dir[48], comp_name[64], tactics[48];
    uint32_t walk_speed;
    bool is_hostile;
} div_bd_class_entry_t;
typedef struct {
    div_bd_class_entry_t entries[DIV_BD_MAX_CLASSES];
    uint32_t count;
} div_bd_classlist_t;

div_status_t div_bd_classlist_parse(const char *text, size_t len, div_bd_classlist_t *out_list);
div_status_t div_bd_classlist_load(const char *data_dir, div_bd_classlist_t *out_list);
const div_bd_class_entry_t *div_bd_classlist_find(const div_bd_classlist_t *list, const char *class_name);

#define DIV_BD_ACT_COUNT 5u
#define DIV_BD_ACT_SUBDIR_COUNT 8u

/* Host-side representation. Read disk integers as little-endian values. */
typedef struct {
    uint8_t magic[DIV_BD_GR2_MAGIC_SIZE];
    uint32_t header_size;
    uint32_t format;
    uint8_t reserved[8];
    uint32_t version;
    uint32_t total_size;
    uint32_t crc32;
    uint32_t sections_offset; /* Relative to the end of the magic header. */
    uint32_t section_count;
    uint32_t type_tag_section;
    uint32_t type_tag_offset;
    uint32_t root_section;
    uint32_t root_offset;
    uint32_t extra_tag;
    uint32_t string_table_crc;
    uint32_t reserved2[4]; /* For the 56-byte v6 header, read three words and zero-fill the last. */
} div_bd_gr2_header_t;

typedef struct {
    /* The eleven on-disk words, in order. Data and fixup offsets are file-relative. */
    uint32_t compression;
    uint32_t data_offset;
    uint32_t data_size;
    uint32_t expanded_size;
    uint32_t alignment;
    uint32_t first_16bit;
    uint32_t first_8bit;
    uint32_t pointer_fixup_offset;
    uint32_t pointer_fixup_count;
    uint32_t mixed_marshalling_offset;
    uint32_t mixed_marshalling_count;
    bool compressed;
    const uint8_t *raw_data;
    size_t raw_len;
} div_bd_gr2_section_t;

typedef struct {
    div_bd_gr2_header_t header;
    div_bd_gr2_section_t sections[DIV_BD_GR2_MAX_SECTIONS];
    uint32_t section_count;
    size_t file_size;
    uint32_t crc32_computed;
    bool crc32_valid;
    bool has_oodle0;
    uint32_t uncompressed_section_count;
    uint32_t oodle0_section_count;
    const uint8_t *raw_bytes;
} div_bd_gr2_file_t;

typedef struct {
    float x, y, z;
} div_bd_vec3_t;

typedef struct {
    float m[16]; /* Column-major, using column vectors. */
} div_bd_mat4_t;

typedef struct {
    char name[32];
    int32_t parent_index; /* -1 for a root bone. */
    div_bd_mat4_t inv_bind;
    div_bd_mat4_t local_pose;
    div_bd_mat4_t world_pose;
} div_bd_bone_t;

typedef struct {
    div_bd_vec3_t pos;
    div_bd_vec3_t normal;
    float u, v;
    uint8_t bone_indices[DIV_BD_MAX_SKIN_WEIGHTS];
    float bone_weights[DIV_BD_MAX_SKIN_WEIGHTS];
    uint32_t color_rgba; /* Packed 0xRRGGBBAA. */
} div_bd_vertex_t;

typedef struct {
    uint8_t palette[DIV_BD_MAX_BONES_PER_BATCH]; /* Skeleton bone indices. */
    uint32_t palette_count;
    uint32_t index_offset; /* Offset in indices, measured in elements. */
    uint32_t index_count;
} div_bd_batch_t;

/* Meshes produced by this API own their arrays. */
typedef struct {
    char name[32];
    div_bd_vertex_t *vertices;
    uint32_t vertex_count;
    uint32_t *indices;
    uint32_t index_count;
    div_bd_bone_t *bones;
    uint32_t bone_count;
    div_bd_batch_t *batches;
    uint32_t batch_count;
    char (*bone_binding_names)[64];
    uint32_t bone_binding_count;
    float foot_y_min;
    float radius;
    div_bd_vec3_t bounds_min;
    div_bd_vec3_t bounds_max;
} div_bd_mesh_t;

typedef struct {
    char *material_name;
    char *texture_from_file;
} div_bd_mesh_material_t;

typedef struct {
    char name[64];
    int32_t parent_index;
    float pos[3], ori[4], scale_shear[9];
    div_bd_mat4_t inv_world;
} div_bd_gr2_bone_t;
typedef struct { div_bd_gr2_bone_t *bones; uint32_t bone_count; } div_bd_gr2_skeleton_t;
typedef struct { uint32_t degree, knot_count, control_count; float *knots, *controls; } div_bd_gr2_curve_t;
typedef struct { char name[64]; div_bd_gr2_curve_t pos, ori, scale_shear; } div_bd_gr2_track_t;
typedef struct { float duration, time_step; div_bd_gr2_track_t *tracks; uint32_t track_count; } div_bd_gr2_anim_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba; /* width * height * 4 bytes, owned. */
    size_t rgba_size;
} div_bd_texture_t;

typedef struct {
    float foot_screen_x, foot_screen_y;
    float scale;
    float yaw_rad;
    float pitch_rad;
    bool hd2d;
    bool arm_pose_drop;
    uint32_t tint_rgba; /* 0xRRGGBBAA; white leaves colors unchanged. */
} div_bd_mesh_blit_t;

/* Initialize depth_buf (fb_w * fb_h floats) to -INFINITY before the first part.
   tex may be NULL to use vertex colors. */
void div_bd_blit_textured_mesh(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                               float *depth_buf, const div_bd_mesh_t *mesh,
                               const div_bd_texture_t *tex, const div_bd_mesh_blit_t *params);
/* Draw a cast shadow and elliptical selection ring; ring_rgb is 0xRRGGBB. */
void div_bd_draw_actor_ground_fx(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                 float foot_x, float foot_y, float radius_x, uint32_t ring_rgb);

/* Composite Granny2 characters over a BD world framebuffer. Missing assets are skipped. */
div_status_t div_bd_composite_real_characters(const char *data_dir, uint8_t *fb_rgba,
                                              uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                              int32_t cam_ty, bool hd2d);

typedef uint32_t div_bd_char_archetype_t;
enum {
    DIV_BD_CHAR_PALADIN = 0,
    DIV_BD_CHAR_DEATH_KNIGHT,
    DIV_BD_CHAR_IMP_RAIDER,
    DIV_BD_CHAR_SKELETON_GUARD,
    DIV_BD_CHAR_BONE_MAGE
};

enum {
    DIV_BD_OCCLUSION_WALL = 1u << 0,
    DIV_BD_OCCLUSION_DOOR = 1u << 1,
    DIV_BD_OCCLUSION_STAIR = 1u << 2,
    DIV_BD_OCCLUSION_ROOF = 1u << 3
};

typedef struct {
    uint32_t width;
    uint32_t height;
    const uint8_t *tiles; /* Borrowed width * height flags in row-major order. */
} div_bd_occlusion_mask_t;

typedef struct {
    int32_t x, y;
    uint32_t width, height;
    bool active;
} div_bd_split_viewport_t;

typedef struct {
    div_bd_char_archetype_t archetype;
    float world_x, world_y, world_z;
    float yaw_rad;
    float anim_phase;
    float shadow_radius;
    bool outline_enabled;
    uint32_t outline_rgba;
    float hp_ratio;
    float highlight_rgb[3];
    float foot_screen_x, foot_screen_y;
    const div_bd_mesh_t *mesh; /* Optional borrowed mesh override. */
} div_bd_actor_draw_t;

typedef uint32_t div_bd_act_stage_state_t;
enum {
    DIV_BD_ACT_STAGE_IDLE = 0,
    DIV_BD_ACT_STAGE_STAGING,
    DIV_BD_ACT_STAGE_VALIDATED,
    DIV_BD_ACT_STAGE_COMMITTED,
    DIV_BD_ACT_STAGE_ROLLED_BACK
};

typedef struct {
    uint32_t active_act;
    uint32_t pending_act; /* Act IDs are 1 through 5. Zero means no Act. */
    uint64_t stage_tick;
    uint64_t commit_tick;
    div_bd_act_stage_state_t state;
    /* Bits 0 through 7 represent Dat, Dialogs, Dynamic, Localizations, Map,
       Music, Quests and Voice, respectively. */
    uint32_t subdir_mask;
    uint32_t gr2_count;
    div_status_t error_code;
    div_sha256_t stage_digest;
    div_sha256_t last_commit_digest;
    char staging_root[256];
    char active_root[256];
    bool dirty;
} div_bd_act_stage_t;

typedef struct {
    div_render_mode_t mode;
    bool outline_enabled;
    bool show_contact_shadows;
    bool split_screen;
    div_bd_split_viewport_t viewports[2];
    uint32_t viewport_count;
    const div_bd_actor_draw_t *actors;
    uint32_t actor_count;
    float ambient_rgb[3];
} div_bd_scene_params_t;

/* Reflected IEEE CRC-32. GR2 v6 covers [32 + sections_offset, total_size). */
uint32_t div_bd_crc32(const uint8_t *bytes, size_t size);
/* Keep bytes alive and immutable while the file view or any payload is in use. */
div_status_t div_bd_gr2_parse(const uint8_t *bytes, size_t size, div_bd_gr2_file_t *out_file);
div_status_t div_bd_gr2_verify_crc32(div_bd_gr2_file_t *file);
/* Return the stored bytes of the section, in their original compression format. */
div_status_t div_bd_gr2_get_section_payload(const div_bd_gr2_file_t *file,
                                           uint32_t section_index,
                                           const uint8_t **out_data, size_t *out_size);
/* Decode the section's raw span into caller storage. Success writes expanded_size bytes. */
div_status_t div_bd_gr2_decode_oodle0_bounded(const div_bd_gr2_section_t *section,
                                             uint8_t *dst, size_t dst_capacity);
/* Supply a zero-initialized mesh to either mesh builder. Release it with free_mesh. */
div_status_t div_bd_gr2_extract_mesh_deterministic(const div_bd_gr2_file_t *file,
                                                  div_bd_mesh_t *out_mesh);
void div_bd_gr2_free_mesh(div_bd_mesh_t *mesh);
void div_bd_texture_free(div_bd_texture_t *tex);
void div_bd_mesh_material_free(div_bd_mesh_material_t *mat);
/* Load and decode one Granny2 v6 texture into owned RGBA8 pixels. */
div_status_t div_bd_gr2_load_texture_file(const char *path, uint32_t texture_index,
                                          div_bd_texture_t *out_tex);
div_status_t div_bd_gr2_load_texture_by_name_file(const char *path, const char *texture_name,
                                                 div_bd_texture_t *out_tex);
div_status_t div_bd_gr2_load_texture_by_name_ex_file(const char *path, const char *texture_name,
                                                    bool exact_only, div_bd_texture_t *out_tex);
typedef struct div_bd_gr2_tex_pack div_bd_gr2_tex_pack_t;
div_status_t div_bd_gr2_tex_pack_open(const char *path, div_bd_gr2_tex_pack_t **out_pack);
void div_bd_gr2_tex_pack_close(div_bd_gr2_tex_pack_t *pack);
/* Output-only out_tex: zeroed on entry, owned on DIV_OK (release with div_bd_texture_free). */
div_status_t div_bd_gr2_tex_pack_load_index(div_bd_gr2_tex_pack_t *pack,
                                            uint32_t texture_index, div_bd_texture_t *out_tex);
/* Same output ownership as load_index. Rank is name_idx*2 for an exact match
   or name_idx*2+1 for a basename match, and must be strictly below max_rank.
   Sets *out_rank on DIV_OK. */
div_status_t div_bd_gr2_tex_pack_match(div_bd_gr2_tex_pack_t *pack,
                                       const char *const *names, uint32_t name_count,
                                       uint32_t max_rank, uint32_t *out_rank,
                                       div_bd_texture_t *out_tex);
div_status_t div_bd_gr2_load_texture_match_file(const char *path,
                                               const char *const *names, uint32_t name_count,
                                               uint32_t max_rank, uint32_t *out_rank,
                                               div_bd_texture_t *out_tex);
/* Load a named mesh, or the first mesh when mesh_name is NULL, in Z-up coordinates.
   Release its owned arrays with div_bd_gr2_free_mesh(). */
div_status_t div_bd_gr2_load_mesh_file(const char *path, const char *mesh_name,
                                       div_bd_mesh_t *out_mesh);

div_status_t div_bd_gr2_load_mesh_index_file(const char *path, uint32_t mesh_index, div_bd_mesh_t *out_mesh);
div_status_t div_bd_gr2_load_mesh_materials_file(const char *path, const uint32_t *mesh_ordinals,
                                                uint32_t count, div_bd_mesh_material_t *out_mats);
div_status_t div_bd_gr2_load_mesh_material_file(const char *path, uint32_t mesh_index,
                                              div_bd_mesh_material_t *out_mat);

div_status_t div_bd_gr2_load_mesh_batch_file(const char *path, div_bd_mesh_t *out_meshes,
    uint32_t *out_ordinals, uint32_t max_meshes, uint32_t *out_count, bool multi_bone_only, bool skip_variants);

div_status_t div_bd_gr2_load_skeleton_file(const char *path, div_bd_gr2_skeleton_t *out_skel);
void div_bd_gr2_free_skeleton(div_bd_gr2_skeleton_t *skel);
div_status_t div_bd_gr2_load_anim_file(const char *path, div_bd_gr2_anim_t *out_anim);
void div_bd_gr2_free_anim(div_bd_gr2_anim_t *anim);
div_status_t div_bd_gr2_eval_anim(const div_bd_gr2_skeleton_t *skel, const div_bd_gr2_anim_t *anim,
                                  float time_sec, div_bd_mat4_t *out_world_mats, div_bd_mat4_t *out_skin_mats);
div_status_t div_bd_gr2_skin_mesh(const div_bd_mesh_t *src_mesh, const div_bd_gr2_skeleton_t *skel,
                                  const div_bd_mat4_t *world_mats, const div_bd_mat4_t *skin_mats,
                                  div_bd_mesh_t *out_skinned_mesh);
void div_bd_blit_mesh_shadow(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                             uint8_t *shadow_mask, const div_bd_mesh_t *mesh, const div_bd_mesh_blit_t *params);
/* Animation states: 0 idle, 1 walk, 2 attack, 3 death; weapon classes follow the simulation. */
const char *div_bd_hero_anim_for(uint8_t anim_state, bool is_female, uint8_t weapon_class);
const char *div_bd_hero_anim_for_ex(uint8_t anim_state, bool is_female, uint8_t weapon_class, bool running);
/* RGB scales and ambient are linear; direction supplies the XY components of a light direction. */
void div_bd_set_scene_light(float r, float g, float b, float dir_x, float dir_y, float ambient);
div_status_t div_bd_render_real_actor_ex(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride, float foot_x, float foot_y,
    float scale, float yaw_rad, const char *anim_rel_path, float anim_time,
    bool is_dk, bool is_female, uint8_t armor_tier, uint8_t weapon_class,
    uint32_t ring_rgb, bool hd2d);
div_status_t div_bd_render_real_actor_gear(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride, float foot_x, float foot_y,
    float scale, float yaw_rad, const char *anim_rel_path, float anim_time,
    bool is_dk, bool is_female, uint8_t armor_tier, uint8_t weapon_class,
    bool has_shield, uint32_t ring_rgb, bool hd2d);

div_status_t div_bd_render_real_actor(const char *data_dir, uint8_t *fb_rgba,
                                      uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                      float foot_x, float foot_y, float scale, float yaw_rad,
                                      const char *anim_rel_path, float anim_time,
                                      bool is_dk, uint32_t ring_rgb, bool hd2d);

div_status_t div_bd_render_creature_actor(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
    float foot_x, float foot_y, float scale, float yaw_rad,
    const char *creature_dir, uint8_t anim_state, float anim_time,
    uint32_t ring_rgb, bool hd2d);

/* Partition an unbatched mesh in triangle order and remap vertex bone indices
   to their batch palette. */
div_status_t div_bd_partition_joint_palette(div_bd_mesh_t *mesh, uint32_t palette_limit);
void div_bd_mat4_identity(div_bd_mat4_t *out);
void div_bd_mat4_mul(div_bd_mat4_t *out, const div_bd_mat4_t *lhs, const div_bd_mat4_t *rhs);
void div_bd_mat4_translate(div_bd_mat4_t *out, float x, float y, float z);
void div_bd_mat4_rotate_x(div_bd_mat4_t *out, float radians);
void div_bd_mat4_rotate_y(div_bd_mat4_t *out, float radians);
void div_bd_mat4_rotate_z(div_bd_mat4_t *out, float radians);
/* Update world poses and emit world_pose * inv_bind in skeleton bone order. */
div_status_t div_bd_compute_skin_matrices(div_bd_bone_t *bones, uint32_t bone_count,
                                         div_bd_mat4_t *out_matrices, size_t matrix_capacity);
/* Supply matrices in the same index space as the vertex's bone influences. */
div_status_t div_bd_skin_vertex(const div_bd_vertex_t *vertex,
                                const div_bd_mat4_t *matrices, uint32_t matrix_count,
                                div_bd_vertex_t *out_vertex);
div_status_t div_bd_build_character_mesh(div_bd_char_archetype_t archetype,
                                         div_bd_mesh_t *out_mesh);

void div_bd_act_stage_init(div_bd_act_stage_t *stage);
div_status_t div_bd_act_stage_begin(div_bd_act_stage_t *stage, uint32_t pending_act,
                                    const char *staging_root, uint64_t tick);
div_status_t div_bd_act_stage_register_subdir(div_bd_act_stage_t *stage, const char *subdir,
                                              uint32_t gr2_count);
div_status_t div_bd_act_stage_validate(div_bd_act_stage_t *stage);
div_status_t div_bd_act_stage_commit(div_bd_act_stage_t *stage, uint64_t tick);
void div_bd_act_stage_rollback(div_bd_act_stage_t *stage);

div_status_t div_bd_render_hybrid_scene(div_renderer_t *renderer, div_framebuffer_t *fb,
                                        const div_bd_scene_params_t *params,
                                        const div_bd_occlusion_mask_t *occlusion);
/* Stable ascending sort by projected ground Y. */
void div_bd_render_sort_actors_by_foot_y(div_bd_actor_draw_t *actors, uint32_t actor_count);
void div_bd_sample_light_grid(const div_light_grid_t *grid, float world_x, float world_y,
                              float out_rgb[3]);
void div_bd_draw_contact_shadow(div_framebuffer_t *fb, float foot_screen_x,
                                float foot_screen_y, float radius, float opacity);
div_status_t div_bd_render_demo_citadel_scene(div_framebuffer_t *fb, div_render_mode_t mode,
                                              bool split_screen);

#ifdef __cplusplus
}
#endif

#endif
