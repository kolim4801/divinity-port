/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/bd3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GR2_V6_HEADER_SIZE 56u

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t div_bd_crc32(const uint8_t *bytes, size_t size)
{
    if (!bytes) return 0;
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}

static bool valid_table(const div_bd_gr2_header_t *header, size_t size)
{
    const uint64_t start = (uint64_t)DIV_BD_GR2_MAGIC_HDR_SIZE + header->sections_offset;
    return header->sections_offset >= GR2_V6_HEADER_SIZE &&
           header->section_count <= DIV_BD_GR2_MAX_SECTIONS &&
           start + (uint64_t)header->section_count * DIV_BD_GR2_SECTION_HDR_SIZE <=
               header->header_size &&
           header->header_size <= header->total_size && header->total_size <= size;
}

div_status_t div_bd_gr2_verify_crc32(div_bd_gr2_file_t *file)
{
    if (!file) return DIV_ERR_INVALID;
    file->crc32_valid = false;
    file->crc32_computed = 0;
    if (!file->raw_bytes) return DIV_ERR_INVALID;
    if (!valid_table(&file->header, file->file_size)) return DIV_ERR_BOUNDS;

    const size_t start = DIV_BD_GR2_MAGIC_HDR_SIZE + file->header.sections_offset;
    file->crc32_computed = div_bd_crc32(file->raw_bytes + start, file->header.total_size - start);
    file->crc32_valid = file->crc32_computed == file->header.crc32;
    return file->crc32_valid ? DIV_OK : DIV_ERR_CHECKSUM;
}

static div_status_t read_section(div_bd_gr2_file_t *file, const uint8_t *p,
                                 div_bd_gr2_section_t *section)
{
    section->compression = read_le32(p);
    section->data_offset = read_le32(p + 4);
    section->data_size = read_le32(p + 8);
    section->expanded_size = read_le32(p + 12);
    section->alignment = read_le32(p + 16);
    section->first_16bit = read_le32(p + 20);
    section->first_8bit = read_le32(p + 24);
    section->pointer_fixup_offset = read_le32(p + 28);
    section->pointer_fixup_count = read_le32(p + 32);
    section->mixed_marshalling_offset = read_le32(p + 36);
    section->mixed_marshalling_count = read_le32(p + 40);

    const uint32_t end = file->header.total_size;
    uint64_t meta_end = (uint64_t)file->header.sections_offset +
                        (uint64_t)file->header.section_count * 44u;
    meta_end += DIV_BD_GR2_MAGIC_HDR_SIZE;
    if (meta_end < DIV_BD_GR2_MAGIC_HDR_SIZE + GR2_V6_HEADER_SIZE) {
        meta_end = DIV_BD_GR2_MAGIC_HDR_SIZE + GR2_V6_HEADER_SIZE;
    }
    if (file->header.header_size > meta_end) meta_end = file->header.header_size;
    if ((section->data_size != 0u && section->data_offset < meta_end) ||
        (uint64_t)section->data_offset + section->data_size > end ||
        (section->pointer_fixup_count &&
         (section->pointer_fixup_offset < meta_end || section->pointer_fixup_offset >= end ||
          (uint64_t)section->pointer_fixup_count * 12u > end - section->pointer_fixup_offset)) ||
        (section->mixed_marshalling_count &&
         (section->mixed_marshalling_offset < meta_end || section->mixed_marshalling_offset >= end ||
          (uint64_t)section->mixed_marshalling_count * 16u > end - section->mixed_marshalling_offset))) {
        return DIV_ERR_BOUNDS;
    }

    switch (section->compression) {
    case DIV_BD_GR2_FMT_NONE:
        if (section->data_size != section->expanded_size) return DIV_ERR_INVALID;
        if (section->data_size) ++file->uncompressed_section_count;
        break;
    case DIV_BD_GR2_FMT_OODLE0:
        section->compressed = true;
        if (section->data_size) {
            file->has_oodle0 = true;
            ++file->oodle0_section_count;
        }
        break;
    default:
        return DIV_ERR_UNSUPPORTED;
    }
    section->raw_data = file->raw_bytes + section->data_offset;
    section->raw_len = section->data_size;
    return DIV_OK;
}

div_status_t div_bd_gr2_parse(const uint8_t *bytes, size_t size, div_bd_gr2_file_t *out_file)
{
    static const uint8_t magic[DIV_BD_GR2_MAGIC_SIZE] = {
        0xb8, 0x67, 0xb0, 0xca, 0xf8, 0x6d, 0xb1, 0x0f,
        0x84, 0x72, 0x8c, 0x7e, 0x5e, 0x19, 0x00, 0x1e
    };
    if (!out_file || !bytes) return DIV_ERR_INVALID;
    if (size < DIV_BD_GR2_MAGIC_HDR_SIZE + GR2_V6_HEADER_SIZE) return DIV_ERR_BOUNDS;
    if (memcmp(bytes, magic, sizeof magic) != 0) return DIV_ERR_INVALID;

    div_bd_gr2_file_t file = {.raw_bytes = bytes, .file_size = size};
    div_bd_gr2_header_t *header = &file.header;
    memcpy(header->magic, bytes, sizeof header->magic);
    header->header_size = read_le32(bytes + 16);
    header->format = read_le32(bytes + 20);
    memcpy(header->reserved, bytes + 24, sizeof header->reserved);
    header->version = read_le32(bytes + 32);
    if (header->version != DIV_BD_GR2_VERSION_6) return DIV_ERR_VERSION;
    header->total_size = read_le32(bytes + 36);
    header->crc32 = read_le32(bytes + 40);
    header->sections_offset = read_le32(bytes + 44);
    header->section_count = read_le32(bytes + 48);
    if (!valid_table(header, size)) return DIV_ERR_BOUNDS;
    header->type_tag_section = read_le32(bytes + 52);
    header->type_tag_offset = read_le32(bytes + 56);
    header->root_section = read_le32(bytes + 60);
    header->root_offset = read_le32(bytes + 64);
    header->extra_tag = read_le32(bytes + 68);
    /* GR2 v6 has no string_table_crc field; bytes 72..87 store extra tag words. */
    header->string_table_crc = 0u;
    for (unsigned i = 0; i < 4; ++i) header->reserved2[i] = read_le32(bytes + 72 + 4 * i);

    file.section_count = header->section_count;
    const uint8_t *table = bytes + DIV_BD_GR2_MAGIC_HDR_SIZE + header->sections_offset;
    for (uint32_t i = 0; i < file.section_count; ++i) {
        div_status_t status = read_section(&file, table + i * DIV_BD_GR2_SECTION_HDR_SIZE,
                                           &file.sections[i]);
        if (status != DIV_OK) return status;
    }
    if (file.section_count > 0) {
        if (header->type_tag_section >= file.section_count ||
            (header->type_tag_offset >= file.sections[header->type_tag_section].expanded_size &&
             (header->type_tag_offset != 0 ||
              file.sections[header->type_tag_section].expanded_size != 0)) ||
            header->root_section >= file.section_count ||
            (header->root_offset >= file.sections[header->root_section].expanded_size &&
             (header->root_offset != 0 ||
              file.sections[header->root_section].expanded_size != 0))) return DIV_ERR_BOUNDS;
    } else if (header->type_tag_section || header->type_tag_offset ||
               header->root_section || header->root_offset) {
        return DIV_ERR_BOUNDS;
    }
    /* Expose checksum failures separately from structural parse errors. */
    (void)div_bd_gr2_verify_crc32(&file);
    *out_file = file;
    return DIV_OK;
}

div_status_t div_bd_gr2_get_section_payload(const div_bd_gr2_file_t *file,
                                           uint32_t section_index,
                                           const uint8_t **out_data, size_t *out_size)
{
    if (!file || !out_data || !out_size) return DIV_ERR_INVALID;
    if (section_index >= file->section_count || section_index >= DIV_BD_GR2_MAX_SECTIONS) {
        return DIV_ERR_BOUNDS;
    }
    const div_bd_gr2_section_t *section = &file->sections[section_index];
    if (section->raw_len && !section->raw_data) return DIV_ERR_INVALID;
    *out_data = section->raw_data;
    *out_size = section->raw_len;
    return DIV_OK;
}

div_status_t div_bd_gr2_decode_oodle0_bounded(const div_bd_gr2_section_t *section,
                                             uint8_t *dst, size_t dst_capacity)
{
    if (!section) return DIV_ERR_INVALID;
    if (section->compression > DIV_BD_GR2_FMT_OODLE0) return DIV_ERR_UNSUPPORTED;
    if (section->compression == DIV_BD_GR2_FMT_NONE &&
        section->expanded_size != section->data_size) return DIV_ERR_INVALID;
    if (section->compression == DIV_BD_GR2_FMT_OODLE0 && section->data_size != 0u) {
        if (!section->raw_data) return DIV_ERR_INVALID;
        if (section->data_size > section->raw_len) return DIV_ERR_BOUNDS;
        if (section->expanded_size != 0u && !dst) return DIV_ERR_INVALID;
        if (section->expanded_size > dst_capacity) return DIV_ERR_BOUNDS;
        return DIV_ERR_UNSUPPORTED;
    }
    if (section->expanded_size == 0) return DIV_OK;
    if (!section->raw_data || !dst) return DIV_ERR_INVALID;
    if (section->expanded_size > dst_capacity || section->data_size > section->raw_len) {
        return DIV_ERR_BOUNDS;
    }
    /* Oodle0 decompression is intentionally unimplemented in clean-room mode; callers receive DIV_ERR_UNSUPPORTED after bounds checks. */
    if (section->compression == DIV_BD_GR2_FMT_OODLE0) return DIV_ERR_UNSUPPORTED;
    memmove(dst, section->raw_data, section->expanded_size);
    return DIV_OK;
}

void div_bd_mat4_identity(div_bd_mat4_t *out)
{
    *out = (div_bd_mat4_t){.m = {[0] = 1, [5] = 1, [10] = 1, [15] = 1}};
}

void div_bd_mat4_mul(div_bd_mat4_t *out, const div_bd_mat4_t *lhs, const div_bd_mat4_t *rhs)
{
    div_bd_mat4_t result = {0};
    for (unsigned col = 0; col < 4; ++col) {
        for (unsigned row = 0; row < 4; ++row) {
            for (unsigned k = 0; k < 4; ++k) {
                result.m[4 * col + row] += lhs->m[4 * k + row] * rhs->m[4 * col + k];
            }
        }
    }
    *out = result;
}

void div_bd_mat4_translate(div_bd_mat4_t *out, float x, float y, float z)
{
    div_bd_mat4_identity(out);
    out->m[12] = x;
    out->m[13] = y;
    out->m[14] = z;
}

static void rotate_plane(div_bd_mat4_t *out, unsigned a, unsigned b, float radians)
{
    div_bd_mat4_identity(out);
    const float sine = sinf(radians);
    out->m[5 * a] = out->m[5 * b] = cosf(radians);
    out->m[4 * a + b] = sine;
    out->m[4 * b + a] = -sine;
}

void div_bd_mat4_rotate_x(div_bd_mat4_t *out, float radians)
{
    rotate_plane(out, 1, 2, radians);
}

void div_bd_mat4_rotate_y(div_bd_mat4_t *out, float radians)
{
    rotate_plane(out, 2, 0, radians);
}

void div_bd_mat4_rotate_z(div_bd_mat4_t *out, float radians)
{
    rotate_plane(out, 0, 1, radians);
}

div_status_t div_bd_compute_skin_matrices(div_bd_bone_t *bones, uint32_t bone_count,
                                         div_bd_mat4_t *out_matrices, size_t matrix_capacity)
{
    if (!bones || !out_matrices || !bone_count) return DIV_ERR_INVALID;
    if (bone_count > DIV_BD_MAX_BONES_PER_SKELETON || bone_count > matrix_capacity) {
        return DIV_ERR_BOUNDS;
    }
    enum { UNSEEN, VISITING, DONE };
    uint8_t state[DIV_BD_MAX_BONES_PER_SKELETON] = {0};
    uint32_t chain[DIV_BD_MAX_BONES_PER_SKELETON];
    div_bd_mat4_t world[DIV_BD_MAX_BONES_PER_SKELETON];
    for (uint32_t i = 0; i < bone_count; ++i) {
        int32_t joint = (int32_t)i;
        unsigned depth = 0;
        while (joint != -1) {
            if (joint < 0 || (uint32_t)joint >= bone_count) return DIV_ERR_BOUNDS;
            if (state[joint] == DONE) break;
            if (state[joint] == VISITING) return DIV_ERR_INVALID;
            state[joint] = VISITING;
            chain[depth++] = (uint32_t)joint;
            joint = bones[joint].parent_index;
        }
        while (depth) {
            const uint32_t child = chain[--depth];
            const int32_t parent = bones[child].parent_index;
            if (parent == -1) world[child] = bones[child].local_pose;
            else div_bd_mat4_mul(&world[child], &world[parent], &bones[child].local_pose);
            state[child] = DONE;
        }
    }
    for (uint32_t i = 0; i < bone_count; ++i) {
        bones[i].world_pose = world[i];
        div_bd_mat4_mul(&out_matrices[i], &world[i], &bones[i].inv_bind);
    }
    return DIV_OK;
}

static div_bd_vec3_t transform_vector(const div_bd_mat4_t *matrix, div_bd_vec3_t v, float w)
{
    const float *m = matrix->m;
    return (div_bd_vec3_t){
        m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12] * w,
        m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13] * w,
        m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * w
    };
}

div_status_t div_bd_skin_vertex(const div_bd_vertex_t *vertex,
                                const div_bd_mat4_t *matrices, uint32_t matrix_count,
                                div_bd_vertex_t *out_vertex)
{
    if (!vertex || !matrices || !out_vertex || !matrix_count) return DIV_ERR_INVALID;
    div_bd_vertex_t result = *vertex;
    double weight_sum = 0.0;
    for (unsigned k = 0; k < DIV_BD_MAX_SKIN_WEIGHTS; ++k) {
        const float weight = vertex->bone_weights[k];
        if (!isfinite(weight) || weight < 0) return DIV_ERR_INVALID;
        if (weight > 0 && vertex->bone_indices[k] >= matrix_count) return DIV_ERR_BOUNDS;
        weight_sum += weight;
    }
    if (!isfinite(weight_sum)) return DIV_ERR_INVALID;
    if (!(weight_sum > 0.0 && isfinite(weight_sum))) {
        *out_vertex = result;
        return DIV_OK;
    }
    div_bd_mat4_t blend = {0};
    for (unsigned k = 0; k < DIV_BD_MAX_SKIN_WEIGHTS; ++k) {
        const float weight = (float)(vertex->bone_weights[k] / weight_sum);
        result.bone_weights[k] = weight;
        if (weight == 0) continue;
        const div_bd_mat4_t *matrix = &matrices[vertex->bone_indices[k]];
        for (unsigned j = 0; j < 16; ++j) blend.m[j] += weight * matrix->m[j];
    }
    result.pos = transform_vector(&blend, vertex->pos, 1);
    const double m[16] = {blend.m[0], blend.m[1], blend.m[2], blend.m[3],
                          blend.m[4], blend.m[5], blend.m[6], blend.m[7],
                          blend.m[8], blend.m[9], blend.m[10], blend.m[11],
                          blend.m[12], blend.m[13], blend.m[14], blend.m[15]};
    const double c00 = m[5] * m[10] - m[9] * m[6];
    const double c01 = m[9] * m[2] - m[1] * m[10];
    const double c02 = m[1] * m[6] - m[5] * m[2];
    const double c10 = m[8] * m[6] - m[4] * m[10];
    const double c11 = m[0] * m[10] - m[8] * m[2];
    const double c12 = m[4] * m[2] - m[0] * m[6];
    const double c20 = m[4] * m[9] - m[8] * m[5];
    const double c21 = m[8] * m[1] - m[0] * m[9];
    const double c22 = m[0] * m[5] - m[4] * m[1];
    const double sign = m[0] * c00 + m[4] * c01 + m[8] * c02 < 0.0 ? -1.0 : 1.0;
    const div_bd_vec3_t v = vertex->normal;
    const double nx = sign * (c00 * v.x + c01 * v.y + c02 * v.z);
    const double ny = sign * (c10 * v.x + c11 * v.y + c12 * v.z);
    const double nz = sign * (c20 * v.x + c21 * v.y + c22 * v.z);
    const double len_sq = nx * nx + ny * ny + nz * nz;
    if (len_sq > 0.0 && isfinite(len_sq)) {
        const double length = sqrt(len_sq);
        result.normal = (div_bd_vec3_t){(float)(nx / length), (float)(ny / length),
                                        (float)(nz / length)};
    } else result.normal = (div_bd_vec3_t){0, 1, 0};
    *out_vertex = result;
    return DIV_OK;
}

void div_bd_gr2_free_mesh(div_bd_mesh_t *mesh)
{
    if (!mesh) return;
    free(mesh->vertices);
    free(mesh->indices);
    free(mesh->bones);
    free(mesh->batches);
    free(mesh->bone_binding_names);
    *mesh = (div_bd_mesh_t){0};
}

/* Try the triangle on a copy so a full palette can be closed without backtracking. */
static div_status_t add_triangle(const div_bd_mesh_t *mesh, uint32_t first,
                                 div_bd_batch_t *batch, uint32_t limit)
{
    for (unsigned corner = 0; corner < 3; ++corner) {
        const uint32_t index = mesh->indices[first + corner];
        if (index >= mesh->vertex_count) return DIV_ERR_BOUNDS;
        const div_bd_vertex_t *vertex = &mesh->vertices[index];
        for (unsigned k = 0; k < DIV_BD_MAX_SKIN_WEIGHTS; ++k) {
            const float weight = vertex->bone_weights[k];
            if (!isfinite(weight) || weight < 0) return DIV_ERR_INVALID;
            if (weight == 0) continue;
            const uint8_t joint = vertex->bone_indices[k];
            if (joint >= mesh->bone_count) return DIV_ERR_BOUNDS;
            uint32_t slot = 0;
            while (slot < batch->palette_count && batch->palette[slot] < joint) ++slot;
            if (slot < batch->palette_count && batch->palette[slot] == joint) continue;
            if (batch->palette_count == limit) return DIV_ERR_BOUNDS;
            memmove(batch->palette + slot + 1, batch->palette + slot,
                    batch->palette_count - slot);
            batch->palette[slot] = joint;
            ++batch->palette_count;
        }
    }
    batch->index_count += 3;
    return DIV_OK;
}

static div_status_t build_batches(const div_bd_mesh_t *mesh, uint32_t limit,
                                  div_bd_mesh_t *result)
{
    div_bd_batch_t current = {0};
    for (uint32_t i = 0; i < mesh->index_count; i += 3) {
        div_bd_batch_t next = current;
        div_status_t status = add_triangle(mesh, i, &next, limit);
        if (status == DIV_ERR_BOUNDS && current.index_count) {
            result->batches[result->batch_count++] = current;
            next = (div_bd_batch_t){.index_offset = i};
            status = add_triangle(mesh, i, &next, limit);
        }
        if (status != DIV_OK) return status;
        current = next;
    }
    result->batches[result->batch_count++] = current;
    return DIV_OK;
}

static void remap_batch(const div_bd_mesh_t *mesh, const div_bd_batch_t *batch,
                        uint32_t *remap, div_bd_mesh_t *result)
{
    uint8_t local[DIV_BD_MAX_BONES_PER_SKELETON] = {0};
    for (uint32_t i = 0; i < batch->palette_count; ++i) local[batch->palette[i]] = (uint8_t)i;

    /* Store output index + 1. Previous batches' entries fall below this batch's range. */
    const uint32_t first_vertex = result->vertex_count;
    const uint32_t end = batch->index_offset + batch->index_count;
    for (uint32_t i = batch->index_offset; i < end; ++i) {
        const uint32_t source = mesh->indices[i];
        if (remap[source] <= first_vertex) {
            div_bd_vertex_t vertex = mesh->vertices[source];
            for (unsigned k = 0; k < DIV_BD_MAX_SKIN_WEIGHTS; ++k) {
                vertex.bone_indices[k] = vertex.bone_weights[k] > 0
                    ? local[vertex.bone_indices[k]] : 0;
            }
            result->vertices[result->vertex_count++] = vertex;
            remap[source] = result->vertex_count;
        }
        result->indices[i] = remap[source] - 1;
    }
}

div_status_t div_bd_partition_joint_palette(div_bd_mesh_t *mesh, uint32_t palette_limit)
{
    if (!mesh || !palette_limit || palette_limit > DIV_BD_MAX_BONES_PER_BATCH ||
        !mesh->vertices || !mesh->vertex_count || !mesh->indices || !mesh->index_count ||
        mesh->index_count % 3 || !mesh->bones || !mesh->bone_count || mesh->batch_count) {
        return DIV_ERR_INVALID;
    }
    if (mesh->bone_count > DIV_BD_MAX_BONES_PER_SKELETON) return DIV_ERR_BOUNDS;

    div_bd_mesh_t result = {0};
    result.batches = calloc(mesh->index_count / 3, sizeof *result.batches);
    if (!result.batches) return DIV_ERR_INTERNAL;
    div_status_t status = build_batches(mesh, palette_limit, &result);
    if (status != DIV_OK) {
        free(result.batches);
        return status;
    }

    /* Every corner may require a separate vertex, even if the source is shared. */
    result.vertices = calloc(mesh->index_count, sizeof *result.vertices);
    result.indices = calloc(mesh->index_count, sizeof *result.indices);
    uint32_t *remap = calloc(mesh->vertex_count, sizeof *remap);
    if (!result.vertices || !result.indices || !remap) {
        free(remap);
        div_bd_gr2_free_mesh(&result);
        return DIV_ERR_INTERNAL;
    }
    for (uint32_t i = 0; i < result.batch_count; ++i) {
        remap_batch(mesh, &result.batches[i], remap, &result);
    }
    free(remap);
    free(mesh->vertices);
    free(mesh->indices);
    free(mesh->batches);
    mesh->vertices = result.vertices;
    mesh->vertex_count = result.vertex_count;
    mesh->indices = result.indices;
    mesh->batches = result.batches;
    mesh->batch_count = result.batch_count;
    return DIV_OK;
}

/* Deterministic two-joint proxy until the GR2 object graph is available. */
static div_status_t build_proxy(uint32_t seed, div_bd_mesh_t *mesh)
{
    static const uint32_t triangles[] = {
        0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1,
        5, 2, 1, 5, 3, 2, 5, 4, 3, 5, 1, 4
    };
    static const div_bd_vec3_t normals[] = {
        {0, -1, 0}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}, {0, 1, 0}
    };
    mesh->vertex_count = sizeof normals / sizeof normals[0];
    mesh->index_count = sizeof triangles / sizeof triangles[0];
    mesh->bone_count = 2;
    mesh->vertices = calloc(mesh->vertex_count, sizeof *mesh->vertices);
    mesh->indices = malloc(sizeof triangles);
    mesh->bones = calloc(mesh->bone_count, sizeof *mesh->bones);
    if (!mesh->vertices || !mesh->indices || !mesh->bones) return DIV_ERR_INTERNAL;
    memcpy(mesh->indices, triangles, sizeof triangles);
    snprintf(mesh->name, sizeof mesh->name, "gr2-%08lx", (unsigned long)seed);

    const float width = 0.3f + (seed & 255u) / 1024.0f;
    const float depth = 0.2f + ((seed >> 8) & 255u) / 1024.0f;
    const float half_height = 0.75f + ((seed >> 16) & 255u) / 1024.0f;
    mesh->bounds_min = (div_bd_vec3_t){-width, 0, -depth};
    mesh->bounds_max = (div_bd_vec3_t){width, 2 * half_height, depth};
    mesh->foot_y_min = mesh->bounds_min.y;
    mesh->radius = 2 * half_height; /* Measured from the foot anchor. */
    for (uint32_t i = 0; i < mesh->vertex_count; ++i) {
        div_bd_vertex_t *v = &mesh->vertices[i];
        const div_bd_vec3_t n = normals[i];
        v->normal = n;
        v->pos = (div_bd_vec3_t){width * n.x, half_height * (1 + n.y), depth * n.z};
        v->u = 0.5f * (1 + n.x);
        v->v = 0.5f * (1 - n.y);
        v->bone_indices[1] = 1;
        v->bone_weights[0] = v->v;
        v->bone_weights[1] = 1 - v->v;
        v->color_rgba = (seed & 0x7f7f7f00u) | 0x808080ffu;
    }
    div_bd_bone_t *root = &mesh->bones[0];
    div_bd_bone_t *upper = &mesh->bones[1];
    memcpy(root->name, "root", sizeof "root");
    root->parent_index = -1;
    div_bd_mat4_identity(&root->local_pose);
    div_bd_mat4_identity(&root->inv_bind);
    root->world_pose = root->local_pose;
    memcpy(upper->name, "upper", sizeof "upper");
    upper->parent_index = 0;
    div_bd_mat4_translate(&upper->local_pose, 0, half_height, 0);
    div_bd_mat4_translate(&upper->inv_bind, 0, -half_height, 0);
    upper->world_pose = upper->local_pose;
    return div_bd_partition_joint_palette(mesh, DIV_BD_MAX_BONES_PER_BATCH);
}

div_status_t div_bd_gr2_extract_mesh_deterministic(const div_bd_gr2_file_t *file,
                                                  div_bd_mesh_t *out_mesh)
{
    if (!file || !out_mesh || out_mesh->vertices || out_mesh->indices ||
        out_mesh->bones || out_mesh->batches) return DIV_ERR_INVALID;
    if (file->section_count > DIV_BD_GR2_MAX_SECTIONS) return DIV_ERR_BOUNDS;
    /* Deterministic two-joint proxy keyed by FNV-1a of the first nonempty
     * uncompressed section, tested by test_bd_acts_3d.c; not a GR2 object-graph parser. */
    for (uint32_t i = 0; i < file->section_count; ++i) {
        const div_bd_gr2_section_t *section = &file->sections[i];
        if (section->compression != DIV_BD_GR2_FMT_NONE || !section->data_size) continue;
        if (!section->raw_data || section->raw_len < section->data_size ||
            section->data_size != section->expanded_size) return DIV_ERR_BOUNDS;
        uint32_t seed = 2166136261u;
        for (size_t j = 0; j < section->data_size; ++j) {
            seed = (seed ^ section->raw_data[j]) * 16777619u;
        }
        div_status_t status = build_proxy(seed, out_mesh);
        if (status != DIV_OK) div_bd_gr2_free_mesh(out_mesh);
        return status;
    }
    return DIV_ERR_UNSUPPORTED;
}

void div_bd_act_stage_init(div_bd_act_stage_t *stage)
{
    if (stage) *stage = (div_bd_act_stage_t){.state = DIV_BD_ACT_STAGE_IDLE};
}

div_status_t div_bd_act_stage_begin(div_bd_act_stage_t *stage, uint32_t pending_act,
                                    const char *staging_root, uint64_t tick)
{
    if (!stage) return DIV_ERR_INVALID;
    if (!pending_act || pending_act > DIV_BD_ACT_COUNT || !staging_root || !*staging_root) {
        return stage->error_code = DIV_ERR_INVALID;
    }
    size_t length = 0;
    while (length < sizeof stage->staging_root && staging_root[length]) ++length;
    if (length == sizeof stage->staging_root) return stage->error_code = DIV_ERR_BOUNDS;

    div_bd_act_stage_t next = *stage;
    next.pending_act = pending_act;
    next.stage_tick = tick;
    next.state = DIV_BD_ACT_STAGE_STAGING;
    next.subdir_mask = 0;
    next.gr2_count = 0;
    next.error_code = DIV_OK;
    next.stage_digest = (div_sha256_t){0};
    memset(next.staging_root, 0, sizeof next.staging_root);
    memcpy(next.staging_root, staging_root, length);
    next.dirty = true;
    *stage = next;
    return DIV_OK;
}

div_status_t div_bd_act_stage_register_subdir(div_bd_act_stage_t *stage, const char *subdir,
                                              uint32_t gr2_count)
{
    static const char *const names[DIV_BD_ACT_SUBDIR_COUNT] = {
        "Dat", "Dialogs", "Dynamic", "Localizations", "Map", "Music", "Quests", "Voice"
    };
    if (!stage) return DIV_ERR_INVALID;
    if (stage->state != DIV_BD_ACT_STAGE_STAGING || !subdir) {
        return stage->error_code = DIV_ERR_INVALID;
    }
    for (unsigned i = 0; i < DIV_BD_ACT_SUBDIR_COUNT; ++i) {
        if (strcmp(subdir, names[i]) != 0) continue;
        const uint32_t bit = 1u << i;
        if (stage->subdir_mask & bit) return stage->error_code = DIV_ERR_DUPLICATE;
        if (gr2_count > UINT32_MAX - stage->gr2_count) return stage->error_code = DIV_ERR_BOUNDS;
        stage->subdir_mask |= bit;
        stage->gr2_count += gr2_count;
        stage->error_code = DIV_OK;
        return DIV_OK;
    }
    return stage->error_code = DIV_ERR_INVALID;
}

div_status_t div_bd_act_stage_validate(div_bd_act_stage_t *stage)
{
    if (!stage) return DIV_ERR_INVALID;
    if (stage->state != DIV_BD_ACT_STAGE_STAGING || !stage->pending_act ||
        stage->pending_act > DIV_BD_ACT_COUNT || stage->subdir_mask != 0xffu ||
        !stage->staging_root[0] || !memchr(stage->staging_root, 0, sizeof stage->staging_root)) {
        return stage->error_code = DIV_ERR_INVALID;
    }
    /* Hash the mount description independently of host layout and transition timing. */
    char description[sizeof stage->staging_root + 32];
    int length = snprintf(description, sizeof description, "%lu:%lu:%lu:%s",
                          (unsigned long)stage->pending_act, (unsigned long)stage->subdir_mask,
                          (unsigned long)stage->gr2_count, stage->staging_root);
    if (length < 0 || (size_t)length >= sizeof description) {
        return stage->error_code = DIV_ERR_INTERNAL;
    }
    div_render_hash_sha256((const uint8_t *)description, (size_t)length, &stage->stage_digest);
    stage->state = DIV_BD_ACT_STAGE_VALIDATED;
    stage->error_code = DIV_OK;
    return DIV_OK;
}

div_status_t div_bd_act_stage_commit(div_bd_act_stage_t *stage, uint64_t tick)
{
    if (!stage) return DIV_ERR_INVALID;
    if (stage->state != DIV_BD_ACT_STAGE_VALIDATED || tick < stage->stage_tick) {
        return stage->error_code = DIV_ERR_INVALID;
    }
    div_bd_act_stage_t next = *stage;
    next.active_act = stage->pending_act;
    memcpy(next.active_root, stage->staging_root, sizeof next.active_root);
    next.commit_tick = tick;
    next.last_commit_digest = stage->stage_digest;
    next.pending_act = 0;
    next.dirty = false;
    next.state = DIV_BD_ACT_STAGE_COMMITTED;
    next.error_code = DIV_OK;
    *stage = next;
    return DIV_OK;
}

void div_bd_act_stage_rollback(div_bd_act_stage_t *stage)
{
    if (!stage) return;
    stage->pending_act = 0;
    stage->subdir_mask = 0;
    stage->gr2_count = 0;
    stage->dirty = false;
    stage->stage_digest = (div_sha256_t){0};
    memset(stage->staging_root, 0, sizeof stage->staging_root);
    stage->state = DIV_BD_ACT_STAGE_ROLLED_BACK;
}
