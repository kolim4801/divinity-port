/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L

#include "divinity/bd3d.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <process.h>
#else
#include <dirent.h>
#include <strings.h>
#include <unistd.h>
#endif

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)
#define OK(call) CHECK((call) == DIV_OK)

enum {
    GR2_SECTIONS_OFFSET = 60,
    GR2_TABLE = DIV_BD_GR2_MAGIC_HDR_SIZE + GR2_SECTIONS_OFFSET,
    GR2_PAYLOAD = GR2_TABLE + DIV_BD_GR2_SECTION_HDR_SIZE,
    GR2_TOTAL = GR2_PAYLOAD + 8,
    GR2_CRC_FIELD = 40
};

static const uint8_t payload[] = {0, 1, 2, 127, 128, 165, 254, 255};

static void write_le32(uint8_t *dst, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        dst[i] = (uint8_t)(value >> (8 * i));
}

static void make_gr2(uint8_t *bytes, uint32_t format)
{
    /* Original fixture using the v6 field layout documented by bd3d.h. */
    const uint8_t magic[] = {
        0xb8, 0x67, 0xb0, 0xca, 0xf8, 0x6d, 0xb1, 0x0f,
        0x84, 0x72, 0x8c, 0x7e, 0x5e, 0x19, 0x00, 0x1e
    };
    memset(bytes, 0, GR2_TOTAL);
    memcpy(bytes, magic, sizeof magic);
    write_le32(bytes + 16, GR2_PAYLOAD);
    write_le32(bytes + 32, DIV_BD_GR2_VERSION_6);
    write_le32(bytes + 36, GR2_TOTAL);
    write_le32(bytes + 44, GR2_SECTIONS_OFFSET);
    write_le32(bytes + 48, 1);
    bytes[GR2_TABLE - 1] = 0x5a;
    write_le32(bytes + GR2_TABLE, format);
    write_le32(bytes + GR2_TABLE + 4, GR2_PAYLOAD);
    write_le32(bytes + GR2_TABLE + 8, sizeof payload);
    write_le32(bytes + GR2_TABLE + 12, format == DIV_BD_GR2_FMT_NONE ? sizeof payload : 12);
    write_le32(bytes + GR2_TABLE + 16, 4);
    memcpy(bytes + GR2_PAYLOAD, payload, sizeof payload);
    /* Fixed IEEE CRC-32 values over the section table and payload. */
    write_le32(bytes + GR2_CRC_FIELD,
               format == DIV_BD_GR2_FMT_NONE ? 0xee28a215u : 0x57651dc7u);
}

static void check_partition(const div_bd_mesh_t *mesh)
{
    CHECK(mesh->vertices && mesh->indices && mesh->bones && mesh->batches);
    CHECK(mesh->vertex_count && mesh->index_count && mesh->bone_count && mesh->batch_count);
    uint32_t offset = 0;
    for (uint32_t b = 0; b < mesh->batch_count; ++b) {
        const div_bd_batch_t *batch = &mesh->batches[b];
        CHECK(batch->index_offset == offset);
        CHECK(batch->index_count && batch->index_count % 3 == 0);
        CHECK(batch->index_count <= mesh->index_count - offset);
        CHECK(batch->palette_count && batch->palette_count <= DIV_BD_MAX_BONES_PER_BATCH);
        for (uint32_t p = 0; p < batch->palette_count; ++p) {
            CHECK(batch->palette[p] < mesh->bone_count);
            if (p) CHECK(batch->palette[p - 1] < batch->palette[p]);
        }
        const uint32_t end = offset + batch->index_count;
        for (; offset < end; ++offset) {
            CHECK(mesh->indices[offset] < mesh->vertex_count);
            const div_bd_vertex_t *vertex = &mesh->vertices[mesh->indices[offset]];
            float total_weight = 0;
            for (unsigned k = 0; k < DIV_BD_MAX_SKIN_WEIGHTS; ++k) {
                const float weight = vertex->bone_weights[k];
                CHECK(isfinite(weight) && weight >= 0);
                if (weight > 0) CHECK(vertex->bone_indices[k] < batch->palette_count);
                total_weight += weight;
            }
            CHECK(fabsf(total_weight - 1.0f) < 1e-6f);
        }
    }
    CHECK(offset == mesh->index_count);
}

static void test_gr2(void)
{
    uint8_t bytes[GR2_TOTAL + 3] = {[GR2_TOTAL] = 0x55, 0xaa, 0x11};
    div_bd_gr2_file_t file;
    make_gr2(bytes, DIV_BD_GR2_FMT_NONE);
    OK(div_bd_gr2_parse(bytes, sizeof bytes, &file));
    CHECK(file.section_count == 1 && file.uncompressed_section_count == 1 && !file.has_oodle0);
    CHECK(file.header.total_size == GR2_TOTAL && file.header.sections_offset == GR2_SECTIONS_OFFSET);
    CHECK(file.crc32_valid && file.crc32_computed == 0xee28a215u);
    OK(div_bd_gr2_verify_crc32(&file));

    const div_bd_gr2_section_t *section = &file.sections[0];
    CHECK(section->compression == DIV_BD_GR2_FMT_NONE && !section->compressed);
    CHECK(section->data_size == sizeof payload && section->expanded_size == section->data_size);
    const uint8_t *view = NULL;
    size_t view_size = 0;
    OK(div_bd_gr2_get_section_payload(&file, 0, &view, &view_size));
    CHECK(view == bytes + GR2_PAYLOAD && view_size == sizeof payload);
    CHECK(memcmp(view, payload, sizeof payload) == 0);
    CHECK(div_bd_gr2_get_section_payload(&file, 1, &view, &view_size) == DIV_ERR_BOUNDS);

    uint8_t decoded[14], guard[sizeof decoded];
    memset(decoded, 0xa5, sizeof decoded);
    memset(guard, 0xa5, sizeof guard);
    CHECK(div_bd_gr2_decode_oodle0_bounded(section, decoded + 1, sizeof payload - 1) == DIV_ERR_BOUNDS);
    CHECK(memcmp(decoded, guard, sizeof decoded) == 0);
    OK(div_bd_gr2_decode_oodle0_bounded(section, decoded + 1, sizeof payload));
    memcpy(guard + 1, payload, sizeof payload);
    CHECK(memcmp(decoded, guard, sizeof decoded) == 0);

    div_bd_mesh_t mesh = {0};
    OK(div_bd_gr2_extract_mesh_deterministic(&file, &mesh));
    check_partition(&mesh);
    div_bd_gr2_free_mesh(&mesh);
    CHECK(!mesh.vertices && !mesh.indices && !mesh.bones && !mesh.batches && !mesh.batch_count);

    bytes[GR2_CRC_FIELD] ^= 1;
    OK(div_bd_gr2_parse(bytes, sizeof bytes, &file));
    CHECK(!file.crc32_valid);
    CHECK(div_bd_gr2_verify_crc32(&file) == DIV_ERR_CHECKSUM);
    bytes[GR2_CRC_FIELD] ^= 1;

    bytes[0] ^= 1;
    CHECK(div_bd_gr2_parse(bytes, sizeof bytes, &file) == DIV_ERR_INVALID);
    bytes[0] ^= 1;
    CHECK(div_bd_gr2_parse(bytes, 87, &file) == DIV_ERR_BOUNDS);
    write_le32(bytes + 16, GR2_PAYLOAD - 1);
    write_le32(bytes + 36, GR2_PAYLOAD - 1);
    CHECK(div_bd_gr2_parse(bytes, GR2_PAYLOAD - 1, &file) == DIV_ERR_BOUNDS);
    make_gr2(bytes, DIV_BD_GR2_FMT_NONE);
    write_le32(bytes + GR2_TABLE + 4, UINT32_MAX - 3);
    CHECK(div_bd_gr2_parse(bytes, sizeof bytes, &file) == DIV_ERR_BOUNDS);

    make_gr2(bytes, DIV_BD_GR2_FMT_OODLE0);
    OK(div_bd_gr2_parse(bytes, sizeof bytes, &file));
    CHECK(file.crc32_valid && file.has_oodle0 && file.oodle0_section_count == 1);
    CHECK(file.uncompressed_section_count == 0 && file.sections[0].compressed);
    CHECK(file.sections[0].compression == DIV_BD_GR2_FMT_OODLE0);
    memset(decoded, 0xa5, sizeof decoded);
    memset(guard, 0xa5, sizeof guard);
    CHECK(div_bd_gr2_decode_oodle0_bounded(&file.sections[0], decoded + 1, 12) == DIV_ERR_BOUNDS);
    CHECK(memcmp(decoded, guard, sizeof decoded) == 0);
    div_bd_gr2_section_t unsupported = file.sections[0];
    unsupported.compression = 2;
    CHECK(div_bd_gr2_decode_oodle0_bounded(&unsupported, decoded + 1, 12) == DIV_ERR_UNSUPPORTED);
    CHECK(memcmp(decoded, guard, sizeof decoded) == 0);
    CHECK(div_bd_gr2_decode_oodle0_bounded(&file.sections[0], decoded + 1, 11) == DIV_ERR_BOUNDS);
    CHECK(memcmp(decoded, guard, sizeof decoded) == 0);
    puts("[GR2] synthetic v6 cases passed");
}

static void test_gr2_real_oodle0(void)
{
    const char *bd = getenv("DIVINITY_TEST_BD_DIR");
    if (!bd || !*bd) return;
    char paths[2][4096];
    int n = snprintf(paths[0], sizeof paths[0], "%s/nvidialogo.GR2", bd);
    CHECK(n >= 0 && (size_t)n < sizeof paths[0]);
    n = snprintf(paths[1], sizeof paths[1], "%s/Artwork/Raan/Raan_Child_Armed.gr2", bd);
    CHECK(n >= 0 && (size_t)n < sizeof paths[1]);
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i) {
        FILE *input = fopen(paths[i], "rb");
        if (!input) continue;
        CHECK(fseek(input, 0, SEEK_END) == 0);
        long length = ftell(input);
        CHECK(length > 0 && fseek(input, 0, SEEK_SET) == 0);
        uint8_t *bytes = malloc((size_t)length);
        CHECK(bytes != NULL);
        CHECK(fread(bytes, 1, (size_t)length, input) == (size_t)length);
        CHECK(fclose(input) == 0);
        div_bd_gr2_file_t file;
        OK(div_bd_gr2_parse(bytes, (size_t)length, &file));
        CHECK(file.crc32_valid && file.has_oodle0);
        for (uint32_t j = 0; j < file.section_count; ++j) {
            const div_bd_gr2_section_t *section = &file.sections[j];
            if (!section->compressed || !section->expanded_size) continue;
            uint8_t *decoded = malloc(section->expanded_size);
            CHECK(decoded != NULL);
            OK(div_bd_gr2_decode_oodle0_bounded(section, decoded, section->expanded_size));
            free(decoded);
        }
        free(bytes);
        div_bd_mesh_t mesh = {0};
        div_status_t status = div_bd_gr2_load_mesh_file(paths[i], NULL, &mesh);
        if (status != DIV_OK) fprintf(stderr, "GR2 mesh load failed: %s: %d\n", paths[i], (int)status);
        CHECK(status == DIV_OK);
        CHECK(mesh.vertex_count > 0 && mesh.index_count > 0);
        div_bd_gr2_free_mesh(&mesh);
    }
}

static char batch_fixture_path[80];

static void remove_batch_fixture(void)
{
    if (batch_fixture_path[0]) (void)remove(batch_fixture_path);
}

static void batch_fix(uint8_t *fixes, uint32_t *count, uint32_t from, uint32_t to)
{
    uint8_t *fix = fixes + 12 * (*count)++;
    write_le32(fix, from);
    write_le32(fix + 8, to);
}

static uint32_t batch_string(uint8_t *section, uint32_t *end, const char *s)
{
    uint32_t offset = *end;
    size_t length = strlen(s) + 1;
    memcpy(section + offset, s, length);
    *end += (uint32_t)length;
    return offset;
}

static void batch_field(uint8_t *section, uint8_t *fixes, uint32_t *count,
                        uint32_t *end, uint32_t offset, uint32_t kind,
                        const char *name, uint32_t type, uint32_t width)
{
    write_le32(section + offset, kind);
    batch_fix(fixes, count, offset + 4, batch_string(section, end, name));
    if (type) batch_fix(fixes, count, offset + 8, type);
    write_le32(section + offset + 12, width);
}

static void test_gr2_batch_helper_filter(void)
{
    enum { SECTION_SIZE = 2048, FIX_CAPACITY = 64, ROOT_DATA = 544,
           MESH_DATA = 552, BINDINGS = 672, VERTEX_DATA = 680,
           VERTICES = 688, TOPOLOGY = 724, INDICES = 732 };
    uint8_t bytes[GR2_PAYLOAD + SECTION_SIZE + FIX_CAPACITY * 12] = {0};
    uint8_t *section = bytes + GR2_PAYLOAD;
    uint8_t *fixes = section + SECTION_SIZE;
    uint32_t fix_count = 0, end = 744;
    const char *names[] = {"Bone01", "body", "Bip01_Pelvis", "bone_mesh", "sword", "bone_armor"};
    const uint32_t binding_counts[] = {1, 2, 1, 2, 1, 1};
    const uint8_t magic[] = {0xb8,0x67,0xb0,0xca,0xf8,0x6d,0xb1,0x0f,
                             0x84,0x72,0x8c,0x7e,0x5e,0x19,0x00,0x1e};
    memcpy(bytes, magic, sizeof magic);
    write_le32(bytes + 16, GR2_PAYLOAD);
    write_le32(bytes + 32, 6);
    write_le32(bytes + 44, GR2_SECTIONS_OFFSET);
    write_le32(bytes + 48, 1);
    write_le32(bytes + 56, 0);
    write_le32(bytes + 64, ROOT_DATA);
    write_le32(bytes + GR2_TABLE + 4, GR2_PAYLOAD);
    write_le32(bytes + GR2_TABLE + 8, SECTION_SIZE);
    write_le32(bytes + GR2_TABLE + 12, SECTION_SIZE);
    write_le32(bytes + GR2_TABLE + 28, GR2_PAYLOAD + SECTION_SIZE);

    /* Each type descriptor is a sequence of 32-byte fields and a zero terminator. */
    batch_field(section, fixes, &fix_count, &end, 0, 3, "Meshes", 64, 0);
    batch_field(section, fixes, &fix_count, &end, 64, 8, "Name", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 96, 3, "BoneBindings", 224, 0);
    batch_field(section, fixes, &fix_count, &end, 128, 2, "PrimaryVertexData", 288, 0);
    batch_field(section, fixes, &fix_count, &end, 160, 2, "PrimaryTopology", 416, 0);
    batch_field(section, fixes, &fix_count, &end, 224, 8, "BoneName", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 288, 3, "Vertices", 352, 0);
    batch_field(section, fixes, &fix_count, &end, 352, 10, "Position", 0, 3);
    batch_field(section, fixes, &fix_count, &end, 416, 3, "Indices", 480, 0);
    batch_field(section, fixes, &fix_count, &end, 480, 20, "Index", 0, 0);
    write_le32(section + ROOT_DATA, 6);
    batch_fix(fixes, &fix_count, ROOT_DATA + 4, MESH_DATA);
    for (uint32_t i = 0; i < 6; ++i) {
        uint32_t mesh = MESH_DATA + 20 * i;
        batch_fix(fixes, &fix_count, mesh, batch_string(section, &end, names[i]));
        write_le32(section + mesh + 4, binding_counts[i]);
        batch_fix(fixes, &fix_count, mesh + 8, BINDINGS);
        batch_fix(fixes, &fix_count, mesh + 12, VERTEX_DATA);
        batch_fix(fixes, &fix_count, mesh + 16, TOPOLOGY);
    }
    write_le32(section + VERTEX_DATA, 3);
    batch_fix(fixes, &fix_count, VERTEX_DATA + 4, VERTICES);
    write_le32(section + VERTICES + 12, 0x3f800000u);
    write_le32(section + VERTICES + 28, 0x3f800000u);
    write_le32(section + TOPOLOGY, 3);
    batch_fix(fixes, &fix_count, TOPOLOGY + 4, INDICES);
    write_le32(section + INDICES + 4, 1);
    write_le32(section + INDICES + 8, 2);
    CHECK(end <= SECTION_SIZE && fix_count <= FIX_CAPACITY);
    uint32_t size = GR2_PAYLOAD + SECTION_SIZE + fix_count * 12;
    write_le32(bytes + 36, size);
    write_le32(bytes + GR2_TABLE + 32, fix_count);

#ifdef _WIN32
    snprintf(batch_fixture_path, sizeof batch_fixture_path, "./bd_batch_%ld.gr2", (long)_getpid());
#else
    snprintf(batch_fixture_path, sizeof batch_fixture_path, "./bd_batch_%ld.gr2", (long)getpid());
#endif
    FILE *file = fopen(batch_fixture_path, "wbx");
    CHECK(file != NULL);
    if (atexit(remove_batch_fixture) != 0) {
        (void)fclose(file);
        remove_batch_fixture();
        CHECK(false);
    }
    CHECK(fwrite(bytes, 1, size, file) == size);
    CHECK(fclose(file) == 0);
    div_bd_mesh_t meshes[6] = {0};
    uint32_t ordinals[6] = {0}, count = 0;
    div_status_t status = div_bd_gr2_load_mesh_batch_file(batch_fixture_path, meshes, ordinals,
                                                         6, &count, false, true);
    CHECK(remove(batch_fixture_path) == 0);
    batch_fixture_path[0] = '\0';
    OK(status);
    CHECK(count == 4);
    CHECK(ordinals[0] == 1 && ordinals[1] == 3 && ordinals[2] == 4 && ordinals[3] == 5);
    CHECK(strcmp(meshes[0].name, "body") == 0 && meshes[0].bone_binding_count == 2);
    CHECK(strcmp(meshes[1].name, "bone_mesh") == 0 && meshes[1].bone_binding_count == 2);
    CHECK(strcmp(meshes[2].name, "sword") == 0 && meshes[2].bone_binding_count == 1);
    CHECK(strcmp(meshes[3].name, "bone_armor") == 0 && meshes[3].bone_binding_count == 1);
    for (uint32_t i = 0; i < count; ++i) div_bd_gr2_free_mesh(&meshes[i]);
}

static char material_dir[512], material_path[544];

static void remove_material_fixture(void)
{
    if (material_path[0]) (void)remove(material_path);
    if (material_dir[0]) {
#ifdef _WIN32
        (void)_rmdir(material_dir);
#else
        (void)rmdir(material_dir);
#endif
    }
}

static void test_gr2_material_texture_names(void)
{
    enum { SECTION_SIZE = 4096, FIX_CAPACITY = 128,
           ROOT = 1504, MAPS = 1632, TEXTURES = 1648,
           IMAGES = 1696, MIPS = 1712, LAYOUT = 1728,
           PIXELS = 1764, VD = 1780, VERTICES = 1788,
           TOPOLOGY = 1824, INDICES = 1832, MESHES = 1844,
           BINDINGS = 1904, MATERIALS = 1920 };
    uint8_t bytes[GR2_PAYLOAD + SECTION_SIZE + FIX_CAPACITY * 12] = {0};
    uint8_t *section = bytes + GR2_PAYLOAD, *fixes = section + SECTION_SIZE;
    uint32_t fix_count = 0, end = MATERIALS + 5 * 16;
    const uint8_t magic[] = {0xb8,0x67,0xb0,0xca,0xf8,0x6d,0xb1,0x0f,
                             0x84,0x72,0x8c,0x7e,0x5e,0x19,0x00,0x1e};
    memcpy(bytes, magic, sizeof magic);
    write_le32(bytes + 16, GR2_PAYLOAD);
    write_le32(bytes + 32, 6);
    write_le32(bytes + 44, GR2_SECTIONS_OFFSET);
    write_le32(bytes + 48, 1);
    write_le32(bytes + 64, ROOT);
    write_le32(bytes + GR2_TABLE + 4, GR2_PAYLOAD);
    write_le32(bytes + GR2_TABLE + 8, SECTION_SIZE);
    write_le32(bytes + GR2_TABLE + 12, SECTION_SIZE);
    write_le32(bytes + GR2_TABLE + 28, GR2_PAYLOAD + SECTION_SIZE);

    /* Descriptors are 32-byte members followed by a zero member. */
    batch_field(section, fixes, &fix_count, &end, 0, 3, "Meshes", 96, 0);
    batch_field(section, fixes, &fix_count, &end, 32, 3, "Textures", 800, 0);
    batch_field(section, fixes, &fix_count, &end, 96, 8, "Name", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 128, 3, "MaterialBindings", 256, 0);
    batch_field(section, fixes, &fix_count, &end, 160, 2, "PrimaryVertexData", 384, 0);
    batch_field(section, fixes, &fix_count, &end, 192, 2, "PrimaryTopology", 512, 0);
    batch_field(section, fixes, &fix_count, &end, 256, 2, "Material", 608, 0);
    batch_field(section, fixes, &fix_count, &end, 384, 3, "Vertices", 448, 0);
    batch_field(section, fixes, &fix_count, &end, 448, 10, "Position", 0, 3);
    batch_field(section, fixes, &fix_count, &end, 512, 3, "Indices", 320, 0);
    batch_field(section, fixes, &fix_count, &end, 320, 20, "Index", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 608, 8, "Name", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 640, 2, "Texture", 800, 0);
    batch_field(section, fixes, &fix_count, &end, 672, 3, "Maps", 992, 0);
    batch_field(section, fixes, &fix_count, &end, 992, 8, "Usage", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 1024, 2, "Material", 608, 0);
    batch_field(section, fixes, &fix_count, &end, 800, 8, "FromFileName", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 832, 20, "Width", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 864, 20, "Height", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 896, 2, "Layout", 1088, 0);
    batch_field(section, fixes, &fix_count, &end, 928, 3, "Images", 1248, 0);
    batch_field(section, fixes, &fix_count, &end, 1088, 20, "BytesPerPixel", 0, 0);
    batch_field(section, fixes, &fix_count, &end, 1120, 20, "BitsForComponent", 0, 4);
    batch_field(section, fixes, &fix_count, &end, 1152, 20, "ShiftForComponent", 0, 4);
    batch_field(section, fixes, &fix_count, &end, 1248, 3, "MIPLevels", 1312, 0);
    batch_field(section, fixes, &fix_count, &end, 1312, 3, "PixelBytes", 1376, 0);
    batch_field(section, fixes, &fix_count, &end, 1376, 12, "Byte", 0, 0);

    write_le32(section + ROOT, 3);
    batch_fix(fixes, &fix_count, ROOT + 4, MESHES);
    write_le32(section + ROOT + 8, 2);
    batch_fix(fixes, &fix_count, ROOT + 12, TEXTURES);
    const char *mesh_names[] = {"crit_wing", "crit_head", "crit_claw"};
    char head_path[160 + sizeof "/head.tga"], wing_path[520 + sizeof "\\wing .tga"];
    memset(head_path, 'A', 160);
    memcpy(head_path + 160, "/head.tga", sizeof "/head.tga");
    memset(wing_path, 'b', 520);
    memcpy(wing_path + 520, "\\wing .tga", sizeof "\\wing .tga");
    const char *texture_names[] = {head_path, wing_path};
    for (uint32_t i = 0; i < 3; ++i) {
        uint32_t mesh = MESHES + 20 * i;
        batch_fix(fixes, &fix_count, mesh, batch_string(section, &end, mesh_names[i]));
        write_le32(section + mesh + 4, i == 0 ? 2 : 1);
        batch_fix(fixes, &fix_count, mesh + 8, BINDINGS + 4 * (i ? i + 1 : 0));
        batch_fix(fixes, &fix_count, mesh + 12, VD);
        batch_fix(fixes, &fix_count, mesh + 16, TOPOLOGY);
        batch_fix(fixes, &fix_count, BINDINGS + 4 * (i + 1), MATERIALS + 16 * i);
    }
    batch_fix(fixes, &fix_count, BINDINGS, MATERIALS + 32);
    for (uint32_t i = 0; i < 2; ++i) {
        uint32_t texture = TEXTURES + 24 * i;
        batch_fix(fixes, &fix_count, texture, batch_string(section, &end, texture_names[i]));
        write_le32(section + texture + 4, 2);
        write_le32(section + texture + 8, 2);
        batch_fix(fixes, &fix_count, texture + 12, LAYOUT);
        write_le32(section + texture + 16, 1);
        batch_fix(fixes, &fix_count, texture + 20, IMAGES + 8 * i);
        write_le32(section + IMAGES + 8 * i, 1);
        batch_fix(fixes, &fix_count, IMAGES + 8 * i + 4, MIPS + 8 * i);
        write_le32(section + MIPS + 8 * i, 8);
        batch_fix(fixes, &fix_count, MIPS + 8 * i + 4, PIXELS + 8 * i);
        for (uint32_t p = 0; p < 4; ++p) {
            section[PIXELS + 8 * i + 2 * p] = i ? 0x1f : 0;
            section[PIXELS + 8 * i + 2 * p + 1] = i ? 0 : 0xf8;
        }
    }
    batch_fix(fixes, &fix_count, MATERIALS, batch_string(section, &end, "mat_wing"));
    batch_fix(fixes, &fix_count, MATERIALS + 4, TEXTURES);
    write_le32(section + MATERIALS + 8, 2);
    batch_fix(fixes, &fix_count, MATERIALS + 12, MAPS);
    batch_fix(fixes, &fix_count, MATERIALS + 16, batch_string(section, &end, "mat_head"));
    batch_fix(fixes, &fix_count, MATERIALS + 20, TEXTURES);
    write_le32(section + MATERIALS + 24, 1);
    batch_fix(fixes, &fix_count, MATERIALS + 28, MAPS);
    batch_fix(fixes, &fix_count, MATERIALS + 32, batch_string(section, &end, "mat_claw"));
    write_le32(section + MATERIALS + 40, 1);
    batch_fix(fixes, &fix_count, MATERIALS + 44, MAPS);
    batch_fix(fixes, &fix_count, MAPS, batch_string(section, &end, "Specular"));
    batch_fix(fixes, &fix_count, MAPS + 4, MATERIALS + 48);
    batch_fix(fixes, &fix_count, MAPS + 8, batch_string(section, &end, "diffuse COLOR"));
    batch_fix(fixes, &fix_count, MAPS + 12, MATERIALS + 64);
    /* A third texture object supplies the specular map's filename. */
    batch_fix(fixes, &fix_count, MATERIALS + 52, 1440);
    batch_fix(fixes, &fix_count, 1440, batch_string(section, &end, "spec.tga"));
    batch_fix(fixes, &fix_count, MATERIALS + 68, TEXTURES + 24);
    write_le32(section + LAYOUT, 2);
    write_le32(section + LAYOUT + 4, 5);
    write_le32(section + LAYOUT + 8, 6);
    write_le32(section + LAYOUT + 12, 5);
    write_le32(section + LAYOUT + 20, 11);
    write_le32(section + LAYOUT + 24, 5);
    write_le32(section + VD, 3);
    batch_fix(fixes, &fix_count, VD + 4, VERTICES);
    write_le32(section + VERTICES + 12, 0x3f800000u);
    write_le32(section + VERTICES + 28, 0x3f800000u);
    write_le32(section + TOPOLOGY, 3);
    batch_fix(fixes, &fix_count, TOPOLOGY + 4, INDICES);
    write_le32(section + INDICES + 4, 1);
    write_le32(section + INDICES + 8, 2);
    CHECK(end <= SECTION_SIZE && fix_count <= FIX_CAPACITY);
    uint32_t size = GR2_PAYLOAD + SECTION_SIZE + fix_count * 12;
    write_le32(bytes + 36, size);
    write_le32(bytes + GR2_TABLE + 32, fix_count);

    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = ".";
#ifdef _WIN32
    long pid = (long)_getpid();
#else
    long pid = (long)getpid();
#endif
    int n = snprintf(material_dir, sizeof material_dir, "%s/bd_material_%ld", tmp, pid);
    CHECK(n > 0 && (size_t)n < sizeof material_dir);
#ifdef _WIN32
    CHECK(_mkdir(material_dir) == 0);
#else
    CHECK(mkdir(material_dir, 0700) == 0);
#endif
    CHECK(atexit(remove_material_fixture) == 0);
    n = snprintf(material_path, sizeof material_path, "%s/fixture.gr2", material_dir);
    CHECK(n > 0 && (size_t)n < sizeof material_path);
    FILE *file = fopen(material_path, "wbx");
    CHECK(file != NULL);
    CHECK(fwrite(bytes, 1, size, file) == size);
    CHECK(fclose(file) == 0);
    div_bd_mesh_material_t materials[3] = {0};
    const uint32_t ordinals[3] = {0, 1, 2};
    OK(div_bd_gr2_load_mesh_materials_file(material_path, ordinals, 3, materials));
    CHECK(materials[0].material_name && strcmp(materials[0].material_name, "mat_wing") == 0);
    CHECK(materials[0].texture_from_file && strcmp(materials[0].texture_from_file, wing_path) == 0);
    CHECK(materials[1].material_name && strcmp(materials[1].material_name, "mat_head") == 0);
    CHECK(materials[1].texture_from_file && strcmp(materials[1].texture_from_file, head_path) == 0);
    CHECK(materials[2].material_name && strcmp(materials[2].material_name, "mat_claw") == 0);
    CHECK(!materials[2].texture_from_file || !materials[2].texture_from_file[0]);
    for (uint32_t i = 0; i < 3; ++i) div_bd_mesh_material_free(&materials[i]);
    const char *red_names[] = {head_path};
    const char *blue_names[] = {"missing.tga", "wing.tga"};
    div_bd_gr2_tex_pack_t *pack = NULL;
    div_bd_texture_t pack_tex = {0};
    uint32_t pack_rank = UINT32_MAX;
    OK(div_bd_gr2_tex_pack_open(material_path, &pack));
    CHECK(pack != NULL);
    OK(div_bd_gr2_tex_pack_match(pack, red_names, 1u, UINT32_MAX, &pack_rank, &pack_tex));
    CHECK(pack_rank == 0u && pack_tex.rgba && pack_tex.rgba[0] == 255 && pack_tex.rgba[2] == 0);
    div_bd_texture_free(&pack_tex);
    OK(div_bd_gr2_tex_pack_match(pack, blue_names, 2u, UINT32_MAX, &pack_rank, &pack_tex));
    CHECK(pack_rank == 3u && pack_tex.rgba && pack_tex.rgba[0] == 0 && pack_tex.rgba[2] == 255);
    div_bd_texture_free(&pack_tex);
    OK(div_bd_gr2_tex_pack_load_index(pack, 0u, &pack_tex));
    CHECK(pack_tex.rgba && pack_tex.rgba[0] == 255 && pack_tex.rgba[2] == 0);
    div_bd_texture_free(&pack_tex);
    div_bd_gr2_tex_pack_close(pack);
    div_bd_texture_t texture = {0};
    head_path[0] = 'a';
    OK(div_bd_gr2_load_texture_by_name_ex_file(material_path, head_path, true, &texture));
    CHECK(texture.rgba[0] == 255 && texture.rgba[2] == 0);
    div_bd_texture_free(&texture);
    char backslash_head_path[sizeof head_path];
    memcpy(backslash_head_path, head_path, sizeof head_path);
    for (char *p = backslash_head_path; *p; ++p)
        if (*p == '/') *p = '\\';
    OK(div_bd_gr2_load_texture_by_name_ex_file(material_path, backslash_head_path, true, &texture));
    CHECK(texture.rgba[0] == 255 && texture.rgba[2] == 0);
    div_bd_texture_free(&texture);
    CHECK(div_bd_gr2_load_texture_by_name_ex_file(material_path, "head.tga", true, &texture) == DIV_ERR_INVALID);
    OK(div_bd_gr2_load_texture_by_name_file(material_path, "wing.tga", &texture));
    CHECK(texture.rgba[2] == 255 && texture.rgba[0] == 0);
    div_bd_texture_free(&texture);
    const char *match_names[] = {"missing.tga", "wing.tga"};
    uint32_t rank = 0;
    OK(div_bd_gr2_load_texture_match_file(material_path, match_names, 2u, UINT32_MAX, &rank, &texture));
    CHECK(rank == 3u && texture.rgba[2] == 255 && texture.rgba[0] == 0);
    div_bd_texture_free(&texture);
    CHECK(div_bd_gr2_load_texture_by_name_file(material_path, "missing.tga", &texture) == DIV_ERR_INVALID);
    div_bd_texture_free(&texture);
    CHECK(remove(material_path) == 0);
    material_path[0] = '\0';
#ifdef _WIN32
    CHECK(_rmdir(material_dir) == 0);
#else
    CHECK(rmdir(material_dir) == 0);
#endif
    material_dir[0] = '\0';
}

static void test_joint_palette(void)
{
    enum { BONE_COUNT = 36 };
    div_bd_mesh_t mesh = {.vertex_count = BONE_COUNT, .index_count = BONE_COUNT,
                          .bone_count = BONE_COUNT};
    mesh.vertices = calloc(mesh.vertex_count, sizeof *mesh.vertices);
    mesh.indices = calloc(mesh.index_count, sizeof *mesh.indices);
    mesh.bones = calloc(mesh.bone_count, sizeof *mesh.bones);
    CHECK(mesh.vertices && mesh.indices && mesh.bones);
    for (uint32_t i = 0; i < BONE_COUNT; ++i) {
        const uint32_t corner = i % 3;
        const uint32_t cluster = i - corner;
        mesh.indices[i] = i;
        mesh.vertices[i] = (div_bd_vertex_t){
            .pos = {(float)(cluster + (corner == 1)), (float)(corner == 2), 0},
            .bone_indices = {i, cluster + (corner + 1) % 3, UINT8_MAX, UINT8_MAX},
            .bone_weights = {.75f, .25f}
        };
        mesh.bones[i].parent_index = -1;
        div_bd_mat4_identity(&mesh.bones[i].inv_bind);
        div_bd_mat4_identity(&mesh.bones[i].local_pose);
    }

    OK(div_bd_partition_joint_palette(&mesh, DIV_BD_MAX_BONES_PER_BATCH));
    CHECK(DIV_BD_MAX_BONES_PER_BATCH == 24);
    CHECK(mesh.batch_count >= 2 && mesh.index_count == BONE_COUNT);
    check_partition(&mesh);
    for (uint32_t b = 0; b < mesh.batch_count; ++b) {
        const div_bd_batch_t *batch = &mesh.batches[b];
        for (uint32_t k = 0; k < batch->index_count; ++k) {
            const uint32_t i = batch->index_offset + k;
            const uint32_t corner = i % 3;
            const div_bd_vertex_t *vertex = &mesh.vertices[mesh.indices[i]];
            CHECK(vertex->bone_weights[0] == .75f && vertex->bone_weights[1] == .25f);
            CHECK(batch->palette[vertex->bone_indices[0]] == i);
            CHECK(batch->palette[vertex->bone_indices[1]] == i - corner + (corner + 1) % 3);
        }
    }
    printf("[PALETTE] %u bones in %" PRIu32 " batches\n", (unsigned)BONE_COUNT, mesh.batch_count);
    div_bd_gr2_free_mesh(&mesh);
}

static const char *const act_subdirs[DIV_BD_ACT_SUBDIR_COUNT] = {
    "Dat", "Dialogs", "Dynamic", "Localizations", "Map", "Music", "Quests", "Voice"
};

static void test_act_staging(void)
{
    div_bd_act_stage_t stage;
    div_sha256_t digests[DIV_BD_ACT_COUNT + 1] = {0};
    char active_root[32] = "";
    div_bd_act_stage_init(&stage);
    CHECK(stage.state == DIV_BD_ACT_STAGE_IDLE && stage.active_act == 0 && stage.pending_act == 0);

    for (uint32_t act = 1; act <= DIV_BD_ACT_COUNT; ++act) {
        char root[32];
        int written = snprintf(root, sizeof root, "Acts/Act%" PRIu32, act);
        CHECK(written > 0 && (size_t)written < sizeof root);
        const uint64_t tick = 10u * act;
        OK(div_bd_act_stage_begin(&stage, act, root, tick));
        CHECK(stage.state == DIV_BD_ACT_STAGE_STAGING && stage.pending_act == act);
        CHECK(stage.dirty && stage.stage_tick == tick && stage.subdir_mask == 0);
        for (unsigned i = 0; i < DIV_BD_ACT_SUBDIR_COUNT; ++i) {
            if (act == 1 && i == DIV_BD_ACT_SUBDIR_COUNT - 1)
                CHECK(div_bd_act_stage_validate(&stage) == DIV_ERR_INVALID);
            OK(div_bd_act_stage_register_subdir(&stage, act_subdirs[i], 1));
        }
        CHECK(div_bd_act_stage_register_subdir(&stage, act_subdirs[0], 99) == DIV_ERR_DUPLICATE);
        CHECK(stage.gr2_count == DIV_BD_ACT_SUBDIR_COUNT);
        CHECK(div_bd_act_stage_commit(&stage, tick) == DIV_ERR_INVALID);
        OK(div_bd_act_stage_validate(&stage));
        CHECK(stage.state == DIV_BD_ACT_STAGE_VALIDATED);
        CHECK(div_bd_act_stage_commit(&stage, tick - 1) == DIV_ERR_INVALID);
        CHECK(stage.active_act == act - 1 && stage.pending_act == act);
        CHECK(strcmp(stage.active_root, active_root) == 0);
        CHECK(memcmp(&stage.last_commit_digest, &digests[act - 1], sizeof digests[0]) == 0);

        const uint64_t commit_tick = tick + act % 2;
        OK(div_bd_act_stage_commit(&stage, commit_tick));
        CHECK(stage.state == DIV_BD_ACT_STAGE_COMMITTED && stage.commit_tick == commit_tick);
        CHECK(stage.active_act == act && !stage.pending_act && !stage.dirty);
        CHECK(strcmp(stage.active_root, root) == 0);
        strcpy(active_root, root);
        digests[act] = stage.last_commit_digest;
        CHECK(memcmp(&digests[act], &stage.stage_digest, sizeof digests[0]) == 0);
        for (uint32_t prev = 0; prev < act; ++prev)
            CHECK(memcmp(&digests[act], &digests[prev], sizeof digests[0]) != 0);

        if (act == 1) {
            OK(div_bd_act_stage_begin(&stage, 2, "Acts/Act2", commit_tick + 1));
            OK(div_bd_act_stage_register_subdir(&stage, "Dat", 7));
            OK(div_bd_act_stage_register_subdir(&stage, "Dialogs", 2));
            div_bd_act_stage_rollback(&stage);
            CHECK(stage.state == DIV_BD_ACT_STAGE_ROLLED_BACK && !stage.dirty);
            CHECK(stage.active_act == 1 && stage.pending_act == 0);
            CHECK(stage.commit_tick == commit_tick && !stage.subdir_mask && !stage.gr2_count);
            CHECK(strcmp(stage.active_root, active_root) == 0);
            CHECK(memcmp(&stage.last_commit_digest, &digests[1], sizeof digests[0]) == 0);
        }
    }
    puts("[ACTS] Acts 1 through 5 committed, partial Act 2 rolled back");
}

static bool non_uniform(const div_framebuffer_t *fb)
{
    for (uint32_t y = 0; y < fb->height; ++y)
        for (uint32_t x = 0; x < fb->width; ++x)
            if (memcmp(fb->rgba, fb->rgba + y * fb->stride_bytes + x * 4, 4) != 0)
                return true;
    return false;
}

static void test_render_and_png(void)
{
    div_bd_actor_draw_t sorted[] = {
        {.archetype = 0, .foot_screen_y = 4}, {.archetype = 1, .foot_screen_y = 2},
        {.archetype = 2, .foot_screen_y = 4}, {.archetype = 3, .foot_screen_y = 2}
    };
    div_bd_render_sort_actors_by_foot_y(sorted, 4);
    CHECK(sorted[0].archetype == 1 && sorted[1].archetype == 3 &&
          sorted[2].archetype == 0 && sorted[3].archetype == 2);

    div_light_grid_t grid = {.width = 2, .height = 2,
        .r = {0, 2, 4, 6}, .g = {2, 4, 6, 8}, .b = {4, 6, 8, 10}};
    float rgb[3];
    div_bd_sample_light_grid(&grid, .5f, .5f, rgb);
    CHECK(fabsf(rgb[0] - 3) < 1e-6f && fabsf(rgb[1] - 5) < 1e-6f &&
          fabsf(rgb[2] - 7) < 1e-6f);
    div_bd_sample_light_grid(&grid, -5, 9, rgb);
    CHECK(rgb[0] == 4 && rgb[1] == 6 && rgb[2] == 8);
    div_bd_sample_light_grid(NULL, 0, 0, rgb);
    CHECK(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 0);

    div_framebuffer_t fb = {0}, masked = {0}, fb_split = {0};
    OK(div_fb_init(&fb, 128, 128));
    OK(div_fb_init(&masked, 128, 128));
    div_fb_clear(&fb, 200, 200, 200, 255);
    div_bd_draw_contact_shadow(&fb, 64, 64, 12, .8f);
    CHECK(fb.rgba[64 * fb.stride_bytes + 64 * 4] < 200 && fb.rgba[0] == 200);

    div_renderer_t renderer = {0};
    div_camera_init(&renderer.camera, 0, 0);
    div_bd_actor_draw_t actor = {.archetype = DIV_BD_CHAR_PALADIN,
                                  .world_x = 1, .world_y = 1};
    div_bd_scene_params_t params = {.actors = &actor, .actor_count = 1,
                                     .ambient_rgb = {1, 1, 1}};
    uint8_t tiles[16];
    memset(tiles, DIV_BD_OCCLUSION_WALL | DIV_BD_OCCLUSION_ROOF, sizeof tiles);
    div_bd_occlusion_mask_t mask = {4, 4, tiles};
    div_fb_clear(&fb, 20, 20, 20, 255);
    div_fb_clear(&masked, 20, 20, 20, 255);
    OK(div_bd_render_hybrid_scene(&renderer, &fb, &params, NULL));
    OK(div_bd_render_hybrid_scene(&renderer, &masked, &params, &mask));
    size_t differences = 0, unchanged = 0;
    for (size_t i = 0; i < fb.capacity_bytes; i += 4) {
        if (memcmp(fb.rgba + i, masked.rgba + i, 4)) ++differences;
        else ++unchanged;
    }
    CHECK(differences > 0 && unchanged > 0);
    div_fb_free(&fb);
    div_fb_free(&masked);

    OK(div_fb_init(&fb, 800, 450));
    OK(div_fb_init(&fb_split, 800, 450));
    OK(div_bd_render_demo_citadel_scene(&fb, DIV_RENDER_MODE_HD2D_ULTRA, false));
    CHECK(non_uniform(&fb));
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = getenv("TEMP");
    if (!tmp || !*tmp) tmp = getenv("TMP");
#ifdef _WIN32
    if (!tmp || !*tmp) tmp = ".";
#else
    bool use_default_tmp = !tmp || !*tmp;
    if (use_default_tmp) tmp = "/tmp";
#endif
#ifdef _WIN32
    size_t path_size = strlen(tmp) + MAX_PATH + 1;
    char *path = malloc(path_size);
    CHECK(path);
    CHECK(GetTempFileNameA(tmp, "bd3", 0, path) != 0);
#else
    size_t path_size = strlen(tmp) + sizeof "/bd_hybrid_3d-XXXXXX";
    char *path = malloc(path_size);
    CHECK(path);
    CHECK(snprintf(path, path_size, "%s/bd_hybrid_3d-XXXXXX", tmp) > 0);
    int temp_fd = mkstemp(path);
#ifndef _WIN32
    if (temp_fd < 0 && use_default_tmp) {
        tmp = ".";
        CHECK(snprintf(path, path_size, "%s/bd_hybrid_3d-XXXXXX", tmp) > 0);
        temp_fd = mkstemp(path);
    }
#endif
    CHECK(temp_fd >= 0);
    CHECK(close(temp_fd) == 0);
#endif
    OK(div_render_write_png_file(&fb, path));
    struct stat st;
    CHECK(stat(path, &st) == 0 && st.st_size > 1000);
    printf("[PNG] path=%s bytes=%jd\n", path, (intmax_t)st.st_size);
#ifdef _WIN32
    CHECK(remove(path) == 0);
#else
    CHECK(unlink(path) == 0);
#endif
    free(path);
    OK(div_bd_render_demo_citadel_scene(&fb_split, DIV_RENDER_MODE_HD2D_ULTRA, true));
    CHECK(non_uniform(&fb_split));
    div_fb_free(&fb_split);
    div_fb_free(&fb);
}

#ifndef _WIN32
typedef struct {
    size_t files, ok, crc_ok, fmt0, fmt1, oodle_files;
} live_counts_t;

static void scan_gr2_dir(const char *dir, live_counts_t *counts)
{
    DIR *stream = opendir(dir);
    CHECK(stream);
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(stream);
        if (entry == NULL) break;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        size_t length = strlen(dir) + strlen(entry->d_name) + 2;
        char *path = malloc(length);
        CHECK(path);
        CHECK(snprintf(path, length, "%s/%s", dir, entry->d_name) > 0);
        struct stat st;
        CHECK(lstat(path, &st) == 0);
        if (S_ISDIR(st.st_mode)) {
            scan_gr2_dir(path, counts);
        } else if (S_ISREG(st.st_mode)) {
            size_t name_len = strlen(entry->d_name);
            if (name_len >= 4 && strcasecmp(entry->d_name + name_len - 4, ".gr2") == 0) {
                ++counts->files;
                CHECK(st.st_size >= 0 && (uintmax_t)st.st_size <= SIZE_MAX);
                size_t size = (size_t)st.st_size;
                uint8_t *bytes = malloc(size ? size : 1);
                CHECK(bytes);
                FILE *input = fopen(path, "rb");
                CHECK(input);
                CHECK(fread(bytes, 1, size, input) == size);
                CHECK(fclose(input) == 0);
                div_bd_gr2_file_t file;
                div_status_t status = div_bd_gr2_parse(bytes, size, &file);
                if (status != DIV_OK) fprintf(stderr, "[LIVE GR2] path=%s status=%" PRId32 "\n", path, status);
                CHECK(status == DIV_OK);
                ++counts->ok;
                if (file.crc32_valid) ++counts->crc_ok;
                bool oodle = false;
                for (uint32_t i = 0; i < file.section_count; ++i) {
                    const div_bd_gr2_section_t *section = &file.sections[i];
                    const uint8_t *view = NULL;
                    size_t view_size = 0;
                    OK(div_bd_gr2_get_section_payload(&file, i, &view, &view_size));
                    CHECK(view_size == section->data_size);
                    if (section->data_size && section->compression == 0) ++counts->fmt0;
                    if (section->data_size && section->compression == 1) {
                        ++counts->fmt1;
                        oodle = true;
                    }
                }
                if (oodle) ++counts->oodle_files;
                free(bytes);
            }
        }
        free(path);
    }
    CHECK(errno == 0);
    CHECK(closedir(stream) == 0);
}
#endif

static void test_live_gr2_scan(void)
{
    const char *live = getenv("DIV_RUN_LIVE_PROBES");
    if (!live || strcmp(live, "1") != 0) {
        puts("[LIVE GR2] skipped (opt-in)");
        return;
    }
#ifdef _WIN32
    puts("[LIVE GR2] skipped (win32)");
    return;
#else
    const char *root = getenv("DIV_TEST_BD_DIR");
    if (!root || !*root) {
        puts("[LIVE GR2] skipped (DIV_TEST_BD_DIR unset)");
        return;
    }
    struct stat st;
    if (stat(root, &st) != 0 && errno == ENOENT) {
        puts("[LIVE GR2] skipped (missing)");
        return;
    }
    CHECK(stat(root, &st) == 0 && S_ISDIR(st.st_mode));
    live_counts_t counts = {0};
    scan_gr2_dir(root, &counts);
    CHECK(counts.files > 0 && counts.ok > 0);
    printf("[LIVE GR2] files=%zu ok=%zu crc_ok=%zu fmt0=%zu fmt1=%zu oodle_files=%zu\n",
           counts.files, counts.ok, counts.crc_ok, counts.fmt0, counts.fmt1, counts.oodle_files);
#endif
}

static void test_textured_mesh_and_ring(void)
{
    div_bd_vertex_t vertices[3] = {
        {.pos = {-1, 0, 0}, .normal = {0, -1, 0}},
        {.pos = {1, 0, 0}, .normal = {0, -1, 0}},
        {.pos = {0, 0, 2}, .normal = {0, -1, 0}}
    };
    uint32_t indices[] = {0, 1, 2};
    div_bd_mesh_t mesh = {.vertices = vertices, .vertex_count = 3, .indices = indices, .index_count = 3};
    uint8_t texels[16] = {255,0,0,255, 255,0,0,255, 255,0,0,255, 255,0,0,255};
    div_bd_texture_t tex = {.width = 2, .height = 2, .rgba = texels, .rgba_size = sizeof(texels)};
    div_bd_mesh_blit_t params = {.foot_screen_x = 16, .foot_screen_y = 25, .scale = 10, .tint_rgba = 0xffffffffu};
    uint8_t fb[32 * 32 * 4] = {0}; float depth[32 * 32];
    for (size_t i = 0; i < 32 * 32; ++i) depth[i] = -INFINITY;
    div_bd_blit_textured_mesh(fb, 32, 32, 32 * 4, depth, &mesh, &tex, &params);
    const uint8_t *center = fb + (16 * 32 + 16) * 4;
    CHECK(center[0] > 100 && center[1] == 0 && center[2] == 0 && center[3] == 255);
    CHECK(isfinite(depth[16 * 32 + 16]));
    memset(fb, 0, sizeof(fb));
    div_bd_draw_actor_ground_fx(fb, 32, 32, 32 * 4, 16, 16, 9, 0x0000ff);
    bool blue = false;
    for (size_t i = 0; i < 32 * 32; ++i) if (fb[i * 4 + 2] > 100 && fb[i * 4] == 0) blue = true;
    CHECK(blue);
}

int main(void)
{
    test_textured_mesh_and_ring();
    test_gr2();
    test_gr2_real_oodle0();
    test_gr2_batch_helper_filter();
    test_gr2_material_texture_names();
    test_joint_palette();
    test_act_staging();
    test_render_and_png();
    test_live_gr2_scan();
    puts("ALL BD ACTS & GR2 3D TESTS PASSED");
    return 0;
}
