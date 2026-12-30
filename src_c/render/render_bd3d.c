// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "divinity/bd3d.h"

#include <ctype.h>
#include <stdatomic.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef _WIN32
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

#ifdef _WIN32
static SRWLOCK bd_creature_mutex = SRWLOCK_INIT;
static void bd_creature_lock(void) { AcquireSRWLockExclusive(&bd_creature_mutex); }
static void bd_creature_unlock(void) { ReleaseSRWLockExclusive(&bd_creature_mutex); }
#else
static pthread_mutex_t bd_creature_mutex = PTHREAD_MUTEX_INITIALIZER;
static void bd_creature_lock(void) { (void)pthread_mutex_lock(&bd_creature_mutex); }
static void bd_creature_unlock(void) { (void)pthread_mutex_unlock(&bd_creature_mutex); }
#endif

static struct { uint8_t *mask; float *depth; size_t cap; bool registered; } bd_scratch;
static void bd_scratch_cleanup(void)
{
    free(bd_scratch.mask); free(bd_scratch.depth);
}
/* Caller holds bd_creature_mutex. */
static bool bd_scratch_prepare(size_t pixels)
{
    if (!bd_scratch.registered) {
        if (atexit(bd_scratch_cleanup)) return false;
        bd_scratch.registered = true;
    }
    if (pixels > bd_scratch.cap) {
        uint8_t *mask = malloc(pixels);
        float *depth = malloc(pixels * sizeof *depth);
        if (!mask || !depth) { free(mask); free(depth); return false; }
        free(bd_scratch.mask); free(bd_scratch.depth);
        bd_scratch.mask = mask; bd_scratch.depth = depth; bd_scratch.cap = pixels;
    }
    memset(bd_scratch.mask, 0, pixels);
    return true;
}

static atomic_flag bd_light_lock = ATOMIC_FLAG_INIT;
static struct { float rgb[3], x, y, ambient; bool set; } bd_light;
void div_bd_set_scene_light(float r, float g, float b, float dir_x, float dir_y, float ambient)
{
    if (!isfinite(r) || !isfinite(g) || !isfinite(b) || !isfinite(dir_x) ||
        !isfinite(dir_y) || !isfinite(ambient)) return;
    while (atomic_flag_test_and_set_explicit(&bd_light_lock, memory_order_acquire)) { }
    bd_light.rgb[0] = r; bd_light.rgb[1] = g; bd_light.rgb[2] = b;
    bd_light.x = dir_x; bd_light.y = dir_y; bd_light.ambient = ambient; bd_light.set = true;
    atomic_flag_clear_explicit(&bd_light_lock, memory_order_release);
}

typedef div_bd_vec3_t vec3;
enum { ROOT, PELVIS, SPINE, CHEST, HEAD, LS, RS, LA, RA, LL, RL, WEAPON, GUARD, CLOAK, JOINTS };

static float clamp(float x, float lo, float hi) { return fminf(hi, fmaxf(lo, x)); }

static vec3 sub(vec3 a, vec3 b) { return (vec3){a.x-b.x, a.y-b.y, a.z-b.z}; }

static vec3 cross(vec3 a, vec3 b)
{
    return (vec3){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

static vec3 unit(vec3 v)
{
    float length = sqrtf(v.x*v.x + v.y*v.y + v.z*v.z);
    return length > 0 ? (vec3){v.x/length, v.y/length, v.z/length} : (vec3){0,1,0};
}

typedef struct { float x, y, z, width, depth; } ring_t;
typedef struct { div_bd_mesh_t *mesh; float scale; bool full; } builder_t;
enum { MAX_VERTICES = 4096, MAX_INDICES = 6144 };

static void face(builder_t *b, const vec3 *points, const vec3 *normals,
                 unsigned count, uint8_t joint, uint8_t blend, uint32_t color)
{
    div_bd_mesh_t *m = b->mesh;
    vec3 n = cross(sub(points[1], points[0]), sub(points[2], points[0]));
    if (n.x == 0 && n.y == 0 && n.z == 0) return;
    n = unit(n);
    if (m->vertex_count + count > MAX_VERTICES || m->index_count + 3*(count-2) > MAX_INDICES) {
        b->full = true;
        return;
    }
    uint32_t start = m->vertex_count;
    static const float uv[][2] = {{0,0},{1,0},{1,1},{0,1}};
    for (unsigned i = 0; i < count; ++i) {
        vec3 p = points[i];
        m->vertices[m->vertex_count++] = (div_bd_vertex_t){
            .pos = {p.x*b->scale, p.y*b->scale, p.z*b->scale},
            .normal = normals ? normals[i] : n, .u = uv[i][0], .v = uv[i][1],
            .bone_indices = {joint, blend}, .bone_weights = {joint == blend ? 1 : .86f,
                                                            joint == blend ? 0 : .14f},
            .color_rgba = (color << 8) | 255
        };
    }
    for (unsigned i = 1; i + 1 < count; ++i) {
        m->indices[m->index_count++] = start;
        m->indices[m->index_count++] = start + i;
        m->indices[m->index_count++] = start + i + 1;
    }
}

/* Beveled cross sections serve as plates, tapered limbs and offset blade segments. */
static void loft(builder_t *b, ring_t lo, ring_t hi, uint8_t joint, uint8_t blend,
                 uint32_t color, bool smooth)
{
    static const float corners[8][2] = {
        {-.65f,-1},{.65f,-1},{1,-.65f},{1,.65f},{.65f,1},{-.65f,1},{-1,.65f},{-1,-.65f}
    };
    vec3 lower[8], upper[8], normal[8];
    for (unsigned i = 0; i < 8; ++i) {
        float x = corners[i][0], z = corners[i][1];
        lower[i] = (vec3){lo.x + lo.width*x, lo.y, lo.z + lo.depth*z};
        upper[i] = (vec3){hi.x + hi.width*x, hi.y, hi.z + hi.depth*z};
        normal[i] = unit((vec3){x, 0, z});
    }
    for (unsigned i = 0; i < 8; ++i) {
        unsigned j = (i+1)%8;
        if (hi.width == 0 && hi.depth == 0)
            face(b, (vec3[]){lower[i],upper[i],lower[j]}, NULL, 3, joint, blend, color);
        else if (lo.width == 0 && lo.depth == 0)
            face(b, (vec3[]){lower[i],upper[i],upper[j]}, NULL, 3, joint, blend, color);
        else
            face(b, (vec3[]){lower[i],upper[i],upper[j],lower[j]},
                 smooth ? (vec3[]){normal[i],normal[i],normal[j],normal[j]} : NULL,
                 4, joint, blend, color);
    }
    for (unsigned i = 1; i < 7; ++i) {
        face(b, (vec3[]){lower[0], lower[i], lower[i+1]}, NULL, 3, joint, blend, color);
        face(b, (vec3[]){upper[0], upper[i+1], upper[i]}, NULL, 3, joint, blend, color);
    }
}

static void plate(builder_t *b, float x, float y, float z, float w, float h, float d,
                  uint8_t joint, uint32_t color)
{
    loft(b, (ring_t){x,y-h,z,w,d}, (ring_t){x,y+h,z,w,d}, joint, joint, color, false);
}

static void make_skeleton(div_bd_mesh_t *m, float scale, float shoulders)
{
    static const char *const names[JOINTS] = {
        "root","pelvis","spine","chest","head","l_shoulder","r_shoulder","l_arm","r_arm",
        "l_leg","r_leg","weapon","shield","cape"
    };
    static const int parent[JOINTS] = {-1,ROOT,PELVIS,SPINE,CHEST,CHEST,CHEST,LS,RS,
                                       PELVIS,PELVIS,RA,LA,CHEST};
    const vec3 pivots[JOINTS] = {
        {0,0,0},{0,.83f,0},{0,1.02f,0},{0,1.30f,0},{0,1.59f,0},
        {-shoulders,1.43f,0},{shoulders,1.43f,0},{-shoulders,1.19f,.04f},
        {shoulders,1.19f,.04f},{-.16f,.86f,0},{.16f,.86f,0},
        {shoulders+.11f,.99f,.25f},{-shoulders-.10f,1.04f,.25f},{0,1.41f,-.19f}
    };
    for (unsigned i = 0; i < JOINTS; ++i) {
        div_bd_bone_t *bone = &m->bones[i];
        vec3 p = pivots[i], d = i ? sub(p, pivots[parent[i]]) : p;
        strcpy(bone->name, names[i]);
        bone->parent_index = parent[i];
        div_bd_mat4_translate(&bone->local_pose, d.x*scale, d.y*scale, d.z*scale);
        div_bd_mat4_translate(&bone->world_pose, p.x*scale, p.y*scale, p.z*scale);
        div_bd_mat4_translate(&bone->inv_bind, -p.x*scale, -p.y*scale, -p.z*scale);
    }
}

static void build_body(builder_t *b, unsigned kind, float shoulder)
{
    static const uint32_t palette[][4] = {
        {0x9caec0,0x354459,0xecc379,0x254d98}, {0x343448,0x1e1b28,0xff653e,0x44202f},
        {0xb37839,0x59402d,0xf5c05c,0x765030}, {0xead8ac,0x806d55,0x734234,0x50342e},
        {0xb4e3e1,0x352c4e,0x75fff9,0x605083}
    };
    const uint32_t *p = palette[kind];
    bool knight = kind == DIV_BD_CHAR_DEATH_KNIGHT, imp = kind == DIV_BD_CHAR_IMP_RAIDER;
    bool bones = kind == DIV_BD_CHAR_SKELETON_GUARD, mage = kind == DIV_BD_CHAR_BONE_MAGE;
    bool armor = !imp && !bones && !mage;
    float head_z = imp ? .18f : 0, arm = armor ? .12f : .07f;
    loft(b, (ring_t){0,.77f,0,.24f,.15f}, (ring_t){0,1.04f,0,.20f,.14f},
         PELVIS, SPINE, p[1], false);
    loft(b, (ring_t){0,.98f,0,bones ? .08f : .20f,.14f},
         (ring_t){0,1.46f,imp ? .11f : 0,bones ? .09f : shoulder,.19f},
         CHEST, SPINE, mage ? p[1] : p[0], imp);
    plate(b, 0,.94f,.03f,.25f,.047f,.17f,PELVIS,armor ? p[2] : p[1]);
    loft(b, (ring_t){0,1.45f,head_z,.09f,.09f}, (ring_t){0,1.65f,head_z,.11f,.11f},
         HEAD, CHEST, p[1], true);
    loft(b, (ring_t){0,1.56f,head_z,.12f,.135f}, (ring_t){0,1.86f,head_z,.18f,.144f},
         HEAD, HEAD, p[0], false);
    loft(b, (ring_t){0,1.86f,head_z,.18f,.144f},
         (ring_t){0,1.96f,head_z-.02f,.10f,.09f}, HEAD, HEAD, mage ? p[3] : p[0], false);
    plate(b,0,1.76f,head_z+.13f,.138f,.043f,.025f,HEAD,p[1]);
    for (int side = -1; side <= 1; side += 2) {
        uint8_t s = side < 0 ? LS : RS, a = side < 0 ? LA : RA, l = side < 0 ? LL : RL;
        float x = shoulder*side, foot = side*.16f;
        plate(b,side*.075f,1.765f,head_z+.156f,.045f,.017f,.012f,HEAD,
              (knight || mage || imp) ? p[2] : 0x161b22);
        if (knight || imp)
            loft(b, (ring_t){side*.15f,1.80f,head_z,.084f,.09f},
                 (ring_t){side*(imp ? .42f : .30f),imp ? 2.00f : 2.18f,head_z-.04f,0,0},
                 HEAD, HEAD, knight ? 0x706775 : p[2], false);
        loft(b, (ring_t){x,1.22f,0,arm,.105f}, (ring_t){x,1.46f,0,arm,.112f},
             s, CHEST, mage ? p[3] : p[0], imp);
        loft(b, (ring_t){x+side*.11f,.98f,.22f,arm*.8f,.084f},
             (ring_t){x,1.25f,.02f,arm,.102f}, a, s, armor ? p[1] : p[0], imp);
        plate(b,x+side*.11f,.98f,.23f,.077f,.071f,.072f,a,p[0]);
        if (armor || mage)
            loft(b, (ring_t){x,1.33f,0,.19f,.16f},
                 (ring_t){x+side*.06f,knight ? 1.73f : 1.53f,0,knight ? 0 : .13f,knight ? 0 : .12f},
                 s, CHEST, knight ? p[0] : p[3], false);
        if (kind == DIV_BD_CHAR_PALADIN)
            plate(b,x,1.36f,.02f,.18f,.027f,.16f,s,p[2]);
        if (!mage) {
            float w = bones ? .057f : .109f;
            loft(b,(ring_t){foot,.11f,.01f,w*.84f,w},
                 (ring_t){foot,.50f,.04f,w,w},l,l,p[0],false);
            loft(b,(ring_t){foot,.45f,.04f,w,w},
                 (ring_t){foot,.88f,0,w*1.12f,w*1.14f},l,PELVIS,p[0],false);
            plate(b,foot,.095f,.076f,w*1.12f,.095f,.155f,l,bones ? p[0] : p[1]);
        }
    }
    if (armor || mage) {
        for (int strip = -1; strip <= 1; ++strip) {
            float end = mage ? .02f + .07f*abs(strip) : .24f + (knight ? .11f*(strip+1) : 0);
            loft(b,(ring_t){strip*.21f,end,mage ? 0 : -.34f,.13f,mage ? .23f : .028f},
                 (ring_t){strip*.12f,mage ? 1.08f : 1.43f,mage ? 0 : -.17f,.12f,
                          mage ? .14f : .035f},CLOAK,mage ? PELVIS : CHEST,p[3],false);
        }
    }
    if (kind == DIV_BD_CHAR_PALADIN)
        loft(b,(ring_t){0,.48f,.16f,.12f,.024f},(ring_t){0,1.42f,.18f,.105f,.026f},
             PELVIS,CHEST,p[3],false);
    if (bones || knight) {
        for (int rib = 0; rib < 4; ++rib)
            plate(b,0,1.11f+rib*.09f,.12f,.15f+rib*.034f,bones ? .025f : .011f,
                  bones ? .103f : .081f,CHEST,bones ? p[0] : p[2]);
    }
    if (imp) {
        loft(b,(ring_t){0,.60f,-.54f,.05f,.046f},(ring_t){0,.92f,-.12f,.085f,.081f},
             CLOAK,PELVIS,p[0],true);
        loft(b,(ring_t){0,.60f,-.54f,.05f,.046f},(ring_t){0,.84f,-.69f,0,0},
             CLOAK,PELVIS,p[1],false);
    }

    float hand = shoulder+.11f;
    if (mage || bones) {
        loft(b,(ring_t){hand,.15f,.24f,.035f,.035f},(ring_t){hand+.06f,2.06f,.24f,.036f,.036f},
             WEAPON,WEAPON,mage ? 0x49405b : 0x634733,true);
        uint32_t tip = mage ? p[2] : 0xa39e91;
        loft(b,(ring_t){hand+.06f,1.91f,.24f,.047f,.045f},
             (ring_t){hand+.09f,2.09f,.24f,mage ? .125f : .19f,.08f},WEAPON,WEAPON,tip,false);
        loft(b,(ring_t){hand+.09f,2.09f,.24f,mage ? .125f : .19f,.08f},
             (ring_t){hand+.07f,2.25f,.24f,0,0},WEAPON,WEAPON,tip,false);
    } else {
        uint32_t blade = knight ? 0x635263 : imp ? 0xe6ac59 : 0xe4f6ff;
        float w = knight ? .145f : .079f, tip = knight ? 2.21f : imp ? 1.54f : 1.94f;
        plate(b,hand,1.08f,.28f,w*1.62f,.039f,.056f,WEAPON,p[2]);
        loft(b,(ring_t){hand,1.11f,.28f,w,.043f},
             (ring_t){hand+.15f,tip-.17f,.32f,w,.031f},WEAPON,WEAPON,blade,false);
        loft(b,(ring_t){hand+.15f,tip-.17f,.32f,w,.031f},
             (ring_t){hand+(imp ? .34f : .18f),tip,.33f,0,0},WEAPON,WEAPON,blade,false);
        if (knight) plate(b,hand+.07f,1.54f,.338f,.026f,.22f,.015f,WEAPON,0xde4132);
    }
    if (bones || kind == DIV_BD_CHAR_PALADIN) {
        float x = -hand;
        uint32_t border = bones ? 0x92654b : p[2], field = bones ? 0x63483d : p[3];
        loft(b,(ring_t){x,.52f,.39f,0,0},(ring_t){x,1.11f,.45f,.236f,.064f},
             GUARD,LA,border,false);
        loft(b,(ring_t){x,1.11f,.45f,.236f,.064f},(ring_t){x,1.36f,.42f,.184f,.058f},
             GUARD,LA,border,false);
        loft(b,(ring_t){x,.63f,.455f,0,0},(ring_t){x,1.11f,.513f,.184f,.018f},
             GUARD,LA,field,false);
        plate(b,x,1.12f,.51f,.065f,.07f,.044f,GUARD,border);
    }
}

div_status_t div_bd_build_character_mesh(div_bd_char_archetype_t archetype, div_bd_mesh_t *out_mesh)
{
    static const char *const names[] = {"Paladin","Death Knight","Imp Raider","Skeleton Guard","Bone Mage"};
    static const float scales[] = {1,1.16f,.72f,.98f,1.04f}, shoulders[] = {.32f,.37f,.29f,.30f,.29f};
    if (!out_mesh || archetype >= sizeof names / sizeof names[0]) return DIV_ERR_INVALID;
    div_bd_mesh_t m = {.bone_count = JOINTS};
    m.vertices = malloc(MAX_VERTICES * sizeof *m.vertices);
    m.indices = malloc(MAX_INDICES * sizeof *m.indices);
    m.bones = calloc(JOINTS, sizeof *m.bones);
    div_status_t status = DIV_ERR_INTERNAL;
    if (m.vertices && m.indices && m.bones) {
        builder_t builder = {&m, scales[archetype], false};
        strcpy(m.name, names[archetype]);
        make_skeleton(&m, builder.scale, shoulders[archetype]);
        build_body(&builder, archetype, shoulders[archetype]);
        m.bounds_min = m.bounds_max = m.vertices[0].pos;
        for (uint32_t i = 1; i < m.vertex_count; ++i) {
            vec3 p = m.vertices[i].pos;
            m.bounds_min = (vec3){fminf(m.bounds_min.x,p.x),fminf(m.bounds_min.y,p.y),fminf(m.bounds_min.z,p.z)};
            m.bounds_max = (vec3){fmaxf(m.bounds_max.x,p.x),fmaxf(m.bounds_max.y,p.y),fmaxf(m.bounds_max.z,p.z)};
        }
        m.foot_y_min = m.bounds_min.y;
        for (uint32_t i = 0; i < m.vertex_count; ++i) {
            vec3 p = m.vertices[i].pos;
            m.radius = fmaxf(m.radius, hypotf(hypotf(p.x,p.z),p.y-m.foot_y_min));
        }
        if (!builder.full) status = div_bd_partition_joint_palette(&m, DIV_BD_MAX_BONES_PER_BATCH);
    }
    if (status == DIV_OK) *out_mesh = m;
    else div_bd_gr2_free_mesh(&m);
    return status;
}

void div_bd_sample_light_grid(const div_light_grid_t *grid, float world_x, float world_y,
                              float out_rgb[3])
{
    if (!out_rgb) return;
    if (!grid || !grid->width || !grid->height ||
        (uint64_t)grid->width * grid->height > DIV_RENDER_MAP_W * DIV_RENDER_MAP_H) {
        memset(out_rgb, 0, 3 * sizeof *out_rgb);
        return;
    }

    float x = clamp(world_x, 0, grid->width - 1);
    float y = clamp(world_y, 0, grid->height - 1);
    uint32_t x0 = (uint32_t)x, y0 = (uint32_t)y;
    uint32_t x1 = x0 + (x0 + 1 < grid->width), y1 = y0 + (y0 + 1 < grid->height);
    float fx = x - x0, fy = y - y0;
    const float *channels[] = {grid->r, grid->g, grid->b};
    float rgb[3];
    for (unsigned c = 0; c < 3; ++c) {
        const float *samples = channels[c];
        float top = (1 - fx) * samples[y0 * grid->width + x0] + fx * samples[y0 * grid->width + x1];
        float bottom = (1 - fx) * samples[y1 * grid->width + x0] + fx * samples[y1 * grid->width + x1];
        rgb[c] = (1 - fy) * top + fy * bottom;
    }
    memcpy(out_rgb, rgb, sizeof rgb);
}

typedef struct {
    uint32_t left, top, right, bottom;
} bd_rect_t;

typedef struct {
    bd_rect_t clip;
    double ox, oy, half_w, half_h;
    float zoom;
    const div_renderer_t *renderer;
    const div_bd_occlusion_mask_t *mask;
} bd_view_t;

static bool bd_valid_framebuffer(const div_framebuffer_t *fb)
{
    if (!fb || !fb->rgba || !fb->width || !fb->height || (uint64_t)fb->width * 4 > SIZE_MAX)
        return false;
    size_t row = (size_t)fb->width * 4;
    return row <= fb->stride_bytes && row <= fb->capacity_bytes &&
           fb->height - 1 <= (fb->capacity_bytes - row) / fb->stride_bytes;
}

static bd_rect_t bd_clip_rect(bd_rect_t clip, double left, double top, double right, double bottom)
{
    return (bd_rect_t){
        (uint32_t)fmin(clip.right, fmax(clip.left, floor(left))),
        (uint32_t)fmin(clip.bottom, fmax(clip.top, floor(top))),
        (uint32_t)fmax(clip.left, fmin(clip.right, ceil(right))),
        (uint32_t)fmax(clip.top, fmin(clip.bottom, ceil(bottom)))
    };
}

static bd_view_t bd_make_view(const div_renderer_t *renderer, const div_bd_occlusion_mask_t *mask,
                              const div_framebuffer_t *fb, div_bd_split_viewport_t viewport,
                              float camera_x, float camera_y)
{
    float zoom = renderer->camera.zoom;
    return (bd_view_t){
        .clip = bd_clip_rect((bd_rect_t){0, 0, fb->width, fb->height}, viewport.x, viewport.y,
                             (double)viewport.x + viewport.width, (double)viewport.y + viewport.height),
        .ox = viewport.x + viewport.width * .5 - camera_x,
        .oy = viewport.y + viewport.height * .5 - camera_y,
        .half_w = DIV_RENDER_TILE_W * .5 * zoom, .half_h = DIV_RENDER_TILE_H * .5 * zoom,
        .zoom = zoom, .renderer = renderer, .mask = mask
    };
}

enum { BD_ROOF_HEIGHT = 26, BD_ROOF_THICKNESS = 4, BD_STAIR_HEIGHT = 8 };

static float bd_roof_coverage(double edge, double raised_y, double zoom)
{
    double distance = fmin(raised_y + edge, edge + BD_ROOF_THICKNESS * zoom - raised_y);
    /* Roof pixels are drawn before actors, so use the same binary coverage for both. */
    return distance >= 0 ? 1.0f : 0.0f;
}

static float bd_visibility(const bd_view_t *view, double px, double py, double actor_ground_y,
                           double actor_elevation)
{
    const div_bd_occlusion_mask_t *mask = view->mask;
    if (!mask || !mask->tiles || !mask->width || !mask->height) return 1;

    double u = (px - view->ox) / view->half_w, v = (py - view->oy) / view->half_h;
    double tile_x = (v + u) * .5, tile_y = (v - u) * .5;
    /* Raised tiles that cover this pixel project toward it from farther down-screen. */
    double reach = (BD_ROOF_HEIGHT * view->zoom + .5) / (2 * view->half_h) + .5;
    if (tile_x < -reach || tile_y < -reach ||
        tile_x > mask->width || tile_y > mask->height) return 1;
    int64_t left = (int64_t)fmax(0, ceil(tile_x - .5));
    int64_t top = (int64_t)fmax(0, ceil(tile_y - .5));
    int64_t right = (int64_t)fmin(mask->width - 1, floor(tile_x + reach));
    int64_t bottom = (int64_t)fmin(mask->height - 1, floor(tile_y + reach));
    float visibility = 1;
    for (int64_t y = top; y <= bottom; ++y) {
        for (int64_t x = left; x <= right; ++x) {
            uint8_t flags = mask->tiles[(size_t)y * mask->width + (size_t)x];
            if (!flags) continue;
            double ground_y = view->oy + (x + y) * view->half_h;
            double side = u - (x - y), edge = 1 - fabs(side);
            if (edge < 0) continue;
            double relative_y = py - ground_y;
            if ((flags & DIV_BD_OCCLUSION_ROOF) &&
                actor_elevation < BD_ROOF_HEIGHT * view->zoom) {
                /* A roof also covers actors standing directly beneath its overhang. */
                if (ground_y + view->half_h >= actor_ground_y) {
                    float coverage = bd_roof_coverage(edge * view->half_h,
                                                      relative_y + BD_ROOF_HEIGHT * view->zoom,
                                                      view->zoom);
                    visibility = fminf(visibility, 1 - coverage);
                }
            }
            if (ground_y <= actor_ground_y || relative_y > edge * view->half_h) continue;
            if ((flags & DIV_BD_OCCLUSION_WALL) &&
                relative_y >= -edge * view->half_h - 22 * view->zoom) return 0;
            if (flags & DIV_BD_OCCLUSION_DOOR) {
                bool open = x < DIV_RENDER_MAP_W && y < DIV_RENDER_MAP_H &&
                    view->renderer->scene.tiles[y * DIV_RENDER_MAP_W + x] == DIV_TILE_DOOR_OPEN;
                double panel = open ? (side + .93) * 39 : (side + 1) * 12;
                if (panel >= 2 && panel <= 22 && relative_y >= (1 - edge) * view->half_h - 19 * view->zoom)
                    return 0;
            }
            if ((flags & DIV_BD_OCCLUSION_STAIR) &&
                relative_y >= -edge * view->half_h - BD_STAIR_HEIGHT * view->zoom) {
                float covered = (float)((relative_y + edge * view->half_h) / view->zoom);
                visibility = fminf(visibility, 1 - clamp((covered + BD_STAIR_HEIGHT) / 4, 0, 1));
            }
        }
    }
    return visibility;
}

static void bd_contact_shadow(div_framebuffer_t *fb, bd_rect_t clip, const bd_view_t *view,
                              double foot_x, double foot_y, double ground_y,
                              float radius, float opacity)
{
    if (!isfinite(foot_x) || !isfinite(foot_y) || !isfinite(radius) || radius <= 0 ||
        !(opacity > 0)) return;
    double ry = radius * .5;
    bd_rect_t box = bd_clip_rect(clip, foot_x - radius, foot_y - ry, foot_x + radius, foot_y + ry);
    opacity = clamp(opacity, 0, 1);
    for (uint32_t y = box.top; y < box.bottom; ++y) {
        double dy = (y + .5 - foot_y) / ry;
        uint8_t *pixel = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)box.left * 4;
        for (uint32_t x = box.left; x < box.right; ++x, pixel += 4) {
            double dx = (x + .5 - foot_x) / radius;
            double r2 = dx * dx + dy * dy;
            if (r2 >= 1) continue;
            /* Subtract the cutoff value so the ellipse falls to zero at its edge. */
            float weight = (expf(-4 * (float)r2) - .01831564f) / .98168436f;
            float visibility = view ? bd_visibility(view, x + .5, y + .5, ground_y, 0) : 1;
            float gain = 1 - opacity * weight * visibility;
            for (unsigned c = 0; c < 3; ++c)
                pixel[c] = (uint8_t)(pixel[c] * gain + .5f);
        }
    }
}

void div_bd_draw_contact_shadow(div_framebuffer_t *fb, float foot_screen_x,
                                float foot_screen_y, float radius, float opacity)
{
    if (!bd_valid_framebuffer(fb)) return;
    bd_contact_shadow(fb, (bd_rect_t){0, 0, fb->width, fb->height}, NULL,
                      foot_screen_x, foot_screen_y, foot_screen_y, radius, opacity);
}

void div_bd_render_sort_actors_by_foot_y(div_bd_actor_draw_t *actors, uint32_t actor_count)
{
    if (!actors) return;
    for (uint32_t i = 1; i < actor_count; ++i) {
        div_bd_actor_draw_t actor = actors[i];
        uint32_t j = i;
        while (j && actors[j - 1].foot_screen_y > actor.foot_screen_y) {
            actors[j] = actors[j - 1];
            --j;
        }
        actors[j] = actor;
    }
}

static div_status_t bd_actor_pose(const div_bd_mesh_t *mesh, float phase, div_bd_mat4_t *skin)
{
    if (!mesh->bones || !mesh->bone_count) return DIV_ERR_INVALID;
    if (mesh->bone_count > DIV_BD_MAX_BONES_PER_SKELETON) return DIV_ERR_BOUNDS;
    div_bd_bone_t bones[DIV_BD_MAX_BONES_PER_SKELETON];
    memcpy(bones, mesh->bones, mesh->bone_count * sizeof *bones);

    if (!isfinite(phase)) phase = 0.0f;
    phase = (float)fmod((double)phase, 2.0 * 3.14159265358979323846);
    float wave = sinf(phase), sway = sinf(phase + .8f), step = sinf(phase * 2.0f);
    const struct { const char *name; vec3 angle; } motion[JOINTS] = {
        [ROOT] = {"root", {0, .012f * sway, 0}},
        [PELVIS] = {"pelvis", {0, 0, .012f * step}},
        [SPINE] = {"spine", {.022f * wave, 0, 0}},
        [CHEST] = {"chest", {.025f * wave, .015f * sway, 0}},
        [HEAD] = {"head", {-.03f * wave, .038f * sway, 0}},
        [LS] = {"l_shoulder", {0, 0, -.024f * wave}},
        [RS] = {"r_shoulder", {0, 0, .024f * wave}},
        [LA] = {"l_arm", {.026f * sway, 0, 0}},
        [RA] = {"r_arm", {.036f * sway, 0, .018f * wave}},
        [LL] = {"l_leg", {.018f * step, 0, 0}},
        [RL] = {"r_leg", {-.018f * step, 0, 0}},
        [WEAPON] = {"weapon", {.035f * wave, 0, .045f * sway}},
        [GUARD] = {"shield", {0, .03f * sway, 0}},
        [CLOAK] = {"cape", {.055f * sway, .025f * step, .034f * wave}}
    };
    for (uint32_t i = 0; i < mesh->bone_count; ++i) {
        for (unsigned j = 0; j < JOINTS; ++j) {
            if (strncmp(bones[i].name, motion[j].name, sizeof bones[i].name) != 0) continue;
            div_bd_mat4_t rx, ry, rz, rotation;
            vec3 angle = motion[j].angle;
            div_bd_mat4_rotate_x(&rx, angle.x);
            div_bd_mat4_rotate_y(&ry, angle.y);
            div_bd_mat4_rotate_z(&rz, angle.z);
            div_bd_mat4_mul(&rotation, &ry, &rx);
            div_bd_mat4_mul(&rotation, &rz, &rotation);
            div_bd_mat4_mul(&bones[i].local_pose, &bones[i].local_pose, &rotation);
            break;
        }
    }
    return div_bd_compute_skin_matrices(bones, mesh->bone_count, skin,
                                        DIV_BD_MAX_BONES_PER_SKELETON);
}

typedef struct {
    double x, y, depth;
    vec3 normal;
    uint32_t rgba;
} bd_raster_vertex_t;

typedef struct {
    double depth;
    uint32_t rgba;
    bool body;
} bd_fragment_t;

typedef struct {
    bd_fragment_t fragment;
    size_t next;
} bd_translucent_node_t;

typedef struct {
    bd_fragment_t *fragments;
    size_t *translucent;
    bd_translucent_node_t *nodes;
    size_t node_count, node_capacity;
    bd_rect_t clip, dirty;
    size_t width;
    float ambient[3], light[3], highlight[3];
} bd_raster_t;

static double bd_edge(bd_raster_vertex_t a, bd_raster_vertex_t b, double x, double y)
{
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

static bool bd_top_left(bd_raster_vertex_t a, bd_raster_vertex_t b)
{
    return b.y < a.y || (b.y == a.y && b.x > a.x);
}

static bd_raster_vertex_t bd_project_vertex(const div_bd_vertex_t *v,
                                          const div_bd_actor_draw_t *actor,
                                          float foot_y_min, double scale, float yaw_cos,
                                          float yaw_sin, bool outline)
{
    vec3 p = v->pos, n = v->normal;
    vec3 normal = {yaw_cos * n.x + yaw_sin * n.z, n.y, yaw_cos * n.z - yaw_sin * n.x};
    double x = yaw_cos * (double)p.x + yaw_sin * (double)p.z;
    double y = (double)p.y - foot_y_min;
    double z = yaw_cos * (double)p.z - yaw_sin * (double)p.x;
    if (outline) {
        const double width = .035;
        x += width * normal.x;
        y += width * normal.y;
        z += width * normal.z;
    }
    return (bd_raster_vertex_t){
        actor->foot_screen_x + x * scale,
        actor->foot_screen_y + (.5 * z - .8660254 * y) * scale,
        .5 * y + .8660254 * z, normal, v->color_rgba
    };
}

static div_status_t bd_raster_triangle(bd_raster_t *raster, const bd_raster_vertex_t v[3],
                               bool outline, uint32_t outline_rgba, bool translucent)
{
    if (outline && ((v[0].rgba & 255) < 255 || (v[1].rgba & 255) < 255 ||
                    (v[2].rgba & 255) < 255)) return DIV_OK;
    double area = bd_edge(v[0], v[1], v[2].x, v[2].y);
    if (!isfinite(area) || (outline ? area <= 0 : area >= 0)) return DIV_OK;

    bd_rect_t box = bd_clip_rect(raster->clip,
        fmin(v[0].x, fmin(v[1].x, v[2].x)), fmin(v[0].y, fmin(v[1].y, v[2].y)),
        fmax(v[0].x, fmax(v[1].x, v[2].x)), fmax(v[0].y, fmax(v[1].y, v[2].y)));
    if (box.left >= box.right || box.top >= box.bottom) return DIV_OK;

    bd_rect_t *dirty = &raster->dirty;
    if (box.left < dirty->left) dirty->left = box.left;
    if (box.top < dirty->top) dirty->top = box.top;
    if (box.right > dirty->right) dirty->right = box.right;
    if (box.bottom > dirty->bottom) dirty->bottom = box.bottom;

    for (uint32_t y = box.top; y < box.bottom; ++y) {
        bd_fragment_t *fragment = raster->fragments +
            (size_t)(y - raster->clip.top) * raster->width + (box.left - raster->clip.left);
        for (uint32_t x = box.left; x < box.right; ++x, ++fragment) {
            double edges[3] = {bd_edge(v[1], v[2], x + .5, y + .5),
                               bd_edge(v[2], v[0], x + .5, y + .5),
                               bd_edge(v[0], v[1], x + .5, y + .5)};
            bool inside = true;
            for (unsigned i = 0; i < 3; ++i) {
                bd_raster_vertex_t start = v[(i + 1) % 3], end = v[(i + 2) % 3];
                if (area < 0) {
                    bd_raster_vertex_t swap = start; start = end; end = swap;
                }
                double edge = area < 0 ? -edges[i] : edges[i];
                if (edge < 0 || (edge == 0 && !bd_top_left(start, end))) {
                    inside = false;
                    break;
                }
            }
            if (!inside) continue;
            double a = edges[0] / area, b = edges[1] / area, c = edges[2] / area;
            if (outline) {
                if (!fragment->rgba) fragment->rgba = outline_rgba;
                continue;
            }

            double depth = a * v[0].depth + b * v[1].depth + c * v[2].depth;
            if (fragment->body && depth <= fragment->depth) continue;
            uint32_t alpha = (uint32_t)clamp((float)(a * (v[0].rgba & 255) +
                b * (v[1].rgba & 255) + c * (v[2].rgba & 255) + .5), 0, 255);
            if (!alpha || (alpha < 255) != translucent) continue;

            vec3 normal = unit((vec3){
                (float)(a * v[0].normal.x + b * v[1].normal.x + c * v[2].normal.x),
                (float)(a * v[0].normal.y + b * v[1].normal.y + c * v[2].normal.y),
                (float)(a * v[0].normal.z + b * v[1].normal.z + c * v[2].normal.z)
            });
            float diffuse = clamp(-.42f * normal.x + .76f * normal.y + .49f * normal.z, 0, 1);
            float facing = clamp(.5f * normal.y + .8660254f * normal.z, 0, 1);
            float rim = (1 - facing) * (1 - facing) * (.5f + .5f * normal.y);
            uint32_t rgb = 0;
            for (unsigned channel = 0; channel < 3; ++channel) {
                unsigned shift = 24 - 8 * channel;
                float base = (float)(a * ((v[0].rgba >> shift) & 255) +
                    b * ((v[1].rgba >> shift) & 255) + c * ((v[2].rgba >> shift) & 255)) / 255;
                float gain = raster->ambient[channel] + .55f * diffuse +
                             raster->light[channel] * (.35f + .45f * diffuse);
                float color = base * gain + .16f * rim + raster->highlight[channel];
                rgb = (rgb << 8) | (uint32_t)(clamp(color, 0, 1) * 255 + .5f);
            }
            if (!translucent) {
                *fragment = (bd_fragment_t){depth, (rgb << 8) | alpha, true};
            } else {
                if (!isfinite(depth)) continue;
                if (raster->node_count == raster->node_capacity) {
                    size_t limit = SIZE_MAX / sizeof *raster->nodes;
                    if (raster->node_capacity == limit) return DIV_ERR_BOUNDS;
                    size_t capacity = raster->node_capacity ? raster->node_capacity : 64;
                    if (capacity > limit / 2) capacity = limit;
                    else if (raster->node_capacity) capacity *= 2;
                    if (capacity > limit) capacity = limit;
                    bd_translucent_node_t *nodes = realloc(raster->nodes, capacity * sizeof *nodes);
                    if (!nodes) return DIV_ERR_INTERNAL;
                    raster->nodes = nodes;
                    raster->node_capacity = capacity;
                }
                size_t *link = raster->translucent + (size_t)(fragment - raster->fragments);
                while (*link && raster->nodes[*link - 1].fragment.depth < depth)
                    link = &raster->nodes[*link - 1].next;
                size_t index = raster->node_count++;
                raster->nodes[index] = (bd_translucent_node_t){
                    {depth, (rgb << 8) | alpha, true}, *link
                };
                *link = index + 1;
            }
        }
    }
    return DIV_OK;
}

static div_status_t bd_raster_actor(bd_raster_t *raster, const div_bd_actor_draw_t *actor,
                                   const div_bd_mesh_t *mesh, double scale, bool outline,
                                   bool translucent)
{
    if (!mesh->index_count) return DIV_OK;
    if (!mesh->indices || !mesh->vertices || (mesh->batch_count && !mesh->batches))
        return DIV_ERR_INVALID;

    div_bd_mat4_t skin[DIV_BD_MAX_BONES_PER_SKELETON];
    div_status_t status = bd_actor_pose(mesh, actor->anim_phase, skin);
    if (status != DIV_OK) return status;

    float yaw_cos = cosf(actor->yaw_rad), yaw_sin = sinf(actor->yaw_rad);
    for (uint32_t batch_index = 0; batch_index < (mesh->batch_count ? mesh->batch_count : 1);
         ++batch_index) {
        uint32_t offset = 0, count = mesh->index_count, bone_count = mesh->bone_count;
        const div_bd_mat4_t *matrices = skin;
        div_bd_mat4_t u_bones[DIV_BD_MAX_BONES_PER_BATCH];
        if (mesh->batch_count) {
            const div_bd_batch_t *batch = &mesh->batches[batch_index];
            offset = batch->index_offset;
            count = batch->index_count;
            bone_count = batch->palette_count;
            if (bone_count > DIV_BD_MAX_BONES_PER_BATCH) { status = DIV_ERR_BOUNDS; goto done; }
            for (uint32_t i = 0; i < bone_count; ++i) {
                if (batch->palette[i] >= mesh->bone_count) { status = DIV_ERR_BOUNDS; goto done; }
                u_bones[i] = skin[batch->palette[i]];
            }
            matrices = u_bones;
        }
        if (offset > mesh->index_count || count > mesh->index_count - offset || count % 3)
            { status = DIV_ERR_BOUNDS; goto done; }

        /* A partition can have an empty palette when every vertex is unweighted. */
        for (uint32_t i = 0; i < count; i += 3) {
            div_bd_vertex_t skinned[3];
            bd_raster_vertex_t vertices[3];
            for (unsigned j = 0; j < 3; ++j) {
                uint32_t index = mesh->indices[offset + i + j];
                if (index >= mesh->vertex_count) { status = DIV_ERR_BOUNDS; goto done; }
                const div_bd_vertex_t *source = &mesh->vertices[index];
                if (!bone_count) {
                    for (unsigned k = 0; k < DIV_BD_MAX_SKIN_WEIGHTS; ++k)
                        if (source->bone_weights[k] != 0) { status = DIV_ERR_BOUNDS; goto done; }
                    skinned[j] = *source;
                } else {
                    status = div_bd_skin_vertex(source, matrices, bone_count, &skinned[j]);
                    if (status != DIV_OK) goto done;
                }
                vertices[j] = bd_project_vertex(&skinned[j], actor, mesh->foot_y_min, scale,
                                                yaw_cos, yaw_sin, false);
            }
            status = bd_raster_triangle(raster, vertices, false, 0, translucent);
            if (status != DIV_OK) goto done;
            if (!translucent && outline && (actor->outline_rgba & 255)) {
                for (unsigned j = 0; j < 3; ++j)
                    vertices[j] = bd_project_vertex(&skinned[j], actor, mesh->foot_y_min, scale,
                                                    yaw_cos, yaw_sin, true);
                status = bd_raster_triangle(raster, vertices, true, actor->outline_rgba, false);
                if (status != DIV_OK) goto done;
            }
        }
    }
done:
    return status;
}

static void bd_composite_actor(div_framebuffer_t *fb, bd_raster_t *raster,
                               const bd_view_t *view, double ground_y, double actor_elevation)
{
    bd_rect_t box = raster->dirty;
    if (box.left >= box.right || box.top >= box.bottom) return;
    for (uint32_t y = box.top; y < box.bottom; ++y) {
        bd_fragment_t *fragment = raster->fragments +
            (size_t)(y - raster->clip.top) * raster->width + (box.left - raster->clip.left);
        uint8_t *pixel = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)box.left * 4;
        for (uint32_t x = box.left; x < box.right; ++x, ++fragment, pixel += 4) {
            size_t *head = raster->translucent + (size_t)(fragment - raster->fragments);
            while (*head) {
                bd_translucent_node_t *node = &raster->nodes[*head - 1];
                uint32_t front = node->fragment.rgba;
                *head = node->next;
                uint32_t alpha = front & 255, old_alpha = fragment->rgba & 255;
                uint32_t total = alpha * 255 + old_alpha * (255 - alpha);
                uint32_t blended = 0;
                for (unsigned channel = 0; channel < 3; ++channel) {
                    unsigned shift = 24 - 8 * channel;
                    uint32_t foreground = (front >> shift) & 255;
                    uint32_t background = (fragment->rgba >> shift) & 255;
                    blended = (blended << 8) |
                        ((foreground * alpha * 255 + background * old_alpha *
                          (255 - alpha) + total / 2) / total);
                }
                fragment->rgba = (blended << 8) | ((total + 127) / 255);
            }
            uint32_t rgba = fragment->rgba;
            if (!rgba) continue;
            *fragment = (bd_fragment_t){0};
            float alpha = (rgba & 255) / 255.0f *
                          bd_visibility(view, x + .5, y + .5, ground_y, actor_elevation);
            if (alpha <= 0) continue;
            float old_alpha = pixel[3] / 255.0f * (1 - alpha);
            float total = alpha + old_alpha;
            for (unsigned c = 0; c < 3; ++c) {
                float value = (rgba >> (24 - 8 * c)) & 255;
                pixel[c] = (uint8_t)(clamp((alpha * value + old_alpha * pixel[c]) / total,
                                          0, 255) + .5f);
            }
            pixel[3] = (uint8_t)(clamp(total, 0, 1) * 255 + .5f);
        }
    }
    raster->node_count = 0;
}

div_status_t div_bd_render_hybrid_scene(div_renderer_t *renderer, div_framebuffer_t *fb,
                                       const div_bd_scene_params_t *params,
                                       const div_bd_occlusion_mask_t *occlusion)
{
    if (!renderer || !bd_valid_framebuffer(fb) || !params) return DIV_ERR_INVALID;
    if (!params->actor_count) return DIV_OK;
    if (!params->actors || (params->split_screen && params->viewport_count > 2))
        return DIV_ERR_INVALID;
    if (occlusion && occlusion->width &&
        occlusion->height > SIZE_MAX / occlusion->width) return DIV_ERR_BOUNDS;

    float camera_x, camera_y;
    div_camera_get_interpolated(&renderer->camera, &camera_x, &camera_y);
    if (!isfinite(camera_x) || !isfinite(camera_y) ||
        !isfinite(renderer->camera.zoom) || renderer->camera.zoom <= 0) return DIV_ERR_INVALID;

    div_bd_actor_draw_t *actors;
    size_t count = params->actor_count;
    if (count > SIZE_MAX / sizeof *actors) return DIV_ERR_BOUNDS;
    actors = malloc(count * sizeof *actors);
    if (!actors) return DIV_ERR_INTERNAL;

    div_status_t status = DIV_OK;
    uint32_t view_count = params->split_screen ? params->viewport_count : 1;
    for (uint32_t i = 0; i < view_count && status == DIV_OK; ++i) {
        div_bd_split_viewport_t viewport = params->split_screen ? params->viewports[i] :
            (div_bd_split_viewport_t){0, 0, fb->width, fb->height, true};
        if (!viewport.active) continue;
        bd_view_t view = bd_make_view(renderer, occlusion, fb, viewport, camera_x, camera_y);
        bd_rect_t clip = view.clip;
        if (clip.left >= clip.right || clip.top >= clip.bottom) continue;

        size_t width = clip.right - clip.left, height = clip.bottom - clip.top;
        if (height > SIZE_MAX / sizeof(bd_fragment_t) / width) {
            status = DIV_ERR_BOUNDS;
            break;
        }
        bd_raster_t raster = {.clip = clip, .width = width};
        raster.fragments = calloc(width * height, sizeof *raster.fragments);
        if (!raster.fragments) {
            status = DIV_ERR_INTERNAL;
            break;
        }
        if (height > SIZE_MAX / sizeof *raster.translucent / width) {
            free(raster.fragments);
            status = DIV_ERR_BOUNDS;
            break;
        }
        raster.translucent = calloc(width * height, sizeof *raster.translucent);
        if (!raster.translucent) {
            free(raster.fragments);
            status = DIV_ERR_INTERNAL;
            break;
        }
        memcpy(raster.ambient, params->ambient_rgb, sizeof raster.ambient);

        const double scale = DIV_RENDER_TILE_W * (double)view.zoom;
        uint32_t visible_count = 0;
        for (uint32_t j = 0; j < params->actor_count; ++j) {
            div_bd_actor_draw_t actor = params->actors[j];
            double ground_y = view.oy + ((double)actor.world_x + actor.world_y) * view.half_h;
            double foot_x = view.ox + ((double)actor.world_x - actor.world_y) * view.half_w;
            if (!isfinite(foot_x) || fabs(foot_x) > FLT_MAX ||
                !isfinite(ground_y) || fabs(ground_y) > FLT_MAX ||
                !isfinite(actor.world_z) || !isfinite(actor.yaw_rad) || !isfinite(actor.anim_phase))
                continue;
            /* Sort at ground level so an elevated actor keeps its position in tile order. */
            actor.foot_screen_x = (float)foot_x;
            actor.foot_screen_y = (float)ground_y;
            actors[visible_count++] = actor;
        }
        div_bd_render_sort_actors_by_foot_y(actors, visible_count);

        if (params->show_contact_shadows) {
            for (uint32_t j = 0; j < visible_count; ++j) {
                const div_bd_actor_draw_t *actor = &actors[j];
                double ground_y = view.oy + ((double)actor->world_x + actor->world_y) * view.half_h;
                double foot_y = ground_y - (double)actor->world_z * scale;
                if (!isfinite(foot_y) || fabs(foot_y) > FLT_MAX) continue;
                float projected_foot_y = (float)foot_y;
                if (!isfinite(projected_foot_y)) continue;
                float radius = actor->shadow_radius > 0 ? actor->shadow_radius : 10;
                bd_contact_shadow(fb, clip, &view, actor->foot_screen_x, ground_y, ground_y,
                                  radius * view.zoom, .56f);
            }
        }

        for (uint32_t j = 0; j < visible_count && status == DIV_OK; ++j) {
            div_bd_actor_draw_t actor = actors[j];
            double ground_y = view.oy + ((double)actor.world_x + actor.world_y) * view.half_h;
            double foot_y = ground_y - (double)actor.world_z * scale;
            if (!isfinite(foot_y) || fabs(foot_y) > FLT_MAX) continue;
            actor.foot_screen_y = (float)foot_y;

            div_bd_mesh_t built = {0};
            const div_bd_mesh_t *mesh = actor.mesh;
            if (!mesh) {
                status = div_bd_build_character_mesh(actor.archetype, &built);
                if (status != DIV_OK) break;
                mesh = &built;
            }

            raster.dirty = (bd_rect_t){clip.right, clip.bottom, clip.left, clip.top};
            div_bd_sample_light_grid(&renderer->light_grid, actor.world_x, actor.world_y, raster.light);
            memcpy(raster.highlight, actor.highlight_rgb, sizeof raster.highlight);
            status = bd_raster_actor(&raster, &actor, mesh, scale,
                                     params->outline_enabled && actor.outline_enabled, false);
            if (status == DIV_OK)
                status = bd_raster_actor(&raster, &actor, mesh, scale, false, true);
            if (status == DIV_OK)
                bd_composite_actor(fb, &raster, &view, ground_y,
                                   (double)actor.world_z * scale);
            if (mesh == &built) div_bd_gr2_free_mesh(&built);
        }
        free(raster.nodes);
        free(raster.translucent);
        free(raster.fragments);
    }
    free(actors);
    return status;
}

static void bd_draw_demo_roof(div_framebuffer_t *fb, const bd_view_t *view, uint32_t tx, uint32_t ty)
{
    double x = view->ox + ((double)tx - ty) * view->half_w;
    double y = view->oy + (tx + ty) * view->half_h - BD_ROOF_HEIGHT * view->zoom;
    double thickness = BD_ROOF_THICKNESS * view->zoom;
    bd_rect_t box = bd_clip_rect(view->clip, x - view->half_w - .5, y - view->half_h - .5,
                                x + view->half_w + .5, y + view->half_h + thickness + .5);
    float light[3];
    div_bd_sample_light_grid(&view->renderer->light_grid, (float)tx, (float)ty, light);
    for (uint32_t py = box.top; py < box.bottom; ++py) {
        uint8_t *pixel = fb->rgba + (size_t)py * fb->stride_bytes + (size_t)box.left * 4;
        for (uint32_t px = box.left; px < box.right; ++px, pixel += 4) {
            double u = fabs(px + .5 - x) / view->half_w;
            if (u > 1) continue;
            double edge = (1 - u) * view->half_h, raised = py + .5 - y;
            float coverage = bd_roof_coverage(edge, raised, view->zoom);
            const float top[] = {104, 96, 110}, lip[] = {58, 52, 65};
            const float *stone = raised > edge - thickness ? lip : top;
            for (unsigned c = 0; c < 3; ++c) {
                float value = clamp(stone[c] * (.82f + .35f * light[c]), 0, 255);
                pixel[c] = (uint8_t)(pixel[c] + coverage * (value - pixel[c]) + .5f);
            }
        }
    }
}

div_status_t div_bd_render_demo_citadel_scene(div_framebuffer_t *fb, div_render_mode_t mode,
                                             bool split_screen)
{
    if (!bd_valid_framebuffer(fb) || (split_screen && fb->width > INT32_MAX) ||
        (mode != DIV_RENDER_MODE_CLASSIC && mode != DIV_RENDER_MODE_HD2D_ULTRA))
        return DIV_ERR_INVALID;

    div_renderer_t renderer;
    const div_render_config_t config = {.mode = mode, .bloom_enabled = true, .bloom_intensity = .45f};
    div_status_t status = div_renderer_init(&renderer, &config);
    if (status != DIV_OK) return status;

    uint8_t flags[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H] = {0};
    for (uint32_t y = 0; y < DIV_RENDER_MAP_H; ++y) {
        for (uint32_t x = 0; x < DIV_RENDER_MAP_W; ++x) {
            size_t i = y * DIV_RENDER_MAP_W + x;
            bool wall = (x >= 5 && x <= 16 && (y == 7 || y == 19)) ||
                        (y >= 7 && y <= 19 && (x == 5 || x == 16)) ||
                        (x >= 6 && x <= 15 && y == 11);
            bool arch = y == 11 && x == 11;
            bool roof = y == 11 && x >= 9 && x <= 13;
            renderer.scene.tiles[i] = arch ? DIV_TILE_DOOR_OPEN :
                                      wall ? DIV_TILE_STONE_WALL : DIV_TILE_COBBLESTONE;
            renderer.scene.roof_mask[i] = renderer.light_grid.roof_mask[i] = roof;
            renderer.light_grid.occluders[i] = wall && !arch;
            flags[i] = arch ? DIV_BD_OCCLUSION_DOOR : wall ? DIV_BD_OCCLUSION_WALL : 0;
            if (roof) flags[i] |= DIV_BD_OCCLUSION_ROOF;
        }
    }
    renderer.scene.door_open_mask = 1;
    renderer.scene.player_x = renderer.scene.apprentice_x = NAN;
    renderer.scene.barrel_x = 14; renderer.scene.barrel_y = 9;
    renderer.scene.pyramid_x = 12.7f; renderer.scene.pyramid_y = 15.1f;
    renderer.weather.time_of_day = .84f;
    const div_light_emitter_t lights[] = {
        {1, DIV_LIGHT_TORCH, 9.2f, 11.8f, 4.0f, 1.5f, 1, .53f, .18f, 0, true, 0},
        {2, DIV_LIGHT_TORCH, 13.3f, 11.8f, 4.0f, 1.4f, 1, .60f, .22f, 2, true, 0},
        {3, DIV_LIGHT_CAMPFIRE, 10.1f, 15.9f, 5.2f, 1.8f, 1, .42f, .12f, 1, true, 0},
        {4, DIV_LIGHT_PYRAMID, 12.7f, 15.1f, 4.2f, 1.2f, .18f, .77f, 1, 0, true, 0},
        {5, DIV_LIGHT_SPELL, 14.2f, 13.1f, 3.2f, 1.4f, .42f, .52f, 1, 0, true, 0}
    };
    memcpy(renderer.scene.emitters, lights, sizeof lights);
    renderer.scene.emitter_count = sizeof lights / sizeof lights[0];
    memset(renderer.light_grid.dirty, 1, sizeof renderer.light_grid.dirty);

    const div_bd_actor_draw_t actors[] = {
        {.archetype = DIV_BD_CHAR_PALADIN, .world_x = 11.2f, .world_y = 15.2f,
         .yaw_rad = .25f, .anim_phase = .8f, .shadow_radius = 14, .outline_enabled = true,
         .outline_rgba = 0x171421e8, .hp_ratio = 1, .highlight_rgb = {.05f, .035f, .015f}},
        {.archetype = DIV_BD_CHAR_DEATH_KNIGHT, .world_x = 12.4f, .world_y = 13.9f,
         .yaw_rad = -.35f, .anim_phase = 1.7f, .shadow_radius = 15, .outline_enabled = true,
         .outline_rgba = 0x17111ce8, .hp_ratio = 1, .highlight_rgb = {.055f, .013f, .015f}},
        {.archetype = DIV_BD_CHAR_IMP_RAIDER, .world_x = 8.5f, .world_y = 13.6f,
         .yaw_rad = .36f, .anim_phase = 2.4f, .shadow_radius = 10, .outline_enabled = true,
         .outline_rgba = 0x20161ae8, .hp_ratio = 1},
        {.archetype = DIV_BD_CHAR_SKELETON_GUARD, .world_x = 10.9f, .world_y = 10.7f,
         .yaw_rad = -.19f, .anim_phase = 3.4f, .shadow_radius = 12, .outline_enabled = true,
         .outline_rgba = 0x211c24e8, .hp_ratio = 1},
        {.archetype = DIV_BD_CHAR_BONE_MAGE, .world_x = 14.8f, .world_y = 12.6f,
         .yaw_rad = -.28f, .anim_phase = 4.2f, .shadow_radius = 12, .outline_enabled = true,
         .outline_rgba = 0x181429e8, .hp_ratio = 1, .highlight_rgb = {.015f, .055f, .07f}}
    };
    uint32_t seam = fb->width / 2;
    uint32_t left_width = split_screen && seam ? seam : fb->width;
    div_bd_scene_params_t params = {
        .mode = mode, .outline_enabled = true, .show_contact_shadows = true,
        .split_screen = split_screen, .viewport_count = split_screen && seam ? 2 : 1,
        .viewports = {{0, 0, left_width, fb->height, true},
                      {(int32_t)seam, 0, fb->width - seam, fb->height, true}},
        .actors = actors, .actor_count = sizeof actors / sizeof actors[0],
        .ambient_rgb = {.58f, .53f, .58f}
    };
    const div_bd_occlusion_mask_t mask = {DIV_RENDER_MAP_W, DIV_RENDER_MAP_H, flags};
    div_camera_set_zoom(&renderer.camera, fminf(left_width / 220.0f, fb->height / 175.0f));
    float zoom = renderer.camera.zoom;
    renderer.camera.x = renderer.camera.prev_x = -1.35f * DIV_RENDER_TILE_W * .5f * zoom;
    renderer.camera.y = renderer.camera.prev_y = 22.8f * DIV_RENDER_TILE_H * .5f * zoom;

    for (uint32_t i = 0; i < params.viewport_count && status == DIV_OK; ++i) {
        div_bd_split_viewport_t viewport = params.viewports[i];
        size_t offset = (size_t)viewport.x * 4;
        div_framebuffer_t pane = {
            viewport.width, viewport.height, fb->stride_bytes, fb->rgba + offset,
            fb->capacity_bytes - offset, false
        };
        status = div_renderer_render_frame(&renderer, &pane, 1, 2.25f);
        if (status != DIV_OK) break;
        bd_view_t view = bd_make_view(&renderer, &mask, fb, viewport,
                                     renderer.camera.x, renderer.camera.y);
        for (uint32_t x = 9; x <= 13; ++x) bd_draw_demo_roof(fb, &view, x, 11);
    }
    if (status == DIV_OK) status = div_bd_render_hybrid_scene(&renderer, fb, &params, &mask);
    if (status == DIV_OK && split_screen && seam) {
        for (uint32_t y = 0; y < fb->height; ++y) {
            uint8_t *bar = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)(seam - 1) * 4;
            memcpy(bar, (const uint8_t[]){25, 22, 29, 255, 67, 58, 72, 255}, 8);
        }
    }
    div_renderer_shutdown(&renderer);
    return status;
}

typedef struct {
    float x, y, depth, nx, ny, nz, u, v;
    float color[4];
} bd_mesh_screen_vertex_t;

static bool bd_mesh_project(const div_bd_vertex_t *v, const div_bd_mesh_blit_t *p,
                            bd_mesh_screen_vertex_t *out)
{
    float x = v->pos.x, y = v->pos.y, z = v->pos.z;
    float nx = v->normal.x, ny = v->normal.y, nz = v->normal.z;
    float c = cosf(p->yaw_rad), s = sinf(p->yaw_rad);
    float rx = c * x - s * y, ry = s * x + c * y;
    out->nx = c * nx - s * ny;
    out->ny = s * nx + c * ny;
    out->nz = nz;
    c = cosf(p->pitch_rad); s = sinf(p->pitch_rad);
    out->x = p->foot_screen_x + rx * p->scale;
    out->y = p->foot_screen_y + (-ry * s - z * c) * p->scale;
    out->depth = -ry * c + z * s;
    out->u = v->u; out->v = v->v;
    for (unsigned i = 0; i < 4; ++i)
        out->color[i] = (float)((v->color_rgba >> (24u - 8u * i)) & 255u);
    return isfinite(out->x) && isfinite(out->y) && isfinite(out->depth) &&
           isfinite(out->nx) && isfinite(out->ny) && isfinite(out->nz) &&
           isfinite(out->u) && isfinite(out->v);
}

static float bd_mesh_edge(float ax, float ay, float bx, float by, float x, float y)
{
    return (bx - ax) * (y - ay) - (by - ay) * (x - ax);
}

static void bd_blit_textured_mesh_ex(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                    float *depth_buf, const div_bd_mesh_t *mesh,
                                    const div_bd_texture_t *tex, const div_bd_mesh_blit_t *params,
                                    float ambient_floor)
{
    if (!fb_rgba || !depth_buf || !mesh || !params || !mesh->vertices || !mesh->indices ||
        !fb_w || !fb_h || fb_stride / 4 < fb_w ||
        (size_t)fb_h > SIZE_MAX / fb_stride || (size_t)fb_h > SIZE_MAX / fb_w ||
        !isfinite(params->scale) || !isfinite(params->yaw_rad) || !isfinite(params->pitch_rad))
        return;
    float light_rgb[3], light_x, light_y, light_ambient; bool light_set;
    while (atomic_flag_test_and_set_explicit(&bd_light_lock, memory_order_acquire)) { }
    memcpy(light_rgb, bd_light.rgb, sizeof light_rgb); light_x = bd_light.x;
    light_y = bd_light.y; light_ambient = bd_light.ambient; light_set = bd_light.set;
    atomic_flag_clear_explicit(&bd_light_lock, memory_order_release);
    float ambient = light_set ? light_ambient : .48f;
    if (ambient_floor > 0.0f) ambient = fmaxf(ambient, ambient_floor);
    bool textured = tex && tex->rgba && tex->width && tex->height &&
                    (size_t)tex->width <= SIZE_MAX / 4 / tex->height &&
                    tex->rgba_size >= (size_t)tex->width * tex->height * 4;
    for (uint32_t i = 0; mesh->index_count >= 3 && i <= mesh->index_count - 3; i += 3) {
        bd_mesh_screen_vertex_t v[3];
        bool valid = true;
        for (unsigned j = 0; j < 3; ++j) {
            uint32_t index = mesh->indices[i + j];
            if (index >= mesh->vertex_count || !bd_mesh_project(&mesh->vertices[index], params, &v[j])) {
                valid = false; break;
            }
        }
        if (!valid) continue;
        float area = bd_mesh_edge(v[0].x, v[0].y, v[1].x, v[1].y, v[2].x, v[2].y);
        if (!isfinite(area) || fabsf(area) < 1e-8f) continue;
        float min_x = fminf(v[0].x, fminf(v[1].x, v[2].x));
        float max_x = fmaxf(v[0].x, fmaxf(v[1].x, v[2].x));
        float min_y = fminf(v[0].y, fminf(v[1].y, v[2].y));
        float max_y = fmaxf(v[0].y, fmaxf(v[1].y, v[2].y));
        if (max_x < 0 || max_y < 0 || min_x >= (float)fb_w || min_y >= (float)fb_h) continue;
        uint32_t x0 = (uint32_t)fmaxf(0, floorf(min_x));
        uint32_t y0 = (uint32_t)fmaxf(0, floorf(min_y));
        uint32_t x1 = max_x >= (float)(fb_w - 1) ? fb_w - 1 : (uint32_t)ceilf(max_x);
        uint32_t y1 = max_y >= (float)(fb_h - 1) ? fb_h - 1 : (uint32_t)ceilf(max_y);
        for (uint32_t y = y0; y <= y1; ++y) {
            for (uint32_t x = x0; x <= x1; ++x) {
                float px = (float)x + .5f, py = (float)y + .5f;
                float w0 = bd_mesh_edge(v[1].x, v[1].y, v[2].x, v[2].y, px, py) / area;
                float w1 = bd_mesh_edge(v[2].x, v[2].y, v[0].x, v[0].y, px, py) / area;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float depth = w0*v[0].depth + w1*v[1].depth + w2*v[2].depth;
                size_t di = (size_t)y * fb_w + x;
                if (!(depth > depth_buf[di])) continue;
                float rgba[4];
                if (textured) {
                    float u = w0*v[0].u + w1*v[1].u + w2*v[2].u;
                    float vv = w0*v[0].v + w1*v[1].v + w2*v[2].v;
                    if (!isfinite(u) || !isfinite(vv)) continue;
                    uint32_t tx = (uint32_t)((u - floorf(u)) * tex->width);
                    uint32_t ty = (uint32_t)((vv - floorf(vv)) * tex->height);
                    if (tx >= tex->width) tx = 0;
                    if (ty >= tex->height) ty = 0;
                    const uint8_t *sample = tex->rgba + ((size_t)ty * tex->width + tx) * 4;
                    for (unsigned k = 0; k < 4; ++k) rgba[k] = sample[k];
                } else {
                    for (unsigned k = 0; k < 4; ++k)
                        rgba[k] = w0*v[0].color[k] + w1*v[1].color[k] + w2*v[2].color[k];
                }
                rgba[3] *= (float)(params->tint_rgba & 255u) / 255.0f;
                if (rgba[3] < 128.0f) continue;
                float nx = w0*v[0].nx + w1*v[1].nx + w2*v[2].nx;
                float ny = w0*v[0].ny + w1*v[1].ny + w2*v[2].ny;
                float nz = w0*v[0].nz + w1*v[1].nz + w2*v[2].nz;
                float length = sqrtf(nx*nx + ny*ny + nz*nz);
                if (length > 1e-8f && isfinite(length)) { nx /= length; ny /= length; nz /= length; }
                else { nx = 0; ny = 0; nz = 1; }
                float light = ambient + .58f * (light_set ? fmaxf(0, light_x*nx + light_y*ny + sqrtf(fmaxf(0, 1.0f - light_x*light_x - light_y*light_y))*nz) : fmaxf(0, -.35f*nx - .55f*ny + .758f*nz));
                float rim = params->hd2d ? .18f * powf(1.0f - fminf(1.0f, fabsf(-ny*cosf(params->pitch_rad) + nz*sinf(params->pitch_rad))), 2.0f) : 0;
                uint8_t *dst = fb_rgba + (size_t)y * fb_stride + (size_t)x * 4;
                for (unsigned k = 0; k < 3; ++k) {
                    float tint = (float)((params->tint_rgba >> (24u - 8u*k)) & 255u) / 255.0f;
                    float warm = k == 0 ? 1.0f : k == 1 ? .65f : .3f;
                    float value = rgba[k] * tint * (light_set ? light_rgb[k] : 1.0f) * (light * (params->hd2d ? 1.1f : 1.0f) + rim * warm);
                    dst[k] = (uint8_t)fminf(255.0f, fmaxf(0.0f, value));
                }
                dst[3] = 255;
                depth_buf[di] = depth;
            }
        }
    }
}

void div_bd_blit_textured_mesh(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                               float *depth_buf, const div_bd_mesh_t *mesh,
                               const div_bd_texture_t *tex, const div_bd_mesh_blit_t *params)
{
    bd_blit_textured_mesh_ex(fb_rgba, fb_w, fb_h, fb_stride, depth_buf, mesh, tex, params, 0.0f);
}

void div_bd_draw_actor_ground_fx(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                 float foot_x, float foot_y, float radius_x, uint32_t ring_rgb)
{
    if (!fb_rgba || !fb_w || !fb_h || fb_stride / 4 < fb_w ||
        (size_t)fb_h > SIZE_MAX / fb_stride ||
        !isfinite(foot_x) || !isfinite(foot_y) || !isfinite(radius_x) || radius_x <= 0) return;
    float ry = radius_x * .44f;
    if (!isfinite(ry) || ry < .001f || radius_x > 1e7f) return;
    float left = foot_x - radius_x - 4, right = foot_x + radius_x * 2.4f + 4;
    float top = foot_y - ry * 2.2f - 4, bottom = foot_y + ry + 4;
    if (right < 0 || bottom < 0 || left >= (float)fb_w || top >= (float)fb_h) return;
    uint32_t x0 = (uint32_t)fmaxf(0, floorf(left));
    uint32_t y0 = (uint32_t)fmaxf(0, floorf(top));
    uint32_t x1 = right >= (float)(fb_w - 1) ? fb_w - 1 : (uint32_t)ceilf(right);
    uint32_t y1 = bottom >= (float)(fb_h - 1) ? fb_h - 1 : (uint32_t)ceilf(bottom);
    for (uint32_t y = y0; y <= y1; ++y) for (uint32_t x = x0; x <= x1; ++x) {
        float dx = (float)x + .5f - foot_x, dy = (float)y + .5f - foot_y;
        float sx = (dx - radius_x * .65f) / (radius_x * 1.55f);
        float sy = (dy + ry * .5f + dx * .13f) / (ry * .85f);
        float shadow = .45f * fmaxf(0, 1.0f - sx*sx - sy*sy);
        uint8_t *dst = fb_rgba + (size_t)y * fb_stride + (size_t)x * 4;
        if (!ring_rgb) {
            for (unsigned k = 0; k < 3; ++k)
                dst[k] = (uint8_t)(dst[k] * (1.0f - shadow));
            continue;
        }
        float dist = sqrtf((dx/radius_x)*(dx/radius_x) + (dy/ry)*(dy/ry));
        float edge = fabsf(dist - 1.0f) * fminf(radius_x, ry);
        float ring = fmaxf(0, fminf(1, 1.5f - edge));
        float glow = .18f * fmaxf(0, 1.0f - edge / 4.0f);
        for (unsigned k = 0; k < 3; ++k) {
            float base = dst[k] * (1.0f - shadow);
            float color = (float)((ring_rgb >> (16u - 8u*k)) & 255u);
            dst[k] = (uint8_t)fminf(255.0f, base * (1.0f - ring) + color * fminf(1.0f, ring + glow));
        }
    }
}

enum { BD_PATH_CAP = 4096 };
typedef struct { const char *mesh, *texture; uint32_t tint; const char *fallback_texture; } bd_real_part_t;

static bool bd_real_path(char out[BD_PATH_CAP], const char *root, const char *rel)
{
    size_t n = strlen(root);
    if (!n || n >= BD_PATH_CAP) return false;
    memcpy(out, root, n + 1);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= BD_PATH_CAP || (len == 1 && rel[0] == '.') ||
            (len == 2 && rel[0] == '.' && rel[1] == '.')) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[BD_PATH_CAP];
        DIR *dir = opendir(out);
        if (!dir) return false;
        bool match = false;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            size_t i = 0;
            if (strlen(entry->d_name) != len) continue;
            while (i < len && tolower((unsigned char)entry->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len) { memcpy(found, entry->d_name, len + 1); match = true; break; }
        }
        closedir(dir);
        if (!match) return false;
        name = found;
#endif
        if (n + len + 2 > BD_PATH_CAP) return false;
        if (out[n - 1] != '/' && out[n - 1] != '\\') out[n++] = '/';
        memcpy(out + n, name, len); n += len; out[n] = '\0';
        rel = end;
    }
    return true;
}

static void bd_real_load_texture(const char *data_dir, const char *rel, const char *fallback,
                                 div_bd_texture_t *texture)
{
    char path[BD_PATH_CAP];
    if (bd_real_path(path, data_dir, rel) &&
        div_bd_gr2_load_texture_file(path, 0, texture) == DIV_OK) return;
    if (fallback && bd_real_path(path, data_dir, fallback))
        (void)div_bd_gr2_load_texture_file(path, 0, texture);
}

void div_bd_blit_mesh_shadow(uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                             uint8_t *shadow_mask, const div_bd_mesh_t *mesh,
                             const div_bd_mesh_blit_t *params)
{
    if (!fb_rgba || !shadow_mask || !mesh || !params || !mesh->vertices || !mesh->indices ||
        !fb_w || !fb_h || fb_stride / 4 < fb_w || (size_t)fb_h > SIZE_MAX / fb_stride ||
        (size_t)fb_h > SIZE_MAX / fb_w || !isfinite(params->foot_screen_x) ||
        !isfinite(params->foot_screen_y) || !isfinite(params->scale) ||
        !isfinite(params->yaw_rad) || !isfinite(params->pitch_rad)) return;
    float c = cosf(params->yaw_rad), s = sinf(params->yaw_rad);
    float pitch = sinf(params->pitch_rad);
    for (uint32_t i = 0; mesh->index_count >= 3 && i <= mesh->index_count - 3; i += 3) {
        float x[3], y[3];
        bool valid = true;
        for (unsigned j = 0; j < 3; ++j) {
            uint32_t index = mesh->indices[i + j];
            if (index >= mesh->vertex_count) { valid = false; break; }
            div_bd_vec3_t p = mesh->vertices[index].pos;
            float rx = c * p.x - s * p.y, ry = s * p.x + c * p.y;
            x[j] = params->foot_screen_x + (rx + p.z * .42f) * params->scale;
            y[j] = params->foot_screen_y + (-ry * pitch - p.z * .30f) * params->scale;
            if (!isfinite(x[j]) || !isfinite(y[j])) { valid = false; break; }
        }
        if (!valid) continue;
        float area = bd_mesh_edge(x[0], y[0], x[1], y[1], x[2], y[2]);
        if (!isfinite(area) || fabsf(area) < 1e-8f) continue;
        float min_x = fminf(x[0], fminf(x[1], x[2]));
        float max_x = fmaxf(x[0], fmaxf(x[1], x[2]));
        float min_y = fminf(y[0], fminf(y[1], y[2]));
        float max_y = fmaxf(y[0], fmaxf(y[1], y[2]));
        if (max_x < 0 || max_y < 0 || min_x >= (float)fb_w || min_y >= (float)fb_h) continue;
        uint32_t x0 = (uint32_t)fmaxf(0, floorf(min_x));
        uint32_t y0 = (uint32_t)fmaxf(0, floorf(min_y));
        uint32_t x1 = max_x >= (float)(fb_w - 1) ? fb_w - 1 : (uint32_t)ceilf(max_x);
        uint32_t y1 = max_y >= (float)(fb_h - 1) ? fb_h - 1 : (uint32_t)ceilf(max_y);
        for (uint32_t py = y0; py <= y1; ++py) for (uint32_t px = x0; px <= x1; ++px) {
            float fx = (float)px + .5f, fy = (float)py + .5f;
            float a = bd_mesh_edge(x[1], y[1], x[2], y[2], fx, fy) / area;
            float b = bd_mesh_edge(x[2], y[2], x[0], y[0], fx, fy) / area;
            float d = bd_mesh_edge(x[0], y[0], x[1], y[1], fx, fy) / area;
            if (a >= 0 && b >= 0 && d >= 0) shadow_mask[(size_t)py * fb_w + px] = 1;
        }
    }
}

static void bd_real_ring(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                         float foot_x, float foot_y, uint32_t rgb)
{
    if (!rgb) return;
    const float rx = 20.0f, ry = 8.8f;
    if (foot_x + rx + 2 < 0 || foot_y + ry + 2 < 0 ||
        foot_x - rx - 2 >= (float)w || foot_y - ry - 2 >= (float)h) return;
    uint32_t x0 = (uint32_t)fmaxf(0, floorf(foot_x - rx - 2));
    uint32_t y0 = (uint32_t)fmaxf(0, floorf(foot_y - ry - 2));
    uint32_t x1 = foot_x + rx + 2 >= (float)(w - 1) ? w - 1 : (uint32_t)ceilf(foot_x + rx + 2);
    uint32_t y1 = foot_y + ry + 2 >= (float)(h - 1) ? h - 1 : (uint32_t)ceilf(foot_y + ry + 2);
    for (uint32_t y = y0; y <= y1; ++y) for (uint32_t x = x0; x <= x1; ++x) {
        float dx = ((float)x + .5f - foot_x) / rx, dy = ((float)y + .5f - foot_y) / ry;
        float edge = fabsf(sqrtf(dx * dx + dy * dy) - 1.0f) * ry;
        float alpha = fmaxf(0, fminf(1, 1.5f - edge));
        uint8_t *dst = fb + (size_t)y * stride + (size_t)x * 4;
        for (unsigned k = 0; k < 3; ++k) {
            float color = (float)((rgb >> (16u - 8u * k)) & 255u);
            dst[k] = (uint8_t)(dst[k] * (1.0f - alpha) + color * alpha);
        }
    }
}

enum { BD_HERO_PARTS = 7, BD_DK_PARTS = 9, BD_DK_SWORD = BD_DK_PARTS - 1, BD_REAL_ANIMS = 12 };

typedef struct {
    bool initialized;
    char data_dir[BD_PATH_CAP], mesh_path[BD_PATH_CAP];
    div_bd_gr2_skeleton_t skel;
    div_bd_mesh_t hero_meshes[BD_HERO_PARTS], dk_meshes[BD_DK_PARTS], dk_hip_sword_mesh;
    div_bd_texture_t hero_textures[BD_HERO_PARTS], dk_textures[BD_DK_PARTS];
    struct { char rel_path[256]; bool valid; div_bd_gr2_anim_t anim; } anims[BD_REAL_ANIMS];
    size_t next_anim_evict;
    uint8_t armor_tier, cached_weapon_class;
    div_bd_texture_t armor_textures[BD_HERO_PARTS];
    div_bd_mesh_t boots_mesh, gloves_mesh, shield_mesh, weapon_mesh, weapon_hip_mesh;
    div_bd_texture_t boots_tex, gloves_tex, shield_tex, weapon_tex;
    div_bd_mat4_t *world, *skin;
} bd_real_cache_t;

static bd_real_cache_t bd_real_caches[3];
static bool bd_real_atexit_registered;
static bd_real_cache_t *bd_real_current = &bd_real_caches[0];
#define g_bd_cache (*bd_real_current)

static void bd_real_cache_clear(void)
{
    for (size_t i = 0; i < BD_REAL_ANIMS; ++i) div_bd_gr2_free_anim(&g_bd_cache.anims[i].anim);
    for (size_t i = 0; i < BD_HERO_PARTS; ++i) {
        div_bd_gr2_free_mesh(&g_bd_cache.hero_meshes[i]);
        div_bd_texture_free(&g_bd_cache.hero_textures[i]);
        div_bd_texture_free(&g_bd_cache.armor_textures[i]);
    }
    for (size_t i = 0; i < BD_DK_PARTS; ++i) {
        div_bd_gr2_free_mesh(&g_bd_cache.dk_meshes[i]);
        div_bd_texture_free(&g_bd_cache.dk_textures[i]);
    }
    div_bd_gr2_free_mesh(&g_bd_cache.dk_hip_sword_mesh);
    div_bd_gr2_free_mesh(&g_bd_cache.boots_mesh);
    div_bd_gr2_free_mesh(&g_bd_cache.gloves_mesh);
    div_bd_gr2_free_mesh(&g_bd_cache.shield_mesh);
    div_bd_gr2_free_mesh(&g_bd_cache.weapon_mesh);
    div_bd_gr2_free_mesh(&g_bd_cache.weapon_hip_mesh);
    div_bd_texture_free(&g_bd_cache.boots_tex);
    div_bd_texture_free(&g_bd_cache.gloves_tex);
    div_bd_texture_free(&g_bd_cache.shield_tex);
    div_bd_texture_free(&g_bd_cache.weapon_tex);
    div_bd_gr2_free_skeleton(&g_bd_cache.skel);
    free(g_bd_cache.world); free(g_bd_cache.skin);
    memset(&g_bd_cache, 0, sizeof(g_bd_cache));
}

static void bd_real_cache_cleanup_all(void)
{
    for (size_t i = 0; i < sizeof bd_real_caches / sizeof bd_real_caches[0]; ++i) {
        bd_real_current = &bd_real_caches[i];
        bd_real_cache_clear();
    }
}

static div_bd_gr2_anim_t *bd_real_cache_get_anim(const char *data_dir, const char *rel_path)
{
    if (!rel_path || strlen(rel_path) >= sizeof(g_bd_cache.anims[0].rel_path)) return NULL;
    for (size_t i = 0; i < BD_REAL_ANIMS; ++i)
        if (g_bd_cache.anims[i].valid && !strcmp(g_bd_cache.anims[i].rel_path, rel_path))
            return &g_bd_cache.anims[i].anim;
    char path[BD_PATH_CAP];
    if (!bd_real_path(path, data_dir, rel_path)) return NULL;
    size_t index = g_bd_cache.next_anim_evict % BD_REAL_ANIMS;
    div_bd_gr2_free_anim(&g_bd_cache.anims[index].anim);
    memset(&g_bd_cache.anims[index], 0, sizeof(g_bd_cache.anims[index]));
    if (div_bd_gr2_load_anim_file(path, &g_bd_cache.anims[index].anim) != DIV_OK) {
        div_bd_gr2_free_anim(&g_bd_cache.anims[index].anim);
        memset(&g_bd_cache.anims[index], 0, sizeof(g_bd_cache.anims[index]));
        return NULL;
    }
    memcpy(g_bd_cache.anims[index].rel_path, rel_path, strlen(rel_path) + 1);
    g_bd_cache.anims[index].valid = true;
    ++g_bd_cache.next_anim_evict;
    return &g_bd_cache.anims[index].anim;
}

static div_status_t bd_render_real_actor_locked(const char *data_dir, uint8_t *fb_rgba,
                                      uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                      float foot_x, float foot_y, float scale, float yaw_rad,
                                      const char *anim_rel_path, float anim_time,
                                      bool is_dk, bool is_female, uint8_t armor_tier,
                                      uint8_t weapon_class, bool has_shield, uint32_t ring_rgb, bool hd2d)
{
    static const bd_real_part_t hero[BD_HERO_PARTS] = {
        {"Hero_Head", "Artwork/Hero/Textures/head01a.gr2", 0xffffffffu, NULL},
        {"Hero_Hair02A", "Artwork/Hero/Textures/hair01a.gr2", 0xf0d28effu, NULL},
        {"Hero_Body", "Artwork/Hero/Textures/body06.gr2", 0xffffffffu, NULL},
        {"Hero_Legs", "Artwork/Hero/Textures/legs01.gr2", 0xffffffffu, NULL},
        {"Hero_arms", "Artwork/Hero/Textures/arms01.gr2", 0xffffffffu, NULL},
        {"Hero_hands", "Artwork/Hero/Textures/arms01.gr2", 0xffffffffu, NULL},
        {"Hero_Feet", "Artwork/Hero/Textures/legs01.gr2", 0xffffffffu, NULL}
    };
    static const bd_real_part_t female[BD_HERO_PARTS] = {
        {"FHero_Head", "Artwork/Hero/Textures/heaF01a.gr2", 0xffffffffu, "Artwork/Hero/Textures/head01a.gr2"},
        {"FHero_Hair02A", "Artwork/Hero/Textures/hair01a.gr2", 0xf0d28effu, NULL},
        {"FHero_Body", "Artwork/Hero/Textures/bodF06.gr2", 0xffffffffu, NULL},
        {"FHero_Legs", "Artwork/Hero/Textures/legs01.gr2", 0xffffffffu, NULL},
        {"FHero_arms", "Artwork/Hero/Textures/arms01.gr2", 0xffffffffu, NULL},
        {"FHero_hands", "Artwork/Hero/Textures/arms01.gr2", 0xffffffffu, NULL},
        {"FHero_Feet", "Artwork/Hero/Textures/legs01.gr2", 0xffffffffu, NULL}
    };
    static const bd_real_part_t knight[BD_DK_PARTS] = {
        {"HelmetDK", "Artwork/Hero/Textures/helmDK.gr2", 0xffffffffu, NULL},
        {"Hero_Body", "Artwork/Hero/Textures/bodyDK.gr2", 0xffffffffu, NULL},
        {"Hero Pad plate", "Artwork/Hero/Textures/padsDK.gr2", 0xffffffffu, "Artwork/Hero/Textures/armsDK.gr2"},
        {"Hero_Legs", "Artwork/Hero/Textures/legsDK.gr2", 0xffffffffu, NULL},
        {"LegsDK", "Artwork/Hero/Textures/legsDK2.gr2", 0xffffffffu, "Artwork/Hero/Textures/legsDK.gr2"},
        {"Hero_arms", "Artwork/Hero/Textures/armsDK.gr2", 0xffffffffu, NULL},
        {"Hero_hands", "Artwork/Hero/Textures/glovDK.gr2", 0xffffffffu, NULL},
        {"Hero_Feet", "Artwork/Hero/Textures/legsDK.gr2", 0xffffffffu, NULL},
        [BD_DK_SWORD] = {"Sword Deathknight", "Artwork/Weapons/DeathknightSword.gr2", 0xe0e8f4ffu,
                         "Artwork/Hero/Textures/armsDK.gr2"}
    };
    static const struct { const char *mesh, *texture, *fallback; } weapons[] = {
        [1] = {"Sword Broad", "Artwork/Weapons/broadsword.gr2", NULL},
        [2] = {"Axe Regular", "Artwork/Weapons/1handaxe.gr2", NULL},
        [3] = {"Spear Regular", "Artwork/Weapons/broadsword.gr2", "Artwork/Hero/Textures/arms01.gr2"},
        [4] = {"Bow Long", "Artwork/Weapons/bow.gr2", NULL},
        [5] = {"Crossbow Regular", "Artwork/Weapons/crossbow.gr2", NULL},
        [6] = {"Staff Regular", "Artwork/Weapons/staff.gr2", NULL},
        [7] = {"Dagger Regular", "Artwork/Weapons/broadsword.gr2", NULL},
        [8] = {"Club Mace", "Artwork/Weapons/broadsword.gr2", NULL}
    };
    if (!data_dir || !fb_rgba || !fb_w || !fb_h || !isfinite(foot_x) ||
        !isfinite(foot_y) || !isfinite(scale) || !isfinite(yaw_rad)) return DIV_ERR_INVALID;
    if ((uint64_t)fb_w * 4u > SIZE_MAX || fb_stride < (size_t)fb_w * 4u ||
        (size_t)fb_h > SIZE_MAX / fb_stride || (size_t)fb_h > SIZE_MAX / fb_w ||
        (size_t)fb_w * fb_h > SIZE_MAX / sizeof(float)) return DIV_ERR_BOUNDS;
    if (!bd_real_atexit_registered) {
        if (atexit(bd_real_cache_cleanup_all) != 0) return DIV_ERR_INTERNAL;
        bd_real_atexit_registered = true;
    }
    const bd_real_part_t *parts = is_dk ? knight : (is_female ? female : hero);
    div_bd_mesh_t *meshes = is_dk ? g_bd_cache.dk_meshes : g_bd_cache.hero_meshes;
    div_bd_texture_t *textures = is_dk ? g_bd_cache.dk_textures : g_bd_cache.hero_textures;
    size_t base_count = is_dk ? BD_DK_PARTS : BD_HERO_PARTS;
    if (!g_bd_cache.initialized || strcmp(g_bd_cache.data_dir, data_dir) != 0) {
        bd_real_cache_clear();
        size_t len = strlen(data_dir);
        if (len >= BD_PATH_CAP) return DIV_ERR_BOUNDS;
        memcpy(g_bd_cache.data_dir, data_dir, len + 1);
        char *mesh_path = g_bd_cache.mesh_path;
        if (!bd_real_path(mesh_path, data_dir, is_female && !is_dk ?
                          "Artwork/Hero/Hero_Female_Armed.GR2" : "Artwork/Hero/Hero_Male_Armed.GR2")) return DIV_OK;
        if (div_bd_gr2_load_skeleton_file(mesh_path, &g_bd_cache.skel) == DIV_OK &&
            g_bd_cache.skel.bone_count &&
            (uint64_t)g_bd_cache.skel.bone_count * sizeof(*g_bd_cache.world) <= SIZE_MAX) {
            size_t bytes = (size_t)g_bd_cache.skel.bone_count * sizeof(*g_bd_cache.world);
            g_bd_cache.world = malloc(bytes);
            g_bd_cache.skin = malloc(bytes);
            if (!g_bd_cache.world || !g_bd_cache.skin) {
                bd_real_cache_clear();
                return DIV_ERR_INTERNAL;
            }
        }
        for (size_t i = 0; i < base_count; ++i) {
            (void)div_bd_gr2_load_mesh_file(mesh_path, parts[i].mesh, &meshes[i]);
            bd_real_load_texture(data_dir, parts[i].texture, parts[i].fallback_texture, &textures[i]);
        }
        if (is_dk) {
            (void)div_bd_gr2_load_mesh_file(mesh_path, "Sword Deathknight01", &g_bd_cache.dk_hip_sword_mesh);
        } else {
            (void)div_bd_gr2_load_mesh_file(mesh_path, is_female ? "FHero_Boots" : "Hero_Boots", &g_bd_cache.boots_mesh);
            (void)div_bd_gr2_load_mesh_file(mesh_path, is_female ? "FHero_gloves" : "Hero_gloves", &g_bd_cache.gloves_mesh);
            (void)div_bd_gr2_load_mesh_file(mesh_path, "Shield Kite05", &g_bd_cache.shield_mesh);
            bd_real_load_texture(data_dir, "Artwork/Weapons/shield05.gr2",
                                 "Artwork/Hero/Textures/arms01.gr2", &g_bd_cache.shield_tex);
        }
        g_bd_cache.initialized = true;
    }
    if (!is_dk && g_bd_cache.armor_tier != armor_tier) {
        for (size_t i = 0; i < BD_HERO_PARTS; ++i) div_bd_texture_free(&g_bd_cache.armor_textures[i]);
        div_bd_texture_free(&g_bd_cache.boots_tex);
        div_bd_texture_free(&g_bd_cache.gloves_tex);
        g_bd_cache.armor_tier = armor_tier;
        if (armor_tier) {
            unsigned max_tier = is_female ? 3 : 9;
            unsigned tier = armor_tier > max_tier ? max_tier : armor_tier;
            char rel[128];
            for (size_t i = 2; i < BD_HERO_PARTS; ++i) {
                if (i == 6) continue;
                const char *part = i == 2 ? (is_female ? "bodF" : "body") :
                                   (i == 3 || i == 6 ? "legs" : "arms");
                unsigned number = tier * 10 + (!is_female && i == 2 && tier == 1 ? 1 : 0);
                (void)snprintf(rel, sizeof rel, "Artwork/Hero/Textures/%s%02u.gr2", part, number);
                bd_real_load_texture(data_dir, rel, NULL, &g_bd_cache.armor_textures[i]);
            }
            unsigned gear_number = armor_tier == 1 ? 10 : (armor_tier == 2 ? 30 : 60);
            (void)snprintf(rel, sizeof rel, "Artwork/Hero/Textures/boot%02u.gr2", armor_tier == 1 ? 30u : 60u);
            bd_real_load_texture(data_dir, rel, "Artwork/Hero/Textures/legs01.gr2", &g_bd_cache.boots_tex);
            bd_real_load_texture(data_dir, rel, "Artwork/Hero/Textures/legs01.gr2", &g_bd_cache.armor_textures[6]);
            (void)snprintf(rel, sizeof rel, "Artwork/Hero/Textures/glov%02u.gr2", gear_number);
            bd_real_load_texture(data_dir, rel, "Artwork/Hero/Textures/arms01.gr2", &g_bd_cache.gloves_tex);
        }
    }
    if (!is_dk && weapon_class != g_bd_cache.cached_weapon_class) {
        div_bd_gr2_free_mesh(&g_bd_cache.weapon_mesh);
        div_bd_gr2_free_mesh(&g_bd_cache.weapon_hip_mesh);
        div_bd_texture_free(&g_bd_cache.weapon_tex);
        if (weapon_class > 0 && weapon_class < sizeof weapons / sizeof weapons[0]) {
            (void)div_bd_gr2_load_mesh_file(g_bd_cache.mesh_path, weapons[weapon_class].mesh,
                                           &g_bd_cache.weapon_mesh);
            if (weapon_class == 1)
                (void)div_bd_gr2_load_mesh_file(g_bd_cache.mesh_path, "Sword Broad01",
                                               &g_bd_cache.weapon_hip_mesh);
            bd_real_load_texture(data_dir, weapons[weapon_class].texture, weapons[weapon_class].fallback,
                                 &g_bd_cache.weapon_tex);
        }
        g_bd_cache.cached_weapon_class = weapon_class;
    }

    div_bd_gr2_anim_t *anim = bd_real_cache_get_anim(data_dir, anim_rel_path);
    if (!anim) anim = bd_real_cache_get_anim(data_dir, "Artwork/Hero/Still_X.gr2");
    float eval_time = anim_time;
    if (anim && anim_rel_path && strstr(anim_rel_path, "DIE_") &&
        anim->duration > 0.0f && anim_time >= anim->duration)
        eval_time = anim->duration > 0.02f ? anim->duration - 0.01f : anim->duration;
    bool ready = anim && g_bd_cache.world && g_bd_cache.skin &&
        div_bd_gr2_eval_anim(&g_bd_cache.skel, anim, eval_time,
                             g_bd_cache.world, g_bd_cache.skin) == DIV_OK;
    enum { MAX_DRAW_PARTS = BD_HERO_PARTS + 4 > BD_DK_PARTS ? BD_HERO_PARTS + 4 : BD_DK_PARTS };
    struct draw_part {
        const div_bd_mesh_t *mesh;
        const div_bd_texture_t *texture;
        uint32_t tint;
    } draw[MAX_DRAW_PARTS];
    size_t count = base_count;
    for (size_t i = 0; i < base_count; ++i) {
        const div_bd_texture_t *texture = &textures[i];
        if (!is_dk && armor_tier && g_bd_cache.armor_textures[i].rgba)
            texture = &g_bd_cache.armor_textures[i];
        draw[i] = (struct draw_part){&meshes[i], texture, parts[i].tint};
    }
    if (is_dk) {
        if (!anim_rel_path || (!strstr(anim_rel_path, "fight") && !strstr(anim_rel_path, "Fight")))
            draw[BD_DK_SWORD].mesh = &g_bd_cache.dk_hip_sword_mesh;
    } else {
        if (weapon_class > 0) {
            const div_bd_mesh_t *weapon = &g_bd_cache.weapon_mesh;
            if ((!anim_rel_path || strstr(anim_rel_path, "Still")) && g_bd_cache.weapon_hip_mesh.vertices)
                weapon = &g_bd_cache.weapon_hip_mesh;
            draw[count++] = (struct draw_part){weapon, &g_bd_cache.weapon_tex, 0xffffffffu};
        }
        if (armor_tier > 0) {
            draw[count++] = (struct draw_part){&g_bd_cache.boots_mesh, &g_bd_cache.boots_tex, 0xffffffffu};
            draw[count++] = (struct draw_part){&g_bd_cache.gloves_mesh, &g_bd_cache.gloves_tex, 0xffffffffu};
        }
        if (has_shield && weapon_class != 3 && weapon_class != 4 && weapon_class != 5 && weapon_class != 6)
            draw[count++] = (struct draw_part){&g_bd_cache.shield_mesh, &g_bd_cache.shield_tex, 0xffffffffu};
    }
    div_bd_mesh_t skinned[MAX_DRAW_PARTS] = {0};
    for (size_t i = 0; i < count; ++i) {
        if (ready && draw[i].mesh->vertices)
            (void)div_bd_gr2_skin_mesh(draw[i].mesh, &g_bd_cache.skel,
                                       g_bd_cache.world, g_bd_cache.skin, &skinned[i]);
        if (skinned[i].vertices) draw[i].mesh = &skinned[i];
    }
    size_t pixels = (size_t)fb_w * fb_h;
    div_status_t status = bd_scratch_prepare(pixels) ? DIV_OK : DIV_ERR_INTERNAL;
    uint8_t *mask = bd_scratch.mask; float *depth = bd_scratch.depth;
    if (status == DIV_OK) {
        div_bd_mesh_blit_t p = {.foot_screen_x = foot_x, .foot_screen_y = foot_y,
                                .scale = scale, .yaw_rad = yaw_rad, .pitch_rad = .65f, .hd2d = hd2d};
        bd_real_ring(fb_rgba, fb_w, fb_h, fb_stride, foot_x, foot_y, ring_rgb);
        for (size_t i = 0; i < count; ++i)
            div_bd_blit_mesh_shadow(fb_rgba, fb_w, fb_h, fb_stride, mask, draw[i].mesh, &p);
        for (uint32_t y = 0; y < fb_h; ++y) for (uint32_t x = 0; x < fb_w; ++x) {
            size_t i = (size_t)y * fb_w + x;
            depth[i] = -INFINITY;
            if (mask[i]) {
                uint8_t *dst = fb_rgba + (size_t)y * fb_stride + (size_t)x * 4;
                for (unsigned k = 0; k < 3; ++k) dst[k] = (uint8_t)(dst[k] * .38f);
            }
        }
        for (size_t i = 0; i < count; ++i) {
            p.tint_rgba = draw[i].tint;
            const div_bd_texture_t *texture = draw[i].texture;
            bd_blit_textured_mesh_ex(fb_rgba, fb_w, fb_h, fb_stride, depth, draw[i].mesh,
                                     texture->rgba ? texture : NULL, &p, is_dk ? 0.52f : 0.0f);
        }
    }
    for (size_t i = 0; i < count; ++i) div_bd_gr2_free_mesh(&skinned[i]);
    return status;
}

const char *div_bd_hero_anim_for(uint8_t anim_state, bool is_female, uint8_t weapon_class)
{
    return div_bd_hero_anim_for_ex(anim_state, is_female, weapon_class, false);
}

const char *div_bd_hero_anim_for_ex(uint8_t anim_state, bool is_female, uint8_t weapon_class, bool running)
{
    if (anim_state == 1) {
        if (running) return is_female ? "Artwork/Hero/RUN_Female.gr2" : "Artwork/Hero/RUN_X.gr2";
        return is_female ? "Artwork/Hero/WalkFemale_X.gr2" : "Artwork/Hero/Walk_16.gr2";
    }
    if (anim_state == 3) return "Artwork/Hero/DIE_X.gr2";
    if (anim_state != 2) return is_female ? "Artwork/Hero/Still_Female.gr2" : "Artwork/Hero/Still_X.gr2";
    switch (weapon_class) {
    case 0: return "Artwork/Hero/Wless_Punch_X.gr2";
    case 3: return "Artwork/Hero/SPEAR_fight_X.gr2";
    case 4: return "Artwork/Hero/Bow_Fight.gr2";
    case 5: return "Artwork/Hero/Crossbow_Fight.gr2";
    case 6: return is_female ? "Artwork/Hero/Staff_Fight_Female.gr2" : "Artwork/Hero/staff_fight_X.gr2";
    default: return "Artwork/Hero/1HSfight_X.gr2";
    }
}

div_status_t div_bd_render_real_actor_ex(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride, float foot_x, float foot_y,
    float scale, float yaw_rad, const char *anim_rel_path, float anim_time,
    bool is_dk, bool is_female, uint8_t armor_tier, uint8_t weapon_class,
    uint32_t ring_rgb, bool hd2d)
{
    return div_bd_render_real_actor_gear(data_dir, fb_rgba, fb_w, fb_h, fb_stride,
        foot_x, foot_y, scale, yaw_rad, anim_rel_path, anim_time, is_dk, is_female,
        armor_tier, weapon_class, false, ring_rgb, hd2d);
}

div_status_t div_bd_render_real_actor_gear(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride, float foot_x, float foot_y,
    float scale, float yaw_rad, const char *anim_rel_path, float anim_time,
    bool is_dk, bool is_female, uint8_t armor_tier, uint8_t weapon_class,
    bool has_shield, uint32_t ring_rgb, bool hd2d)
{
    bd_creature_lock();
    bd_real_current = &bd_real_caches[is_dk ? 2 : (is_female ? 1 : 0)];
    div_status_t status = bd_render_real_actor_locked(data_dir, fb_rgba, fb_w, fb_h,
        fb_stride, foot_x, foot_y, scale, yaw_rad,
        anim_rel_path ? anim_rel_path : div_bd_hero_anim_for(0, is_female, weapon_class),
        anim_time, is_dk, is_female, armor_tier, weapon_class, has_shield, ring_rgb, hd2d);
    bd_creature_unlock();
    return status;
}

div_status_t div_bd_render_real_actor(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride, float foot_x, float foot_y,
    float scale, float yaw_rad, const char *anim_rel_path, float anim_time,
    bool is_dk, uint32_t ring_rgb, bool hd2d)
{
    return div_bd_render_real_actor_ex(data_dir, fb_rgba, fb_w, fb_h, fb_stride,
        foot_x, foot_y, scale, yaw_rad, anim_rel_path, anim_time, is_dk, false, 0, 1, ring_rgb, hd2d);
}

div_status_t div_bd_composite_real_characters(const char *data_dir, uint8_t *fb_rgba,
                                              uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                              int32_t cam_ty, bool hd2d)
{
    div_status_t status = div_bd_render_real_actor(data_dir, fb_rgba, fb_w, fb_h, fb_stride,
        fb_w * .50f, fb_h * (cam_ty > 300 ? .56f : .54f), .62f,
        cam_ty > 300 ? .20f : .22f, "Artwork/Hero/Still_X.gr2", 0.0f, false, 0x3048e8u, hd2d);
    if (status == DIV_OK && cam_ty <= 300)
        status = div_bd_render_real_actor(data_dir, fb_rgba, fb_w, fb_h, fb_stride,
            fb_w * .63f, fb_h * .54f, .64f, -.70f, "Artwork/Hero/1HS_fightstillX.gr2",
            0.0f, true, 0xa0a4b0u, hd2d);
    return status;
}

static bool bd_contains(const char *s, const char *needle)
{
    for (; *s; ++s) {
        size_t i = 0;
        while (needle[i] && s[i] && tolower((unsigned char)s[i]) ==
               tolower((unsigned char)needle[i])) ++i;
        if (!needle[i]) return true;
    }
    return !*needle;
}

static bool bd_has_token(const char *hay, const char *needle)
{
    for (const char *p = hay; *p; ++p) {
        if (p != hay && isalpha((unsigned char)p[-1])) continue;
        size_t i = 0;
        while (needle[i] && p[i] && tolower((unsigned char)p[i]) ==
               tolower((unsigned char)needle[i])) ++i;
        if (i && !needle[i] && !isalpha((unsigned char)p[i])) return true;
    }
    return false;
}

static bool bd_equal(const char *a, const char *b)
{
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
    return !*a && !*b;
}

static bool bd_quoted(const char *line, const char *prefix, char *out, size_t cap)
{
    size_t n = strlen(prefix);
    if (strncmp(line, prefix, n)) return false;
    const char *p = line + n;
    while (isspace((unsigned char)*p)) ++p;
    if (*p++ != '"') return false;
    const char *end = strchr(p, '"');
    if (!end || (size_t)(end - p) >= cap) return false;
    memcpy(out, p, (size_t)(end - p)); out[end - p] = 0;
    return true;
}

static bool bd_directive(const char *line, const char *keyword)
{
    size_t n = strlen(keyword);
    return !strncmp(line, keyword, n) && (!line[n] || isspace((unsigned char)line[n]));
}

div_status_t div_bd_classlist_parse(const char *text, size_t len, div_bd_classlist_t *out_list)
{
    if (!out_list) return DIV_ERR_INVALID;
    memset(out_list, 0, sizeof *out_list);
    if (!text) return DIV_ERR_INVALID;
    div_status_t status = DIV_ERR_INVALID;
    div_bd_class_entry_t *entry = NULL;
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n' && text[pos] != '\r') ++pos;
        size_t n = pos - start;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
        if (n >= 1024 || memchr(text + start, 0, n)) { status = DIV_ERR_BOUNDS; goto fail; }
        char line[1024]; memcpy(line, text + start, n); line[n] = 0;
        char *p = line; while (isspace((unsigned char)*p)) ++p;
        char value[1024];
        if (bd_directive(p, "new class")) {
            if (!bd_quoted(p, "new class", value, sizeof value) || !*value) goto fail;
            if (entry != NULL) goto fail;
            if (out_list->count == DIV_BD_MAX_CLASSES || strlen(value) >= sizeof out_list->entries[0].class_name)
                { status = DIV_ERR_BOUNDS; goto fail; }
            entry = &out_list->entries[out_list->count++];
            memcpy(entry->class_name, value, strlen(value) + 1);
        } else if (bd_directive(p, "composition class")) { if (!entry) goto fail;
            if (!bd_quoted(p, "composition class", value, sizeof value) || !*value) goto fail;
            if (strlen(value) >= sizeof entry->creature_dir) { status = DIV_ERR_BOUNDS; goto fail; }
            memcpy(entry->creature_dir, value, strlen(value) + 1);
        } else if (bd_directive(p, "composition name")) { if (!entry) goto fail;
            if (!bd_quoted(p, "composition name", value, sizeof value)) goto fail;
            if (strlen(value) >= sizeof entry->comp_name) { status = DIV_ERR_BOUNDS; goto fail; }
            memcpy(entry->comp_name, value, strlen(value) + 1);
        } else if (bd_directive(p, "set tactics")) { if (!entry) goto fail;
            if (!bd_quoted(p, "set tactics", value, sizeof value)) goto fail;
            if (strlen(value) >= sizeof entry->tactics) { status = DIV_ERR_BOUNDS; goto fail; }
            memcpy(entry->tactics, value, strlen(value) + 1);
        } else if (bd_directive(p, "set alignment")) { if (!entry) goto fail;
            if (!bd_quoted(p, "set alignment", value, sizeof value)) goto fail;
            entry->is_hostile = bd_contains(value, "enemy") || bd_contains(value, "monster") ||
                bd_contains(value, "demon") || bd_contains(value, "undead") || bd_contains(value, "imp");
        } else if (bd_directive(p, "set walk speed")) { if (!entry) goto fail;
            char *end; p += 14; while (isspace((unsigned char)*p)) ++p;
            if (*p == '-' || *p == '+') goto fail;
            errno = 0; unsigned long long v = strtoull(p, &end, 10);
            if (end == p || errno == ERANGE || v > UINT32_MAX || end[strspn(end, " \t\v\f\r\n")]) goto fail;
            entry->walk_speed = (uint32_t)v;
        } else if (!strncmp(p, "end class", 9) && (!p[9] || isspace((unsigned char)p[9]))) { if (!entry) goto fail; entry = NULL; }
    }
    if (entry != NULL) { memset(out_list, 0, sizeof *out_list); return DIV_ERR_INVALID; }
    return DIV_OK;
fail:
    memset(out_list, 0, sizeof *out_list);
    return status;
}

const div_bd_class_entry_t *div_bd_classlist_find(const div_bd_classlist_t *list, const char *class_name)
{
    if (!list || !class_name) return NULL;
    for (uint32_t i = 0; i < list->count && i < DIV_BD_MAX_CLASSES; ++i)
        if (bd_equal(list->entries[i].class_name, class_name)) return &list->entries[i];
    return NULL;
}

div_status_t div_bd_classlist_load(const char *data_dir, div_bd_classlist_t *out_list)
{
    if (out_list) memset(out_list, 0, sizeof *out_list);
    if (!data_dir || !out_list) return DIV_ERR_INVALID;
    static const char *paths[] = {"classlist.txt", "Data/classlist.txt", "Static/classlist.txt", "Common/classlist.txt"};
    char path[BD_PATH_CAP]; FILE *f = NULL;
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i)
        if (bd_real_path(path, data_dir, paths[i]) && (f = fopen(path, "rb"))) break;
    if (!f) return DIV_ERR_INVALID;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return DIV_ERR_INVALID; }
    long size = ftell(f);
    if (size < 0) { fclose(f); return DIV_ERR_INVALID; }
    if (fseek(f, 0, SEEK_SET) || (uintmax_t)size > SIZE_MAX - 1) { fclose(f); return DIV_ERR_BOUNDS; }
    char *buf = malloc((size_t)size + 1);
    if (!buf) { fclose(f); return DIV_ERR_INTERNAL; }
    size_t got = fread(buf, 1, (size_t)size, f);
    bool ok = got == (size_t)size && !ferror(f);
    fclose(f);
    div_status_t status = ok ? div_bd_classlist_parse(buf, got, out_list) : DIV_ERR_INVALID;
    free(buf); return status;
}

typedef struct {
    bool used;
    bool is_fallback;
    time_t fallback_retry_at;
    char data_dir[BD_PATH_CAP], creature_dir[BD_PATH_CAP];
    uint64_t age;
    div_bd_mesh_t meshes[8];
    div_bd_texture_t textures[8];
    div_bd_gr2_skeleton_t skel;
    div_bd_gr2_anim_t anims[4];
    uint32_t count;
    float auto_scale;
} bd_creature_cache_t;
static bd_creature_cache_t bd_creatures[DIV_BD_MAX_CREATURE_CACHE];
static uint64_t bd_creature_clock;


static void bd_creature_clear(bd_creature_cache_t *c)
{
    for (size_t i = 0; i < 8; ++i) { div_bd_gr2_free_mesh(&c->meshes[i]); div_bd_texture_free(&c->textures[i]); }
    for (size_t i = 0; i < 4; ++i) div_bd_gr2_free_anim(&c->anims[i]);
    div_bd_gr2_free_skeleton(&c->skel); memset(c, 0, sizeof *c);
}
static void bd_creature_cleanup(void)
{
    bd_creature_lock();
    for (size_t i = 0; i < DIV_BD_MAX_CREATURE_CACHE; ++i) bd_creature_clear(&bd_creatures[i]);
    bd_creature_unlock();
}

/* Deterministic tie-breaking keeps asset selection independent of directory order. */
typedef struct {
    char (*meshes)[BD_PATH_CAP], (*tex_paths)[BD_PATH_CAP], (*anim[4])[BD_PATH_CAP];
    size_t anim_count[4], anim_cap[4];
    int *mesh_ranks;
    size_t mesh_count, mesh_cap, tex_count, tex_cap;
} bd_files_t;
static bool bd_grow_paths(char (**arr)[BD_PATH_CAP], size_t *cap, size_t count)
{
    if (count < *cap) return true;
    if (*cap > SIZE_MAX / 2 / sizeof **arr) return false;
    size_t new_cap = *cap ? *cap * 2 : 8;
    char (*paths)[BD_PATH_CAP] = realloc(*arr, new_cap * sizeof *paths);
    if (!paths) return false;
    *arr = paths;
    *cap = new_cap;
    return true;
}
static void bd_pick(bd_files_t *f, size_t slot, const char *name)
{
    size_t pos = 0;
    while (pos < f->anim_count[slot] && strcmp(f->anim[slot][pos], name) < 0) ++pos;
    if (bd_grow_paths(&f->anim[slot], &f->anim_cap[slot], f->anim_count[slot])) {
        size_t end = f->anim_count[slot]++;
        for (size_t j = end; j > pos; --j) memcpy(f->anim[slot][j], f->anim[slot][j - 1], BD_PATH_CAP);
        snprintf(f->anim[slot][pos], BD_PATH_CAP, "%s", name);
    }
}
static void bd_consider(bd_files_t *f, const char *name, bool textures, bool woman)
{
    size_t n = strlen(name);
    if (n < 4 || !bd_equal(name + n - 4, ".gr2") || n >= BD_PATH_CAP) return;
    if (textures || bd_contains(name, "texture")) {
        size_t pos = 0;
        while (pos < f->tex_count && strcmp(f->tex_paths[pos], name) < 0) ++pos;
        if (bd_grow_paths(&f->tex_paths, &f->tex_cap, f->tex_count)) {
            size_t end = f->tex_count++;
            for (size_t j = end; j > pos; --j) memcpy(f->tex_paths[j], f->tex_paths[j - 1], BD_PATH_CAP);
            snprintf(f->tex_paths[pos], BD_PATH_CAP, "%s", name);
        }
        return;
    }
    if (bd_has_token(name, "ref")) return;
    if (!woman && bd_contains(name, "woman")) return;
    bool is_mesh = bd_contains(name, "mesh");
    bool is_anim = bd_has_token(name, "still") || bd_has_token(name, "walk") || bd_has_token(name, "run") ||
        bd_has_token(name, "attack") || bd_has_token(name, "fight") || bd_has_token(name, "die") ||
        bd_has_token(name, "hit") || bd_has_token(name, "block") || bd_has_token(name, "magic") ||
        bd_has_token(name, "shoot") || bd_has_token(name, "special") || bd_has_token(name, "anim");
    if (is_mesh || !is_anim) {
        int base = bd_has_token(name, "armed_mesh") ? 4 : bd_has_token(name, "armed") ? 3 : is_mesh ? 2 : 1;
        int rank = is_anim ? base : base + 4;
        {
            size_t pos = 0;
            while (pos < f->mesh_count && (f->mesh_ranks[pos] > rank ||
                   (f->mesh_ranks[pos] == rank && strcmp(f->meshes[pos], name) < 0))) ++pos;
            if (f->mesh_count == f->mesh_cap) {
                if (f->mesh_cap > SIZE_MAX / 2 / sizeof *f->meshes) return;
                size_t cap = f->mesh_cap ? f->mesh_cap * 2 : 8;
                char (*meshes)[BD_PATH_CAP] = realloc(f->meshes, cap * sizeof *meshes);
                if (!meshes) return;
                f->meshes = meshes;
                int *ranks = realloc(f->mesh_ranks, cap * sizeof *ranks);
                if (!ranks) return;
                f->mesh_ranks = ranks;
                f->mesh_cap = cap;
            }
            {
                size_t end = f->mesh_count++;
                for (size_t j = end; j > pos; --j) {
                    memcpy(f->meshes[j], f->meshes[j - 1], BD_PATH_CAP);
                    f->mesh_ranks[j] = f->mesh_ranks[j - 1];
                }
                snprintf(f->meshes[pos], BD_PATH_CAP, "%s", name);
                f->mesh_ranks[pos] = rank;
            }
        }
    }
    if (!is_mesh && bd_has_token(name, "still")) bd_pick(f, 0, name);
    if (!is_mesh && (bd_has_token(name, "walk") || bd_has_token(name, "run"))) bd_pick(f, 1, name);
    if (!is_mesh && (bd_has_token(name, "attack") || bd_has_token(name, "fight"))) bd_pick(f, 2, name);
    if (!is_mesh && bd_has_token(name, "die")) bd_pick(f, 3, name);
}
static bool bd_join(char out[BD_PATH_CAP], const char *dir, const char *name);
static void bd_scan(const char *dir, bd_files_t *files, bool textures, bool woman)
{
#ifndef _WIN32
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e; while ((e = readdir(d))) {
        char full[BD_PATH_CAP];
        struct stat st;
        if (!bd_join(full, dir, e->d_name) || stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        bd_consider(files, e->d_name, textures, woman);
    }
    closedir(d);
#else
    char pattern[BD_PATH_CAP];
    int n = snprintf(pattern, sizeof pattern, "%s/*", dir);
    if (n < 0 || (size_t)n >= sizeof pattern) return;
    WIN32_FIND_DATAA data; HANDLE h = FindFirstFileA(pattern, &data);
    if (h == INVALID_HANDLE_VALUE) return;
    do { if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) bd_consider(files, data.cFileName, textures, woman); } while (FindNextFileA(h, &data));
    FindClose(h);
#endif
}
static bool bd_join(char out[BD_PATH_CAP], const char *dir, const char *name)
{
    int n = snprintf(out, BD_PATH_CAP, "%s/%s", dir, name);
    return n >= 0 && n < BD_PATH_CAP;
}

enum { BD_DAT_SIZE_CAP = 2 * 1024 * 1024 };
typedef struct {
    char mesh_name[64], group_name[64];
} bd_dat_mesh_map_t;
typedef struct {
    char group_name[64], tex_name[128], file_path[BD_PATH_CAP];
} bd_dat_tex_map_t;
typedef struct {
    size_t raw_j;
    char path[BD_PATH_CAP];
} bd_dat_path_t;

static uint32_t bd_fnv1a(const char *s)
{
    uint32_t hash = UINT32_C(2166136261);
    while (*s) { hash ^= (unsigned char)*s++; hash *= UINT32_C(16777619); }
    return hash;
}

enum { BD_PACK_CACHE_MAX_OPEN = 32 };
typedef struct {
    char *path;
    div_bd_gr2_tex_pack_t *pack;
    bool failed;
    uint64_t last_use;
} bd_pack_cache_entry_t;
typedef struct {
    bd_pack_cache_entry_t *entries;
    size_t count, cap, open_count;
    uint64_t clock;
} bd_pack_cache_t;

static bd_pack_cache_entry_t *bd_pack_cache_slot(bd_pack_cache_entry_t *entries,
                                                size_t cap, const char *path)
{
    size_t slot = (size_t)bd_fnv1a(path) & (cap - 1u);
    while (entries[slot].path && strcmp(entries[slot].path, path))
        slot = (slot + 1u) & (cap - 1u);
    return &entries[slot];
}

static bool bd_pack_cache_grow(bd_pack_cache_t *cache)
{
    if (cache->cap > SIZE_MAX / 2u) return false;
    size_t cap = cache->cap ? cache->cap * 2u : 8u;
    if (cap > SIZE_MAX / sizeof *cache->entries) return false;
    bd_pack_cache_entry_t *entries = calloc(cap, sizeof *entries);
    if (!entries) return false;
    for (size_t i = 0; i < cache->cap; ++i) {
        bd_pack_cache_entry_t *entry = &cache->entries[i];
        if (entry->path) *bd_pack_cache_slot(entries, cap, entry->path) = *entry;
    }
    free(cache->entries);
    cache->entries = entries;
    cache->cap = cap;
    return true;
}

static div_bd_gr2_tex_pack_t *bd_pack_cache_get(bd_pack_cache_t *cache, const char *path)
{
    if (!cache->cap && !bd_pack_cache_grow(cache)) return NULL;
    bd_pack_cache_entry_t *entry = bd_pack_cache_slot(cache->entries, cache->cap, path);
    if (!entry->path) {
        if (cache->count == cache->cap / 2u) {
            if (!bd_pack_cache_grow(cache)) return NULL;
            entry = bd_pack_cache_slot(cache->entries, cache->cap, path);
        }
        size_t len = strlen(path) + 1u;
        entry->path = malloc(len);
        if (!entry->path) return NULL;
        memcpy(entry->path, path, len);
        ++cache->count;
    }
    if (entry->failed) return NULL;
    if (!entry->pack) {
        if (cache->open_count == BD_PACK_CACHE_MAX_OPEN) {
            bd_pack_cache_entry_t *oldest = NULL;
            for (size_t i = 0; i < cache->cap; ++i) {
                bd_pack_cache_entry_t *live = &cache->entries[i];
                if (live->pack && (!oldest || live->last_use < oldest->last_use))
                    oldest = live;
            }
            if (oldest) {
                div_bd_gr2_tex_pack_close(oldest->pack);
                oldest->pack = NULL;
                --cache->open_count;
            }
        }
        div_status_t st = div_bd_gr2_tex_pack_open(path, &entry->pack);
        if (st != DIV_OK) {
            entry->pack = NULL;
            entry->failed = (st != DIV_ERR_INTERNAL);
            return NULL;
        }
        ++cache->open_count;
    }
    entry->last_use = ++cache->clock;
    return entry->pack;
}

static void bd_pack_cache_free(bd_pack_cache_t *cache)
{
    for (size_t i = 0; i < cache->cap; ++i) {
        div_bd_gr2_tex_pack_close(cache->entries[i].pack);
        free(cache->entries[i].path);
    }
    free(cache->entries);
    *cache = (bd_pack_cache_t){0};
}

typedef struct {
    bd_dat_mesh_map_t *meshes;
    bd_dat_tex_map_t *textures;
    size_t mesh_count, mesh_cap, tex_count, tex_cap;
} bd_dat_manifest_t;
typedef struct {
    enum { BD_DAT_NO_LIST, BD_DAT_MESH_LIST, BD_DAT_TEX_LIST } list;
    char group_name[64], tex_name[128];
} bd_dat_state_t;

static void bd_dat_free(bd_dat_manifest_t *m)
{
    if (!m) return;
    free(m->meshes); free(m->textures); free(m);
}

static void *bd_dat_grow(void *items, size_t *cap, size_t item_size)
{
    size_t next = *cap ? *cap : 8u;
    if (*cap) {
        if (*cap > SIZE_MAX / 2u) return NULL;
        next = *cap * 2u;
    }
    if (next > SIZE_MAX / item_size) return NULL;
    void *grown = realloc(items, next * item_size);
    if (!grown) return NULL;
    *cap = next; return grown;
}


static char *bd_dat_word(char **rest)
{
    char *word = *rest;
    while (isspace((unsigned char)*word)) ++word;
    char *end = word;
    while (*end && !isspace((unsigned char)*end)) ++end;
    if (*end) *end++ = '\0';
    *rest = end;
    return word;
}

static bool bd_dat_parse_line(bd_dat_manifest_t *manifest, bd_dat_state_t *state, char *line)
{
    const char *keyword = bd_dat_word(&line);
    bool begin = bd_equal(keyword, "Begin");
    if (begin || bd_equal(keyword, "End")) {
        const char *scope = bd_dat_word(&line);
        if (bd_equal(scope, "MeshGroupList")) {
            *state = (bd_dat_state_t){.list = begin ? BD_DAT_MESH_LIST : BD_DAT_NO_LIST};
        } else if (bd_equal(scope, "TextureGroupList")) {
            *state = (bd_dat_state_t){.list = begin ? BD_DAT_TEX_LIST : BD_DAT_NO_LIST};
        } else if ((state->list == BD_DAT_MESH_LIST && bd_equal(scope, "MeshGroup")) ||
                   (state->list == BD_DAT_TEX_LIST && bd_equal(scope, "TextureGroup"))) {
            state->group_name[0] = state->tex_name[0] = '\0';
            if (begin) (void)bd_quoted(line, "", state->group_name, sizeof state->group_name);
        }
        return true;
    }

    if (!state->group_name[0]) return true;
    if (state->list == BD_DAT_MESH_LIST && bd_equal(keyword, "MeshName")) {
        if (manifest->mesh_count == manifest->mesh_cap) {
            void *grown = bd_dat_grow(manifest->meshes, &manifest->mesh_cap, sizeof *manifest->meshes);
            if (!grown) return false;
            manifest->meshes = grown;
        }
        bd_dat_mesh_map_t *entry = &manifest->meshes[manifest->mesh_count];
        if (bd_quoted(line, "", entry->mesh_name, sizeof entry->mesh_name) && entry->mesh_name[0]) {
            strcpy(entry->group_name, state->group_name);
            ++manifest->mesh_count;
        }
    } else if (state->list == BD_DAT_TEX_LIST) {
        if (bd_equal(keyword, "TextureName")) {
            state->tex_name[0] = '\0';
            (void)bd_quoted(line, "", state->tex_name, sizeof state->tex_name);
        } else if (bd_equal(keyword, "FilePath") && state->tex_name[0]) {
            if (manifest->tex_count == manifest->tex_cap) {
                void *grown = bd_dat_grow(manifest->textures, &manifest->tex_cap, sizeof *manifest->textures);
                if (!grown) return false;
                manifest->textures = grown;
            }
            bd_dat_tex_map_t *entry = &manifest->textures[manifest->tex_count];
            if (bd_quoted(line, "", entry->file_path, sizeof entry->file_path) && entry->file_path[0]) {
                for (char *p = entry->file_path; *p; ++p)
                    if (*p == '\\') *p = '/';
                strcpy(entry->group_name, state->group_name);
                strcpy(entry->tex_name, state->tex_name);
                ++manifest->tex_count;
            }
            state->tex_name[0] = '\0';
        }
    }
    return true;
}

static bd_dat_manifest_t *bd_dat_load(const char *data_dir, const char *creature_dir)
{
    char rel[BD_PATH_CAP], path[BD_PATH_CAP];
    int n = snprintf(rel, sizeof rel, "Artwork/%s.dat", creature_dir);
    if (n < 0 || (size_t)n >= sizeof rel || !bd_real_path(path, data_dir, rel)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    bd_dat_manifest_t *manifest = calloc(1, sizeof *manifest);
    if (!manifest) { fclose(f); return NULL; }
    bd_dat_state_t state = {0};
    char line[BD_PATH_CAP + 64];
    size_t total = 0, len = 0;
    bool skip = false;
    int ch;
    while ((ch = fgetc(f)) != EOF && ++total <= BD_DAT_SIZE_CAP) {
        if (ch == '\r' || ch == '\n') {
            if (len && !skip) {
                line[len] = '\0';
                if (!bd_dat_parse_line(manifest, &state, line)) { fclose(f); bd_dat_free(manifest); return NULL; }
            }
            if (skip) state.tex_name[0] = '\0';
            len = 0;
            skip = false;
        } else if (!skip) {
            if (!ch || len == sizeof line - 1) skip = true;
            else line[len++] = (char)ch;
        }
    }
    bool ok = total <= BD_DAT_SIZE_CAP && !ferror(f);
    fclose(f);
    if (!ok) { bd_dat_free(manifest); return NULL; }
    if (skip) state.tex_name[0] = '\0';
    if (len && !skip) {
        line[len] = '\0';
        if (!bd_dat_parse_line(manifest, &state, line)) { bd_dat_free(manifest); return NULL; }
    }
    return manifest;
}

static const char *bd_dat_find_group(const bd_dat_manifest_t *manifest, const char *mesh_name)
{
    if (!manifest || !*mesh_name) return NULL;
    for (size_t i = 0; i < manifest->mesh_count; ++i)
        if (bd_equal(manifest->meshes[i].mesh_name, mesh_name))
            return manifest->meshes[i].group_name;
    return NULL;
}

static void bd_load_mesh_texture_fallback(bd_pack_cache_t *cache, const bd_files_t *files,
                                          const char *mesh_path,
                                          const div_bd_mesh_t *mesh, uint32_t mesh_slot,
                                          uint32_t idx, div_bd_texture_t *dst)
{
    const char *mesh_name = mesh->name;
    for (unsigned pass = 0; *mesh_name && pass < 2 && !dst->rgba; ++pass) {
        for (size_t i = 0; i < files->tex_count && !dst->rgba; ++i) {
            const char *base = files->tex_paths[i];
            for (const char *p = base; *p; ++p)
                if (*p == '/' || *p == '\\') base = p + 1;
            char stem[BD_PATH_CAP];
            snprintf(stem, sizeof stem, "%s", base);
            size_t len = strlen(stem);
            if (len >= 4 && stem[len - 4] == '.' &&
                tolower((unsigned char)stem[len - 3]) == 'g' &&
                tolower((unsigned char)stem[len - 2]) == 'r' &&
                stem[len - 1] == '2') stem[len - 4] = '\0';
            if (*stem && (pass == 0 ? bd_equal(stem, mesh_name) :
                (bd_contains(mesh_name, stem) || bd_contains(stem, mesh_name)))) {
                div_bd_gr2_tex_pack_t *pack = bd_pack_cache_get(cache, files->tex_paths[i]);
                if (!pack) continue;
                (void)div_bd_gr2_tex_pack_load_index(pack, idx, dst);
                if (!dst->rgba && idx) (void)div_bd_gr2_tex_pack_load_index(pack, 0, dst);
            }
        }
    }
    if (!dst->rgba && mesh_path && *mesh_path)
        (void)div_bd_gr2_tex_pack_load_index(bd_pack_cache_get(cache, mesh_path), idx, dst);
    for (size_t i = 0; i < files->tex_count && !dst->rgba; ++i)
        (void)div_bd_gr2_tex_pack_load_index(bd_pack_cache_get(cache, files->tex_paths[i]), idx, dst);
    if (!dst->rgba && files->tex_count > 1 && mesh_slot < files->tex_count)
        (void)div_bd_gr2_tex_pack_load_index(bd_pack_cache_get(cache, files->tex_paths[mesh_slot]), 0, dst);
    if (!dst->rgba) {
        for (size_t i = 0; i < files->tex_count && !dst->rgba; ++i)
            (void)div_bd_gr2_tex_pack_load_index(bd_pack_cache_get(cache, files->tex_paths[i]), 0, dst);
        if (!dst->rgba && mesh_path && *mesh_path)
            (void)div_bd_gr2_tex_pack_load_index(bd_pack_cache_get(cache, mesh_path), 0, dst);
    }
}
static void bd_match_material_textures(bd_pack_cache_t *cache, bd_creature_cache_t *c,
                                       const bd_files_t *candidates, const char *path,
                                       const div_bd_mesh_material_t *mats, bool explicit_file)
{
    size_t i = 0;
    while (i < candidates->tex_count && strcmp(candidates->tex_paths[i], path)) ++i;
    size_t path_count = candidates->tex_count + (i == candidates->tex_count);
    for (uint32_t k = 0; k < c->count; ++k) {
        const char *name = explicit_file ? mats[k].texture_from_file : mats[k].material_name;
        if (!name || !*name) continue;
        if (!explicit_file && (c->textures[k].rgba ||
            (mats[k].texture_from_file && bd_equal(name, mats[k].texture_from_file)))) continue;
        uint32_t best_rank = UINT32_MAX;
        for (size_t i = 0; i < path_count && best_rank; ++i) {
            const char *candidate = i < candidates->tex_count ? candidates->tex_paths[i] : path;
            div_bd_gr2_tex_pack_t *pack = bd_pack_cache_get(cache, candidate);
            if (!pack) continue;
            div_bd_texture_t cand;
            uint32_t rank;
            if (div_bd_gr2_tex_pack_match(pack, &name, 1u, best_rank, &rank, &cand) == DIV_OK) {
                div_bd_texture_free(&c->textures[k]);
                c->textures[k] = cand;
                best_rank = rank;
            }
        }
    }
}

static void bd_match_dat_textures(bd_pack_cache_t *cache, bd_creature_cache_t *c,
                                  const bd_dat_manifest_t *manifest, const char *data_dir)
{
    /* Groups contain multiple skin variants; unresolved meshes (e.g. "grey")
       receive the first exact match, or basename match, in manifest order. */
    if (!manifest || !manifest->tex_count || !c->count) return;
    const char *groups[8] = {0};
    uint32_t dat_best_base[8] = {2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u};
    uint32_t remaining = 0;
    for (uint32_t k = 0; k < c->count; ++k) {
        if (c->textures[k].rgba) {
            dat_best_base[k] = 0u;
        } else {
            groups[k] = bd_dat_find_group(manifest, c->meshes[k].name);
            ++remaining;
        }
    }
    if (!remaining) return;

    size_t tex_count = manifest->tex_count, rel_count = 0;
    if (tex_count > SIZE_MAX / sizeof(size_t)) return;
    size_t *rel = malloc(tex_count * sizeof *rel);
    if (!rel) return;
    for (size_t j = 0; j < tex_count; ++j) {
        for (uint32_t k = 0; k < c->count; ++k) {
            if (groups[k] && bd_equal(groups[k], manifest->textures[j].group_name)) {
                rel[rel_count++] = j;
                break;
            }
        }
    }

    size_t cap = 1;
    if (!rel_count || rel_count > SIZE_MAX / 2u || rel_count > SIZE_MAX / sizeof(bd_dat_path_t)) {
        free(rel);
        return;
    }
    size_t needed = rel_count * 2u;
    while (cap < needed && cap <= SIZE_MAX / 2u) cap *= 2u;
    if (cap < needed || cap > SIZE_MAX / sizeof(size_t)) {
        free(rel);
        return;
    }
    size_t *raw_slots = malloc(cap * sizeof *raw_slots);
    bd_dat_path_t *paths = malloc(rel_count * sizeof *paths);
    if (raw_slots && paths) {
        size_t raw_count = 0;
        for (size_t i = 0; i < cap; ++i) raw_slots[i] = SIZE_MAX;
        for (size_t i = 0; i < rel_count && remaining; ++i) {
            size_t j = rel[i];
            const bd_dat_tex_map_t *entry = &manifest->textures[j];
            const char *raw = entry->file_path;
            size_t slot = (size_t)bd_fnv1a(raw) & (cap - 1u);
            while (raw_slots[slot] != SIZE_MAX &&
                   strcmp(raw, manifest->textures[paths[raw_slots[slot]].raw_j].file_path))
                slot = (slot + 1u) & (cap - 1u);
            if (raw_slots[slot] == SIZE_MAX) {
                raw_slots[slot] = raw_count;
                paths[raw_count].raw_j = j;
                if (!*raw || !bd_real_path(paths[raw_count].path, data_dir, raw))
                    paths[raw_count].path[0] = '\0';
                ++raw_count;
            }
            const char *resolved = paths[raw_slots[slot]].path;
            if (!resolved[0]) continue;

            div_bd_gr2_tex_pack_t *pack = NULL;
            for (uint32_t k = 0; k < c->count; ++k) {
                if (!dat_best_base[k] || !groups[k] || !bd_equal(groups[k], entry->group_name)) continue;
                if (!pack) pack = bd_pack_cache_get(cache, resolved);
                if (!pack) break;
                const char *tn = entry->tex_name;
                uint32_t rank;
                div_bd_texture_t cand;
                if (div_bd_gr2_tex_pack_match(pack, &tn, 1u, dat_best_base[k] == 1u ? 1u : 2u,
                                              &rank, &cand) == DIV_OK) {
                    div_bd_texture_free(&c->textures[k]);
                    c->textures[k] = cand;
                    dat_best_base[k] = rank & 1u;
                    if (!dat_best_base[k]) --remaining;
                }
            }
        }
    }
    free(paths);
    free(raw_slots);
    free(rel);
}

static div_status_t bd_creature_load(bd_creature_cache_t *c, const char *data_dir, const char *creature_dir)
{
    char rel[BD_PATH_CAP], folder[BD_PATH_CAP], path[BD_PATH_CAP], texdir[BD_PATH_CAP];
    int n = snprintf(rel, sizeof rel, "Artwork/%s", creature_dir);
    bd_files_t files = {0}; bool have_folder = n >= 0 && (size_t)n < sizeof rel && bd_real_path(folder, data_dir, rel);
    if (have_folder) {
        bd_dat_manifest_t *manifest = bd_dat_load(data_dir, creature_dir);
        bd_scan(folder, &files, false, bd_contains(creature_dir, "woman"));
        bd_files_t textures = {0};
        n = snprintf(rel, sizeof rel, "Artwork/%s/Textures", creature_dir);
        if (n >= 0 && (size_t)n < sizeof rel && bd_real_path(texdir, data_dir, rel)) {
            bd_scan(texdir, &textures, true, false);
        } else texdir[0] = 0;
        bd_files_t candidates = {0};
        for (size_t i = 0; i < textures.tex_count; ++i) {
            if (!bd_grow_paths(&candidates.tex_paths, &candidates.tex_cap, candidates.tex_count)) break;
            if (bd_join(candidates.tex_paths[candidates.tex_count], texdir, textures.tex_paths[i])) ++candidates.tex_count;
        }
        for (size_t i = 0; i < files.tex_count; ++i) {
            if (!bd_grow_paths(&candidates.tex_paths, &candidates.tex_cap, candidates.tex_count)) break;
            if (bd_join(candidates.tex_paths[candidates.tex_count], folder, files.tex_paths[i])) ++candidates.tex_count;
        }
        free(textures.tex_paths);
        for (unsigned pass = 0; pass < 3 && !c->count; ++pass) {
            for (size_t candidate = 0; candidate < files.mesh_count && !c->count; ++candidate) {
                if (!bd_join(path, folder, files.meshes[candidate])) continue;
                uint32_t ordinals[8];
                (void)div_bd_gr2_load_mesh_batch_file(path, c->meshes, ordinals, 8, &c->count, pass == 0, pass < 2);
                if (pass == 0 && c->count > 0 && c->count < 8) {
                    div_bd_mesh_t extra[8] = {0};
                    uint32_t extra_ords[8], extra_cnt = 0;
                    (void)div_bd_gr2_load_mesh_batch_file(path, extra, extra_ords, 8, &extra_cnt, false, true);
                    for (uint32_t k = 0; k < extra_cnt; ++k) {
                        if (c->count == 8) {
                            for (; k < extra_cnt; ++k) div_bd_gr2_free_mesh(&extra[k]);
                            break;
                        }
                        bool duplicate = false;
                        for (uint32_t j = 0; j < c->count; ++j)
                            if (ordinals[j] == extra_ords[k]) { duplicate = true; break; }
                        if (duplicate) {
                            div_bd_gr2_free_mesh(&extra[k]);
                        } else {
                            ordinals[c->count] = extra_ords[k];
                            c->meshes[c->count++] = extra[k];
                        }
                    }
                }
                div_bd_mesh_material_t mats[8] = {0};
                (void)div_bd_gr2_load_mesh_materials_file(path, ordinals, c->count, mats);
                bd_pack_cache_t cache = {0};
                bd_match_material_textures(&cache, c, &candidates, path, mats, true);
                bd_match_material_textures(&cache, c, &candidates, path, mats, false);
                bd_match_dat_textures(&cache, c, manifest, data_dir);
                for (uint32_t k = 0; k < c->count; ++k) {
                    if (!c->textures[k].rgba)
                        bd_load_mesh_texture_fallback(&cache, &candidates, path, &c->meshes[k],
                                                      k, ordinals[k], &c->textures[k]);
                    div_bd_mesh_material_free(&mats[k]);
                }
                bd_pack_cache_free(&cache);
                (void)div_bd_gr2_load_skeleton_file(path, &c->skel);
                if (!c->count) div_bd_gr2_free_skeleton(&c->skel);
            }
        }
        if (c->skel.bone_count) {
            for (size_t i = 0; i < 4; ++i)
                for (size_t j = 0; j < files.anim_count[i]; ++j)
                    if (bd_join(path, folder, files.anim[i][j]) &&
                        div_bd_gr2_load_anim_file(path, &c->anims[i]) == DIV_OK) break;
        }
        free(candidates.tex_paths);
        bd_dat_free(manifest);
    }
    free(files.meshes);
    free(files.mesh_ranks);
    free(files.tex_paths);
    for (size_t i = 0; i < 4; ++i) free(files.anim[i]);
    if (!c->count) {
        c->is_fallback = true;
        div_bd_char_archetype_t type = bd_contains(creature_dir, "imp") ? DIV_BD_CHAR_IMP_RAIDER :
            bd_contains(creature_dir, "skel") ? DIV_BD_CHAR_SKELETON_GUARD :
            (bd_contains(creature_dir, "demon") || bd_contains(creature_dir, "gargoyle") || bd_contains(creature_dir, "samuel")) ? DIV_BD_CHAR_BONE_MAGE : DIV_BD_CHAR_PALADIN;
        div_status_t status = div_bd_build_character_mesh(type, &c->meshes[0]);
        if (status != DIV_OK) return status;
        div_bd_mesh_t *mesh = &c->meshes[0];
        float h = fmaxf(mesh->bounds_max.z - mesh->bounds_min.z,
                        fmaxf(mesh->bounds_max.y - mesh->bounds_min.y, 0.1f));
        for (uint32_t i = 0; i < mesh->vertex_count; ++i) {
            float y = mesh->vertices[i].pos.y;
            mesh->vertices[i].pos.y = mesh->vertices[i].pos.z;
            mesh->vertices[i].pos.z = y;
            y = mesh->vertices[i].normal.y;
            mesh->vertices[i].normal.y = mesh->vertices[i].normal.z;
            mesh->vertices[i].normal.z = y;
        }
        for (size_t t = 0; t + 2 < mesh->index_count; t += 3) {
            uint32_t index = mesh->indices[t + 1];
            mesh->indices[t + 1] = mesh->indices[t + 2];
            mesh->indices[t + 2] = index;
        }
        float y = mesh->bounds_min.y;
        mesh->bounds_min.y = mesh->bounds_min.z; mesh->bounds_min.z = y;
        y = mesh->bounds_max.y;
        mesh->bounds_max.y = mesh->bounds_max.z; mesh->bounds_max.z = y;
        mesh->foot_y_min = mesh->bounds_min.z;
        c->count = 1; c->auto_scale = clamp(72.0f / h, 1.0f, 80.0f);
    } else {
        float lo = c->meshes[0].bounds_min.z, hi = c->meshes[0].bounds_max.z;
        for (uint32_t i = 1; i < c->count; ++i) { lo = fminf(lo, c->meshes[i].bounds_min.z); hi = fmaxf(hi, c->meshes[i].bounds_max.z); }
        c->auto_scale = clamp(150.0f / fmaxf(hi - lo, 1.0f), 0.75f, 1.4f);
    }
    return DIV_OK;
}

static bool bd_canon_dir(const char *data_dir, char out[BD_PATH_CAP])
{
#ifdef _WIN32
    return _fullpath(out, data_dir, BD_PATH_CAP) != NULL;
#else
    char *r = realpath(data_dir, NULL);
    if (r) {
        size_t n = strlen(r);
        if (n >= BD_PATH_CAP) { free(r); return false; }
        memcpy(out, r, n + 1);
        free(r);
        return true;
    }
    if (data_dir[0] == '/') {
        size_t n = strlen(data_dir);
        if (n >= BD_PATH_CAP) return false;
        memcpy(out, data_dir, n + 1);
        return true;
    }
    char cwd[BD_PATH_CAP];
    if (!getcwd(cwd, sizeof cwd)) return false;
    int n = snprintf(out, BD_PATH_CAP, "%s/%s", cwd, data_dir);
    return n >= 0 && n < BD_PATH_CAP;
#endif
}

div_status_t div_bd_render_creature_actor(const char *data_dir, uint8_t *fb_rgba,
    uint32_t fb_w, uint32_t fb_h, size_t fb_stride, float foot_x, float foot_y, float scale, float yaw_rad,
    const char *creature_dir, uint8_t anim_state, float anim_time, uint32_t ring_rgb, bool hd2d)
{
    if (!data_dir || !*data_dir || !creature_dir || !*creature_dir || strchr(creature_dir, '/') ||
        strchr(creature_dir, '\\') || strstr(creature_dir, "..") || !fb_rgba || !fb_w || !fb_h ||
        anim_state > 3 || !isfinite(foot_x) || !isfinite(foot_y) || !isfinite(scale) || !(scale > 0.0f) ||
        !isfinite(yaw_rad) || !isfinite(anim_time)) return DIV_ERR_INVALID;
    if (strlen(data_dir) >= BD_PATH_CAP || strlen(creature_dir) >= BD_PATH_CAP ||
        (uint64_t)fb_w * 4 > SIZE_MAX || fb_stride < (size_t)fb_w * 4 ||
        (size_t)fb_h > SIZE_MAX / fb_stride || (size_t)fb_h > SIZE_MAX / fb_w ||
        (size_t)fb_w * fb_h > SIZE_MAX / sizeof(float)) return DIV_ERR_BOUNDS;
    char cache_dir[BD_PATH_CAP];
    if (!bd_canon_dir(data_dir, cache_dir)) return DIV_ERR_BOUNDS;
    static bool registered;
    bd_creature_lock();
    if (!registered) { if (atexit(bd_creature_cleanup)) { bd_creature_unlock(); return DIV_ERR_INTERNAL; } registered = true; }
    bd_creature_cache_t *c = NULL;
    for (size_t i = 0; i < DIV_BD_MAX_CREATURE_CACHE; ++i) {
        bd_creature_cache_t *p = &bd_creatures[i];
        if (p->used && !strcmp(p->data_dir, cache_dir) && !strcmp(p->creature_dir, creature_dir)) {
            if (!p->is_fallback || time(NULL) < p->fallback_retry_at) c = p;
            break;
        }
    }
    if (!c) {
        bd_creature_unlock();
        bd_creature_cache_t *tmp = calloc(1, sizeof *tmp);
        if (!tmp) return DIV_ERR_INTERNAL;
        div_status_t load_status = bd_creature_load(tmp, cache_dir, creature_dir);
        if (load_status != DIV_OK) { bd_creature_clear(tmp); free(tmp); return load_status; }
        if (tmp->is_fallback) tmp->fallback_retry_at = time(NULL) + 5;
        bd_creature_lock();
        bd_creature_cache_t *oldest = &bd_creatures[0];
        for (size_t i = 0; i < DIV_BD_MAX_CREATURE_CACHE; ++i) {
            bd_creature_cache_t *p = &bd_creatures[i];
            if (p->used && !strcmp(p->data_dir, cache_dir) && !strcmp(p->creature_dir, creature_dir)) {
                if (p->is_fallback && !tmp->is_fallback) {
                    bd_creature_clear(p); *p = *tmp;
                    strcpy(p->data_dir, cache_dir); strcpy(p->creature_dir, creature_dir); p->used = true;
                    free(tmp); tmp = NULL; c = p;
                } else if (p->is_fallback && time(NULL) >= p->fallback_retry_at) oldest = p;
                else c = p;
                break;
            }
            if (!p->used || (oldest->used && p->age < oldest->age)) oldest = p;
        }
        if (c && tmp) bd_creature_clear(tmp);
        else if (!c) {
            bd_creature_clear(oldest); *oldest = *tmp; c = oldest;
            strcpy(c->data_dir, cache_dir); strcpy(c->creature_dir, creature_dir); c->used = true;
        }
        free(tmp);
    }
    if (++bd_creature_clock == 0) { for (size_t i = 0; i < DIV_BD_MAX_CREATURE_CACHE; ++i) bd_creatures[i].age = 0; bd_creature_clock = 1; }
    c->age = bd_creature_clock;
    double render_scale = (double)scale * c->auto_scale;
    if (render_scale > FLT_MAX) { bd_creature_unlock(); return DIV_ERR_BOUNDS; }
    div_bd_mesh_t skinned[8] = {0};
    div_bd_gr2_anim_t *anim = &c->anims[anim_state];
    if (!anim->tracks) anim = &c->anims[0];
    if (anim->tracks && c->skel.bone_count && (uint64_t)c->skel.bone_count * sizeof(div_bd_mat4_t) <= SIZE_MAX) {
        size_t bytes = (size_t)c->skel.bone_count * sizeof(div_bd_mat4_t);
        div_bd_mat4_t *world = malloc(bytes), *skin = malloc(bytes);
        if (world && skin && div_bd_gr2_eval_anim(&c->skel, anim, anim_time, world, skin) == DIV_OK)
            for (uint32_t i = 0; i < c->count; ++i) (void)div_bd_gr2_skin_mesh(&c->meshes[i], &c->skel, world, skin, &skinned[i]);
        free(world); free(skin);
    }
    size_t pixels = (size_t)fb_w * fb_h;
    div_status_t status = bd_scratch_prepare(pixels) ? DIV_OK : DIV_ERR_INTERNAL;
    uint8_t *mask = bd_scratch.mask; float *depth = bd_scratch.depth;
    if (status == DIV_OK) {
        div_bd_mesh_blit_t p = {.foot_screen_x=foot_x, .foot_screen_y=foot_y, .scale=(float)render_scale,
            .yaw_rad=yaw_rad, .pitch_rad=.65f, .hd2d=hd2d, .tint_rgba=UINT32_MAX};
        bd_real_ring(fb_rgba, fb_w, fb_h, fb_stride, foot_x, foot_y, ring_rgb);
        for (uint32_t i = 0; i < c->count; ++i) div_bd_blit_mesh_shadow(fb_rgba, fb_w, fb_h, fb_stride, mask, skinned[i].vertices ? &skinned[i] : &c->meshes[i], &p);
        for (uint32_t y = 0; y < fb_h; ++y) for (uint32_t x = 0; x < fb_w; ++x) {
            size_t i = (size_t)y * fb_w + x; depth[i] = -INFINITY;
            if (mask[i]) { uint8_t *dst = fb_rgba + (size_t)y * fb_stride + (size_t)x * 4; for (unsigned k = 0; k < 3; ++k) dst[k] = (uint8_t)(dst[k] * .38f); }
        }
        for (uint32_t i = 0; i < c->count; ++i) div_bd_blit_textured_mesh(fb_rgba, fb_w, fb_h, fb_stride, depth, skinned[i].vertices ? &skinned[i] : &c->meshes[i], c->textures[i].rgba ? &c->textures[i] : (c->textures[0].rgba ? &c->textures[0] : NULL), &p);
    }
    for (size_t i = 0; i < 8; ++i) div_bd_gr2_free_mesh(&skinned[i]);
    bd_creature_unlock(); return status;
}
