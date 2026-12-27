// SPDX-License-Identifier: GPL-3.0-or-later
#include "divinity/render.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#ifdef DIV_HAVE_GL
#if defined(DIV_GL_HAVE_ES2) || ((defined(__arm__) || defined(__aarch64__)) && !defined(DIV_GL_HAVE_DESKTOP))
#include <GLES2/gl2.h>
#else
#include <GL/gl.h>
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_MAX_TEXTURE_IMAGE_UNITS
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872
#endif
#ifndef GL_TEXTURE_BINDING_2D
#define GL_TEXTURE_BINDING_2D 0x8069
#endif
#ifndef GL_MAP_COLOR
#define GL_MAP_COLOR 0x0D10
#endif
#ifndef GL_RED_SCALE
#define GL_RED_SCALE 0x0D14
#endif
#ifndef GL_GREEN_SCALE
#define GL_GREEN_SCALE 0x0D18
#endif
#ifndef GL_BLUE_SCALE
#define GL_BLUE_SCALE 0x0D1A
#endif
#ifndef GL_ALPHA_SCALE
#define GL_ALPHA_SCALE 0x0D1C
#endif
#ifndef GL_RED_BIAS
#define GL_RED_BIAS 0x0D15
#endif
#ifndef GL_GREEN_BIAS
#define GL_GREEN_BIAS 0x0D19
#endif
#ifndef GL_BLUE_BIAS
#define GL_BLUE_BIAS 0x0D1B
#endif
#ifndef GL_ALPHA_BIAS
#define GL_ALPHA_BIAS 0x0D1D
#endif
#ifndef GL_COLOR_TABLE
#define GL_COLOR_TABLE 0x80D0
#endif
#ifndef GL_POST_CONVOLUTION_COLOR_TABLE
#define GL_POST_CONVOLUTION_COLOR_TABLE 0x80D1
#endif
#ifndef GL_POST_COLOR_MATRIX_COLOR_TABLE
#define GL_POST_COLOR_MATRIX_COLOR_TABLE 0x80D2
#endif
#ifndef GL_COLOR_MATRIX
#define GL_COLOR_MATRIX 0x80B1
#endif
#ifndef GL_POST_COLOR_MATRIX_RED_SCALE
#define GL_POST_COLOR_MATRIX_RED_SCALE 0x80B4
#endif
#ifndef GL_POST_COLOR_MATRIX_GREEN_SCALE
#define GL_POST_COLOR_MATRIX_GREEN_SCALE 0x80B5
#endif
#ifndef GL_POST_COLOR_MATRIX_BLUE_SCALE
#define GL_POST_COLOR_MATRIX_BLUE_SCALE 0x80B6
#endif
#ifndef GL_POST_COLOR_MATRIX_ALPHA_SCALE
#define GL_POST_COLOR_MATRIX_ALPHA_SCALE 0x80B7
#endif
#ifndef GL_POST_COLOR_MATRIX_RED_BIAS
#define GL_POST_COLOR_MATRIX_RED_BIAS 0x80B8
#endif
#ifndef GL_POST_COLOR_MATRIX_GREEN_BIAS
#define GL_POST_COLOR_MATRIX_GREEN_BIAS 0x80B9
#endif
#ifndef GL_POST_COLOR_MATRIX_BLUE_BIAS
#define GL_POST_COLOR_MATRIX_BLUE_BIAS 0x80BA
#endif
#ifndef GL_POST_COLOR_MATRIX_ALPHA_BIAS
#define GL_POST_COLOR_MATRIX_ALPHA_BIAS 0x80BB
#endif
#ifndef GL_CONVOLUTION_1D
#define GL_CONVOLUTION_1D 0x8010
#endif
#ifndef GL_CONVOLUTION_2D
#define GL_CONVOLUTION_2D 0x8011
#endif
#ifndef GL_SEPARABLE_2D
#define GL_SEPARABLE_2D 0x8012
#endif
#ifndef GL_HISTOGRAM
#define GL_HISTOGRAM 0x8024
#endif
#ifndef GL_MINMAX
#define GL_MINMAX 0x802E
#endif
#ifndef GL_COLOR
#define GL_COLOR 0x1800
#endif
#ifndef GL_CONTEXT_FLAGS
#define GL_CONTEXT_FLAGS 0x821E
#endif
#ifndef GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT
#define GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT 0x00000001
#endif
#ifndef GL_NUM_EXTENSIONS
#define GL_NUM_EXTENSIONS 0x821D
#endif
#ifndef GL_CONTEXT_PROFILE_MASK
#define GL_CONTEXT_PROFILE_MASK 0x9126
#endif
#ifndef GL_CONTEXT_CORE_PROFILE_BIT
#define GL_CONTEXT_CORE_PROFILE_BIT 0x00000001
#endif
#ifndef APIENTRY
#ifdef _WIN32
#define DIV_GL_APIENTRY __stdcall
#else
#define DIV_GL_APIENTRY
#endif
#else
#define DIV_GL_APIENTRY APIENTRY
#endif
#ifndef GL_PIXEL_UNPACK_BUFFER
#define GL_PIXEL_UNPACK_BUFFER 0x88ECu
#endif
#ifndef GL_PIXEL_UNPACK_BUFFER_BINDING
#define GL_PIXEL_UNPACK_BUFFER_BINDING 0x88EFu
#endif
#ifndef GL_UNPACK_ROW_LENGTH
#define GL_UNPACK_ROW_LENGTH 0x0CF2u
#endif
#ifndef GL_UNPACK_SKIP_ROWS
#define GL_UNPACK_SKIP_ROWS 0x0CF3u
#endif
#ifndef GL_UNPACK_SKIP_PIXELS
#define GL_UNPACK_SKIP_PIXELS 0x0CF4u
#endif
#endif

enum { SHADER_CACHE_CAPACITY = 16, RGBA_BYTES = 4 };

typedef struct {
    uint64_t vert_hash, frag_hash;
    char *vertex_source, *fragment_source;
    uint32_t program;
    bool valid;
} shader_entry_t;

#ifdef DIV_HAVE_GL
typedef GLuint (DIV_GL_APIENTRY *create_shader_fn)(GLenum);
typedef void (DIV_GL_APIENTRY *shader_source_fn)(GLuint, GLsizei, const char *const *, const GLint *);
typedef void (DIV_GL_APIENTRY *shader_op_fn)(GLuint);
typedef void (DIV_GL_APIENTRY *shader_status_fn)(GLuint, GLenum, GLint *);
typedef GLuint (DIV_GL_APIENTRY *create_program_fn)(void);
typedef void (DIV_GL_APIENTRY *attach_shader_fn)(GLuint, GLuint);
#endif

struct div_gl_backend {
    div_gl_profile_t profile;
    bool initialized, vim1s_profile;
#ifdef DIV_HAVE_GL
    bool has_pbo, has_unpack_row_params;
#endif
    uint32_t max_texture_size, max_texture_units, max_lights_per_tile;
    uint32_t bloom_divisor, light_divisor, reflection_divisor;
    uint32_t fb_texture, fb_width, fb_height;
    uint32_t batch_quad_count, batch_capacity;
    shader_entry_t *shaders;
    size_t shader_count, shader_capacity;
#ifndef DIV_HAVE_GL
    uint32_t next_program;
#else
    create_shader_fn create_shader;
    shader_source_fn shader_source;
    shader_op_fn compile_shader, delete_shader;
    shader_status_fn get_shader_iv;
    create_program_fn create_program;
    attach_shader_fn attach_shader;
    shader_op_fn link_program, delete_program;
    shader_status_fn get_program_iv;
#endif
};

static bool framebuffer_valid(const div_framebuffer_t *fb)
{
    if (!fb || !fb->rgba || !fb->width || !fb->height ||
        (uint64_t)fb->width * RGBA_BYTES > SIZE_MAX ||
        (size_t)fb->width * RGBA_BYTES > fb->stride_bytes) return false;
    const size_t row = (size_t)fb->width * RGBA_BYTES;
    return row <= fb->capacity_bytes &&
        fb->height - 1 <= (fb->capacity_bytes - row) / fb->stride_bytes;
}

div_status_t div_gl_init(div_gl_backend_t **out_backend, const div_platform_t *platform)
{
    if (!out_backend || !platform) return DIV_ERR_INVALID;
    *out_backend = NULL;
    div_gl_backend_t *backend = calloc(1, sizeof(*backend));
    if (!backend) return DIV_ERR_INTERNAL;
    backend->profile = platform->gl_profile;
    backend->vim1s_profile = backend->profile == DIV_GL_ES2;
#ifdef DIV_HAVE_GL
    const char *version = (const char *)glGetString(GL_VERSION);
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    if (!version) { free(backend); return DIV_ERR_INTERNAL; }
    if (strstr(version, "OpenGL ES") || (renderer && strstr(renderer, "Mali-G31")))
        backend->vim1s_profile = true;
    unsigned int major = 0, minor = 0;
    const char *version_number = version;
    while (*version_number && (*version_number < '0' || *version_number > '9')) ++version_number;
    if (*version_number) {
        char *end = NULL;
        major = (unsigned int)strtoul(version_number, &end, 10);
        if (end && *end == '.') minor = (unsigned int)strtoul(end + 1, NULL, 10);
    }
    const bool is_es = strstr(version, "OpenGL ES") != NULL;
    backend->has_pbo = is_es ? major >= 3 : (major > 2 || (major == 2 && minor >= 1));
    backend->has_unpack_row_params = !is_es || major >= 3;
    const bool query_extensions = is_es || major < 3;
    const char *extensions = query_extensions ? (const char *)glGetString(GL_EXTENSIONS) : NULL;
    static const char *const pbo_extensions[] = {
        "GL_ARB_pixel_buffer_object", "GL_EXT_pixel_buffer_object",
        "GL_NV_pixel_buffer_object"
    };
    if (extensions) {
        for (size_t i = 0; i < sizeof(pbo_extensions) / sizeof(pbo_extensions[0]); ++i) {
            const size_t token_length = strlen(pbo_extensions[i]);
            const char *token = extensions;
            while ((token = strstr(token, pbo_extensions[i])) != NULL) {
                if ((token == extensions || token[-1] == ' ') &&
                    (token[token_length] == '\0' || token[token_length] == ' ')) {
                    backend->has_pbo = true;
                    break;
                }
                ++token;
            }
            if (backend->has_pbo) break;
        }
        if (is_es && major == 2) {
            static const char unpack_extension[] = "GL_EXT_unpack_subimage";
            const size_t token_length = sizeof(unpack_extension) - 1;
            const char *token = extensions;
            while ((token = strstr(token, unpack_extension)) != NULL) {
                if ((token == extensions || token[-1] == ' ') &&
                    (token[token_length] == '\0' || token[token_length] == ' ')) {
                    backend->has_unpack_row_params = true;
                    break;
                }
                ++token;
            }
        }
    }
    while (glGetError() != GL_NO_ERROR) {}
    GLint limit = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
    if (limit > 0) backend->max_texture_size = (uint32_t)limit;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &limit);
    if (limit > 0) backend->max_texture_units = (uint32_t)limit;
#define LOAD(member, type, name) backend->member = (type)div_platform_gl_get_proc_address(name)
    LOAD(create_shader, create_shader_fn, "glCreateShader");
    LOAD(shader_source, shader_source_fn, "glShaderSource");
    LOAD(compile_shader, shader_op_fn, "glCompileShader");
    LOAD(delete_shader, shader_op_fn, "glDeleteShader");
    LOAD(get_shader_iv, shader_status_fn, "glGetShaderiv");
    LOAD(create_program, create_program_fn, "glCreateProgram");
    LOAD(attach_shader, attach_shader_fn, "glAttachShader");
    LOAD(link_program, shader_op_fn, "glLinkProgram");
    LOAD(delete_program, shader_op_fn, "glDeleteProgram");
    LOAD(get_program_iv, shader_status_fn, "glGetProgramiv");
#undef LOAD
    if (!backend->create_shader || !backend->shader_source || !backend->compile_shader ||
        !backend->delete_shader || !backend->get_shader_iv || !backend->create_program ||
        !backend->attach_shader || !backend->link_program || !backend->delete_program ||
        !backend->get_program_iv) { free(backend); return DIV_ERR_UNSUPPORTED; }
#else
    backend->next_program = 1;
#endif
    if (!backend->max_texture_size) backend->max_texture_size = backend->vim1s_profile ? 2048u : 4096u;
    if (!backend->max_texture_units) backend->max_texture_units = backend->vim1s_profile ? 8u : 16u;
    backend->max_lights_per_tile = backend->vim1s_profile ? DIV_RENDER_MAX_LIGHTS_PER_TILE_VIM1S : DIV_RENDER_MAX_LIGHTS_PER_TILE_DESKTOP;
    backend->bloom_divisor = backend->light_divisor = backend->reflection_divisor = backend->vim1s_profile ? 2u : 1u;
    backend->batch_capacity = 1024;
    backend->initialized = true;
    *out_backend = backend;
    return DIV_OK;
}

void div_gl_shutdown(div_gl_backend_t *backend)
{
    if (!backend) return;
#ifdef DIV_HAVE_GL
    if (backend->fb_texture) glDeleteTextures(1, &backend->fb_texture);
#endif
    for (size_t i = 0; i < backend->shader_count; ++i) {
#ifdef DIV_HAVE_GL
        if (backend->shaders[i].valid) backend->delete_program(backend->shaders[i].program);
#endif
        free(backend->shaders[i].vertex_source);
        free(backend->shaders[i].fragment_source);
    }
    free(backend->shaders);
    free(backend);
}

div_status_t div_gl_upload_framebuffer(div_gl_backend_t *backend, const div_framebuffer_t *fb)
{
    if (!backend || !backend->initialized || !framebuffer_valid(fb)) return DIV_ERR_INVALID;
    if (fb->width > backend->max_texture_size || fb->height > backend->max_texture_size ||
        fb->width > INT_MAX || fb->height > INT_MAX) return DIV_ERR_BOUNDS;
#ifdef DIV_HAVE_GL
    bool unpack_alignment_saved = false;
    bool unpack_row_params_saved = false;
    bool texture_saved = false;
#if !defined(DIV_GL_HAVE_ES2) && !((defined(__arm__) || defined(__aarch64__)) && !defined(DIV_GL_HAVE_DESKTOP))
    bool saved_convolution_1d = false;
    bool saved_convolution_2d = false;
    bool saved_separable_2d = false;
    bool saved_histogram = false;
    bool saved_minmax = false;
    bool color_matrix_saved = false;
    bool post_color_matrix_transfer_saved = false;
    bool transfer_state_saved = false;
    bool compatibility_pixel_transfer = false;
    bool has_imaging = false;
    bool has_convolution = false;
    bool has_color_matrix = false;
    bool has_color_table = false;
    bool has_histogram = false;
    bool saved_color_table = false;
    bool saved_post_convolution_color_table = false;
    bool saved_post_color_matrix_color_table = false;
    const char *gl_version = (const char *)glGetString(GL_VERSION);
    if (gl_version && !strstr(gl_version, "OpenGL ES")) {
        unsigned int major = 0, minor = 0;
        const char *version_number = gl_version;
        while (*version_number && (*version_number < '0' || *version_number > '9')) ++version_number;
        if (*version_number) {
            char *end = NULL;
            major = (unsigned int)strtoul(version_number, &end, 10);
            if (end && *end == '.') minor = (unsigned int)strtoul(end + 1, NULL, 10);
        }
        compatibility_pixel_transfer = major < 3 || (major == 3 && minor < 1);
        if (major >= 3) {
            if (major == 3 && minor == 0) {
                GLint context_flags = 0;
                glGetIntegerv(GL_CONTEXT_FLAGS, &context_flags);
                compatibility_pixel_transfer =
                    (context_flags & GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT) == 0;
            }
            typedef const GLubyte *(DIV_GL_APIENTRY *get_string_i_fn)(GLenum, GLuint);
            get_string_i_fn get_string_i =
                (get_string_i_fn)div_platform_gl_get_proc_address("glGetStringi");
            if (!get_string_i) return DIV_ERR_UNSUPPORTED;
            GLint extension_count = 0;
            glGetIntegerv(GL_NUM_EXTENSIONS, &extension_count);
            for (GLint i = 0; i < extension_count; ++i) {
                const char *extension = (const char *)get_string_i(GL_EXTENSIONS, (GLuint)i);
                if (!extension) return DIV_ERR_INTERNAL;
                if (major == 3 && minor == 1 && strcmp(extension, "GL_ARB_compatibility") == 0)
                    compatibility_pixel_transfer = true;
                if (strcmp(extension, "GL_ARB_imaging") == 0) has_imaging = true;
                if (strcmp(extension, "GL_EXT_convolution") == 0) has_convolution = true;
                if (strcmp(extension, "GL_SGI_color_matrix") == 0) has_color_matrix = true;
                if (strcmp(extension, "GL_SGI_color_table") == 0) has_color_table = true;
                if (strcmp(extension, "GL_EXT_histogram") == 0) has_histogram = true;
            }
        } else {
            const char *extensions = (const char *)glGetString(GL_EXTENSIONS);
            if (!extensions) return DIV_ERR_INTERNAL;
            const char *token = extensions;
            static const char imaging_extension[] = "GL_ARB_imaging";
            while ((token = strstr(token, imaging_extension)) != NULL) {
                const size_t length = sizeof(imaging_extension) - 1;
                if ((token == extensions || token[-1] == ' ') &&
                    (token[length] == '\0' || token[length] == ' ')) {
                    has_imaging = true;
                    break;
                }
                ++token;
            }
            static const char color_matrix_extension[] = "GL_SGI_color_matrix";
            token = extensions;
            while ((token = strstr(token, color_matrix_extension)) != NULL) {
                const size_t length = sizeof(color_matrix_extension) - 1;
                if ((token == extensions || token[-1] == ' ') &&
                    (token[length] == '\0' || token[length] == ' ')) {
                    has_color_matrix = true;
                    break;
                }
                ++token;
            }
            static const char convolution_extension[] = "GL_EXT_convolution";
            token = extensions;
            while ((token = strstr(token, convolution_extension)) != NULL) {
                const size_t length = sizeof(convolution_extension) - 1;
                if ((token == extensions || token[-1] == ' ') &&
                    (token[length] == '\0' || token[length] == ' ')) {
                    has_convolution = true;
                    break;
                }
                ++token;
            }
            static const char color_table_extension[] = "GL_SGI_color_table";
            token = extensions;
            while ((token = strstr(token, color_table_extension)) != NULL) {
                const size_t length = sizeof(color_table_extension) - 1;
                if ((token == extensions || token[-1] == ' ') &&
                    (token[length] == '\0' || token[length] == ' ')) {
                    has_color_table = true;
                    break;
                }
                ++token;
            }
            static const char histogram_extension[] = "GL_EXT_histogram";
            token = extensions;
            while ((token = strstr(token, histogram_extension)) != NULL) {
                const size_t length = sizeof(histogram_extension) - 1;
                if ((token == extensions || token[-1] == ' ') &&
                    (token[length] == '\0' || token[length] == ' ')) {
                    has_histogram = true;
                    break;
                }
                ++token;
            }
        }
        if (major > 3 || (major == 3 && minor >= 2)) {
            GLint profile_mask = GL_CONTEXT_CORE_PROFILE_BIT;
            glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile_mask);
            compatibility_pixel_transfer = (profile_mask & GL_CONTEXT_CORE_PROFILE_BIT) == 0;
        }
    }
    GLint saved_map_color = 0;
    GLint saved_matrix_mode = GL_MODELVIEW;
    GLfloat saved_transfer_scale[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    GLfloat saved_transfer_bias[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    GLfloat saved_color_matrix[16] = { 0.0f };
    GLfloat saved_post_color_matrix_scale[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    GLfloat saved_post_color_matrix_bias[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    if (compatibility_pixel_transfer) {
        transfer_state_saved = true;
        if (has_imaging || has_convolution) {
            saved_convolution_1d = glIsEnabled(GL_CONVOLUTION_1D) == GL_TRUE;
            saved_convolution_2d = glIsEnabled(GL_CONVOLUTION_2D) == GL_TRUE;
            saved_separable_2d = glIsEnabled(GL_SEPARABLE_2D) == GL_TRUE;
            glDisable(GL_CONVOLUTION_1D);
            glDisable(GL_CONVOLUTION_2D);
            glDisable(GL_SEPARABLE_2D);
        }
        if (has_imaging || has_histogram) {
            saved_histogram = glIsEnabled(GL_HISTOGRAM) == GL_TRUE;
            saved_minmax = glIsEnabled(GL_MINMAX) == GL_TRUE;
            glDisable(GL_HISTOGRAM);
            glDisable(GL_MINMAX);
        }
        if (has_imaging || has_color_table) {
            saved_color_table = glIsEnabled(GL_COLOR_TABLE) == GL_TRUE;
            glDisable(GL_COLOR_TABLE);
        }
        if (has_imaging || (has_color_table && has_convolution)) {
            saved_post_convolution_color_table = glIsEnabled(GL_POST_CONVOLUTION_COLOR_TABLE) == GL_TRUE;
            glDisable(GL_POST_CONVOLUTION_COLOR_TABLE);
        }
        if (has_imaging || (has_color_table && has_color_matrix)) {
            saved_post_color_matrix_color_table = glIsEnabled(GL_POST_COLOR_MATRIX_COLOR_TABLE) == GL_TRUE;
            glDisable(GL_POST_COLOR_MATRIX_COLOR_TABLE);
        }
        if (has_imaging || has_color_matrix) {
            glGetIntegerv(GL_MATRIX_MODE, &saved_matrix_mode);
            glGetFloatv(GL_COLOR_MATRIX, saved_color_matrix);
            color_matrix_saved = true;
            glMatrixMode(GL_COLOR);
            glLoadIdentity();
            glGetFloatv(GL_POST_COLOR_MATRIX_RED_SCALE, &saved_post_color_matrix_scale[0]);
            glGetFloatv(GL_POST_COLOR_MATRIX_GREEN_SCALE, &saved_post_color_matrix_scale[1]);
            glGetFloatv(GL_POST_COLOR_MATRIX_BLUE_SCALE, &saved_post_color_matrix_scale[2]);
            glGetFloatv(GL_POST_COLOR_MATRIX_ALPHA_SCALE, &saved_post_color_matrix_scale[3]);
            glGetFloatv(GL_POST_COLOR_MATRIX_RED_BIAS, &saved_post_color_matrix_bias[0]);
            glGetFloatv(GL_POST_COLOR_MATRIX_GREEN_BIAS, &saved_post_color_matrix_bias[1]);
            glGetFloatv(GL_POST_COLOR_MATRIX_BLUE_BIAS, &saved_post_color_matrix_bias[2]);
            glGetFloatv(GL_POST_COLOR_MATRIX_ALPHA_BIAS, &saved_post_color_matrix_bias[3]);
            post_color_matrix_transfer_saved = true;
            glPixelTransferf(GL_POST_COLOR_MATRIX_RED_SCALE, 1.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_GREEN_SCALE, 1.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_BLUE_SCALE, 1.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_ALPHA_SCALE, 1.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_RED_BIAS, 0.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_GREEN_BIAS, 0.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_BLUE_BIAS, 0.0f);
            glPixelTransferf(GL_POST_COLOR_MATRIX_ALPHA_BIAS, 0.0f);
        }
        glGetIntegerv(GL_MAP_COLOR, &saved_map_color);
        glGetFloatv(GL_RED_SCALE, &saved_transfer_scale[0]);
        glGetFloatv(GL_GREEN_SCALE, &saved_transfer_scale[1]);
        glGetFloatv(GL_BLUE_SCALE, &saved_transfer_scale[2]);
        glGetFloatv(GL_ALPHA_SCALE, &saved_transfer_scale[3]);
        glGetFloatv(GL_RED_BIAS, &saved_transfer_bias[0]);
        glGetFloatv(GL_GREEN_BIAS, &saved_transfer_bias[1]);
        glGetFloatv(GL_BLUE_BIAS, &saved_transfer_bias[2]);
        glGetFloatv(GL_ALPHA_BIAS, &saved_transfer_bias[3]);
        glPixelTransferi(GL_MAP_COLOR, GL_FALSE);
        glPixelTransferf(GL_RED_SCALE, 1.0f);
        glPixelTransferf(GL_GREEN_SCALE, 1.0f);
        glPixelTransferf(GL_BLUE_SCALE, 1.0f);
        glPixelTransferf(GL_ALPHA_SCALE, 1.0f);
        glPixelTransferf(GL_RED_BIAS, 0.0f);
        glPixelTransferf(GL_GREEN_BIAS, 0.0f);
        glPixelTransferf(GL_BLUE_BIAS, 0.0f);
        glPixelTransferf(GL_ALPHA_BIAS, 0.0f);
    }
#endif
    div_status_t upload_status = DIV_OK;
    GLint saved_unpack_alignment = 4;
    GLint saved_unpack_row_length = 0;
    GLint saved_unpack_skip_pixels = 0;
    GLint saved_unpack_skip_rows = 0;
    GLint saved_texture = 0;
    typedef void (DIV_GL_APIENTRY *bind_buffer_fn)(GLenum, GLuint);
    GLint saved_unpack_buffer = 0;
    bind_buffer_fn bind_buffer = NULL;
    if (!backend->fb_texture) {
        glGenTextures(1, &backend->fb_texture);
        if (!backend->fb_texture) {
            upload_status = DIV_ERR_INTERNAL;
            goto restore_gl_state;
        }
    }
    if (backend->has_pbo) {
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &saved_unpack_buffer);
        if (saved_unpack_buffer != 0) {
            bind_buffer = (bind_buffer_fn)div_platform_gl_get_proc_address("glBindBuffer");
            if (!bind_buffer) {
                upload_status = DIV_ERR_UNSUPPORTED;
                goto restore_gl_state;
            }
            bind_buffer(GL_PIXEL_UNPACK_BUFFER, 0);
        }
    }
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &saved_unpack_alignment);
    unpack_alignment_saved = true;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (backend->has_unpack_row_params) {
        glGetIntegerv(GL_UNPACK_ROW_LENGTH, &saved_unpack_row_length);
        glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &saved_unpack_skip_pixels);
        glGetIntegerv(GL_UNPACK_SKIP_ROWS, &saved_unpack_skip_rows);
        unpack_row_params_saved = true;
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    }
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_texture);
    texture_saved = true;
    glBindTexture(GL_TEXTURE_2D, backend->fb_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)fb->width, (GLsizei)fb->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    for (uint32_t y = 0; y < fb->height; ++y)
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, (GLint)y, (GLsizei)fb->width, 1, GL_RGBA, GL_UNSIGNED_BYTE, fb->rgba + (size_t)y * fb->stride_bytes);
    const bool upload_failed = glGetError() != GL_NO_ERROR;
    upload_status = upload_failed ? DIV_ERR_INTERNAL : DIV_OK;
restore_gl_state:
    if (unpack_alignment_saved) glPixelStorei(GL_UNPACK_ALIGNMENT, saved_unpack_alignment);
    if (unpack_row_params_saved) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, saved_unpack_row_length);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, saved_unpack_skip_pixels);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, saved_unpack_skip_rows);
    }
    if (bind_buffer)
        bind_buffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)saved_unpack_buffer);
    if (texture_saved) glBindTexture(GL_TEXTURE_2D, (GLuint)saved_texture);
#if !defined(DIV_GL_HAVE_ES2) && !((defined(__arm__) || defined(__aarch64__)) && !defined(DIV_GL_HAVE_DESKTOP))
    if (transfer_state_saved) {
        if (has_imaging || has_convolution) {
            if (saved_convolution_1d) glEnable(GL_CONVOLUTION_1D);
            if (saved_convolution_2d) glEnable(GL_CONVOLUTION_2D);
            if (saved_separable_2d) glEnable(GL_SEPARABLE_2D);
        }
        if (has_imaging || has_histogram) {
            if (saved_histogram) glEnable(GL_HISTOGRAM);
            if (saved_minmax) glEnable(GL_MINMAX);
        }
        if (has_imaging || has_color_table) {
            if (saved_color_table) glEnable(GL_COLOR_TABLE);
        }
        if (has_imaging || (has_color_table && has_convolution)) {
            if (saved_post_convolution_color_table) glEnable(GL_POST_CONVOLUTION_COLOR_TABLE);
        }
        if (has_imaging || (has_color_table && has_color_matrix)) {
            if (saved_post_color_matrix_color_table) glEnable(GL_POST_COLOR_MATRIX_COLOR_TABLE);
        }
        if (color_matrix_saved) {
            glMatrixMode(GL_COLOR);
            glLoadMatrixf(saved_color_matrix);
            glMatrixMode((GLenum)saved_matrix_mode);
        }
        if (post_color_matrix_transfer_saved) {
            glPixelTransferf(GL_POST_COLOR_MATRIX_RED_SCALE, saved_post_color_matrix_scale[0]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_GREEN_SCALE, saved_post_color_matrix_scale[1]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_BLUE_SCALE, saved_post_color_matrix_scale[2]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_ALPHA_SCALE, saved_post_color_matrix_scale[3]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_RED_BIAS, saved_post_color_matrix_bias[0]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_GREEN_BIAS, saved_post_color_matrix_bias[1]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_BLUE_BIAS, saved_post_color_matrix_bias[2]);
            glPixelTransferf(GL_POST_COLOR_MATRIX_ALPHA_BIAS, saved_post_color_matrix_bias[3]);
        }
        glPixelTransferi(GL_MAP_COLOR, saved_map_color);
        glPixelTransferf(GL_RED_SCALE, saved_transfer_scale[0]);
        glPixelTransferf(GL_GREEN_SCALE, saved_transfer_scale[1]);
        glPixelTransferf(GL_BLUE_SCALE, saved_transfer_scale[2]);
        glPixelTransferf(GL_ALPHA_SCALE, saved_transfer_scale[3]);
        glPixelTransferf(GL_RED_BIAS, saved_transfer_bias[0]);
        glPixelTransferf(GL_GREEN_BIAS, saved_transfer_bias[1]);
        glPixelTransferf(GL_BLUE_BIAS, saved_transfer_bias[2]);
        glPixelTransferf(GL_ALPHA_BIAS, saved_transfer_bias[3]);
    }
#endif
    if (upload_status != DIV_OK) return upload_status;
#endif
    backend->fb_width = fb->width;
    backend->fb_height = fb->height;
    return DIV_OK;
}

div_status_t div_gl_get_limits(const div_gl_backend_t *backend, uint32_t *out_max_texture_size,
                               uint32_t *out_max_texture_units)
{
    if (!backend || !backend->initialized || !out_max_texture_size || !out_max_texture_units) return DIV_ERR_INVALID;
    *out_max_texture_size = backend->max_texture_size;
    *out_max_texture_units = backend->max_texture_units;
    return DIV_OK;
}

div_status_t div_gl_compile_shader_cached(div_gl_backend_t *backend, const char *vertex_source,
                                          const char *fragment_source, uint32_t *out_program)
{
    if (!backend || !backend->initialized || !vertex_source || !fragment_source || !out_program) return DIV_ERR_INVALID;
    *out_program = 0;
    uint64_t vh = div_render_hash_fnv1a64((const uint8_t *)vertex_source, strlen(vertex_source));
    uint64_t fh = div_render_hash_fnv1a64((const uint8_t *)fragment_source, strlen(fragment_source));
    for (size_t i = 0; i < backend->shader_count; ++i) {
        shader_entry_t *entry = &backend->shaders[i];
        if (entry->valid && entry->vert_hash == vh && entry->frag_hash == fh &&
            strcmp(entry->vertex_source, vertex_source) == 0 &&
            strcmp(entry->fragment_source, fragment_source) == 0) {
            *out_program = entry->program;
            return DIV_OK;
        }
    }
#ifndef DIV_HAVE_GL
    if (backend->next_program == 0) return DIV_ERR_BOUNDS;
#endif
    if (backend->shader_count == backend->shader_capacity) {
        size_t capacity = SHADER_CACHE_CAPACITY;
        if (backend->shader_capacity > SIZE_MAX / 2) return DIV_ERR_BOUNDS;
        if (backend->shader_capacity != 0) capacity = backend->shader_capacity * 2;
        if (capacity > SIZE_MAX / sizeof(*backend->shaders)) return DIV_ERR_BOUNDS;
        shader_entry_t *shaders = realloc(backend->shaders, capacity * sizeof(*shaders));
        if (!shaders) return DIV_ERR_INTERNAL;
        backend->shaders = shaders;
        backend->shader_capacity = capacity;
    }
    uint32_t program;
#ifdef DIV_HAVE_GL
    GLuint vert = backend->create_shader(GL_VERTEX_SHADER);
    GLuint frag = backend->create_shader(GL_FRAGMENT_SHADER);
    GLuint linked = 0;
    GLint ok = 0;
    if (!vert || !frag) goto fail;
    backend->shader_source(vert, 1, &vertex_source, NULL);
    backend->compile_shader(vert);
    backend->get_shader_iv(vert, GL_COMPILE_STATUS, &ok);
    if (!ok) goto fail;
    backend->shader_source(frag, 1, &fragment_source, NULL);
    backend->compile_shader(frag);
    backend->get_shader_iv(frag, GL_COMPILE_STATUS, &ok);
    if (!ok) goto fail;
    linked = backend->create_program();
    if (!linked) goto fail;
    backend->attach_shader(linked, vert);
    backend->attach_shader(linked, frag);
    backend->link_program(linked);
    backend->get_program_iv(linked, GL_LINK_STATUS, &ok);
    if (!ok) goto fail;
    backend->delete_shader(vert);
    backend->delete_shader(frag);
    program = linked;
#else
    program = backend->next_program;
#endif
    const size_t vertex_length = strlen(vertex_source);
    const size_t fragment_length = strlen(fragment_source);
    char *vertex_copy = malloc(vertex_length + 1);
    char *fragment_copy = malloc(fragment_length + 1);
    if (!vertex_copy || !fragment_copy) {
        free(vertex_copy);
        free(fragment_copy);
#ifdef DIV_HAVE_GL
        backend->delete_program(program);
#endif
        return DIV_ERR_INTERNAL;
    }
    memcpy(vertex_copy, vertex_source, vertex_length + 1);
    memcpy(fragment_copy, fragment_source, fragment_length + 1);
    backend->shaders[backend->shader_count++] = (shader_entry_t){ .vert_hash = vh, .frag_hash = fh,
        .vertex_source = vertex_copy, .fragment_source = fragment_copy,
        .program = program, .valid = true };
#ifndef DIV_HAVE_GL
    ++backend->next_program;
#endif
    *out_program = program;
    return DIV_OK;
#ifdef DIV_HAVE_GL
fail:
    if (linked) backend->delete_program(linked);
    if (vert) backend->delete_shader(vert);
    if (frag) backend->delete_shader(frag);
    return DIV_ERR_INTERNAL;
#endif
}
