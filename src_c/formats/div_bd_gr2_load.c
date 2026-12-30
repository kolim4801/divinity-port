/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/bd3d.h"

#include <ctype.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { END, INLINE, REFERENCE, REFERENCE_TO_ARRAY, ARRAY_OF_REFERENCES,
       VARIANT_REFERENCE, UNSUPPORTED, REFERENCE_TO_VARIANT_ARRAY, STRING,
       TRANSFORM, REAL32, INT8, UINT8, BINORMAL_INT8, NORMAL_UINT8, INT16,
       UINT16, BINORMAL_INT16, NORMAL_UINT16, INT32, UINT32, REAL16 };
typedef struct { uint32_t sec; uint64_t off; } ref_t;
typedef struct { const uint8_t *data; uint32_t size; } section_t;
typedef struct { uint64_t key; ref_t target; } fix_t;
typedef struct {
    uint8_t *bytes; char *texture_names; section_t sections[DIV_BD_GR2_MAX_SECTIONS];
    uint8_t *decompressed[DIV_BD_GR2_MAX_SECTIONS];
    uint32_t count; fix_t *fix; size_t nfix; jmp_buf *error;
    div_status_t status; div_bd_mesh_t mesh; div_bd_texture_t texture;
    div_bd_gr2_skeleton_t skeleton; div_bd_gr2_anim_t anim;
} reader_t;
typedef struct { ref_t type, data; } object_t;
typedef struct { const char *name; uint32_t kind, width; uint64_t unit; ref_t type, data; } field_t;
typedef struct { uint32_t kind, count; ref_t type, data; } array_t;
struct div_bd_gr2_tex_pack { reader_t r; array_t textures; };
static const ref_t nil = {UINT32_MAX, 0};
static void fail(reader_t *r, div_status_t status) { r->status = status; longjmp(*r->error, 1); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static ref_t add(ref_t r, uint64_t n) { r.off += n; return r; }
static bool present(ref_t r) { return r.sec != UINT32_MAX; }
static const uint8_t *span(reader_t *r, ref_t p, uint64_t n)
{
    if (p.sec >= r->count || p.off > r->sections[p.sec].size || n > r->sections[p.sec].size - p.off)
        fail(r, DIV_ERR_BOUNDS);
    return r->sections[p.sec].data ? r->sections[p.sec].data + p.off : NULL;
}
static int cmp_fix(const void *a, const void *b)
{
    uint64_t x = ((const fix_t *)a)->key, y = ((const fix_t *)b)->key;
    return (x > y) - (x < y);
}
static ref_t pointer(reader_t *r, ref_t p)
{
    (void)span(r, p, 4);
    fix_t key = {.key = (uint64_t)p.sec << 32 | p.off};
    const fix_t *f = bsearch(&key, r->fix, r->nfix, sizeof *r->fix, cmp_fix);
    return f ? f->target : nil;
}
static const char *str(reader_t *r, ref_t p)
{
    if (!present(p)) return NULL;
    const uint8_t *s = span(r, p, 1);
    if (!memchr(s, 0, r->sections[p.sec].size - p.off)) fail(r, DIV_ERR_INVALID);
    return (const char *)s;
}
static const uint8_t *file_span(reader_t *r, uint32_t off, uint64_t n, uint32_t header, uint32_t total)
{
    if (off > total || n > total - off || (n && off < header)) fail(r, DIV_ERR_BOUNDS);
    return r->bytes + off;
}
static object_t load(reader_t *r, const char *path)
{
    static const uint8_t magic[16] = {0xb8,0x67,0xb0,0xca,0xf8,0x6d,0xb1,0x0f,0x84,0x72,0x8c,0x7e,0x5e,0x19,0x00,0x1e};
    FILE *f = fopen(path, "rb");
    if (!f) fail(r, DIV_ERR_INVALID);
    if (fseek(f, 0, SEEK_END)) { fclose(f); fail(r, DIV_ERR_INVALID); }
    long length = ftell(f);
    if (length < 88 || (uint64_t)length > SIZE_MAX || fseek(f, 0, SEEK_SET)) { fclose(f); fail(r, DIV_ERR_INVALID); }
    r->bytes = malloc((size_t)length);
    if (!r->bytes) { fclose(f); fail(r, DIV_ERR_INTERNAL); }
    size_t read = fread(r->bytes, 1, (size_t)length, f);
    int closed = fclose(f);
    if (read != (size_t)length || closed) fail(r, DIV_ERR_INVALID);
    const uint8_t *p = r->bytes;
    if (memcmp(p, magic, 16) || le32(p+20) || le32(p+32) != 6) fail(r, DIV_ERR_INVALID);
    uint32_t header=le32(p+16), total=le32(p+36), table_off=le32(p+44);
    r->count=le32(p+48);
    object_t root={{le32(p+52),le32(p+56)},{le32(p+60),le32(p+64)}};
    if (!r->count || r->count > DIV_BD_GR2_MAX_SECTIONS || table_off < 56 ||
        32u+(uint64_t)table_off+(uint64_t)r->count*44 > header || header > total || total > (uint64_t)length)
        fail(r, DIV_ERR_BOUNDS);
    const uint8_t *table=p+32+table_off;
    uint64_t count=0;
    for (uint32_t i=0;i<r->count;i++) {
        p=table+(size_t)i*44;
        uint32_t comp=le32(p);
        if (comp==DIV_BD_GR2_FMT_NONE) {
            if (le32(p+8)!=le32(p+12)) fail(r,DIV_ERR_INVALID);
            r->sections[i]=(section_t){file_span(r,le32(p+4),le32(p+8),header,total),le32(p+8)};
        } else if (comp==DIV_BD_GR2_FMT_OODLE0) {
            uint32_t data_off=le32(p+4), data_sz=le32(p+8), exp_sz=le32(p+12);
            uint32_t first_16=le32(p+20), first_8=le32(p+24);
            const uint8_t *raw=file_span(r,data_off,data_sz,header,total);
            if (exp_sz>(64u<<20)) fail(r,DIV_ERR_BOUNDS);
            if (!exp_sz) {
                if (data_sz) fail(r,DIV_ERR_INVALID);
                r->sections[i]=(section_t){NULL,0};
            } else {
                uint8_t *dec=malloc(exp_sz);
                if (!dec) fail(r,DIV_ERR_INTERNAL);
                r->decompressed[i]=dec;
                div_bd_gr2_section_t sec={.compression=comp,.data_offset=data_off,
                    .data_size=data_sz,.expanded_size=exp_sz,.first_16bit=first_16,
                    .first_8bit=first_8,.raw_data=raw,.raw_len=data_sz,.compressed=true};
                div_status_t ds=div_bd_gr2_decode_oodle0_bounded(&sec,dec,exp_sz);
                if (ds!=DIV_OK) fail(r,ds);
                r->sections[i]=(section_t){dec,exp_sz};
            }
        } else fail(r,DIV_ERR_UNSUPPORTED);
        (void)file_span(r,le32(p+28),(uint64_t)le32(p+32)*12,header,total);
        (void)file_span(r,le32(p+36),(uint64_t)le32(p+40)*16,header,total);
        count += le32(p+32);
    }
    if (count > SIZE_MAX/sizeof *r->fix) fail(r,DIV_ERR_BOUNDS);
    r->nfix=(size_t)count; r->fix=calloc(r->nfix ? r->nfix : 1,sizeof *r->fix);
    if (!r->fix) fail(r,DIV_ERR_INTERNAL);
    size_t k=0;
    for (uint32_t i=0;i<r->count;i++) {
        p=table+(size_t)i*44; uint32_t n=le32(p+32); const uint8_t *q=r->bytes+le32(p+28);
        for (uint32_t j=0;j<n;j++,q+=12) {
            ref_t from={i,le32(q)}, to={le32(q+4),le32(q+8)};
            (void)span(r,from,4);
            if (to.sec >= r->count || to.off > r->sections[to.sec].size) fail(r,DIV_ERR_BOUNDS);
            r->fix[k++]=(fix_t){(uint64_t)i<<32 | from.off,to};
        }
    }
    qsort(r->fix,r->nfix,sizeof *r->fix,cmp_fix);
    for (size_t i=1;i<r->nfix;i++) if (r->fix[i-1].key==r->fix[i].key) fail(r,DIV_ERR_INVALID);
    (void)span(r,root.type,32); (void)span(r,root.data,1); return root;
}
static uint64_t type_size(reader_t *, ref_t, unsigned);
static bool member(reader_t *r, ref_t type, field_t *f, unsigned depth)
{
    static const uint8_t sizes[]={[REFERENCE]=4,[REFERENCE_TO_ARRAY]=8,[ARRAY_OF_REFERENCES]=8,
        [VARIANT_REFERENCE]=8,[REFERENCE_TO_VARIANT_ARRAY]=12,[STRING]=4,[TRANSFORM]=68,
        [REAL32]=4,[INT8]=1,[UINT8]=1,[BINORMAL_INT8]=1,[NORMAL_UINT8]=1,
        [INT16]=2,[UINT16]=2,[BINORMAL_INT16]=2,[NORMAL_UINT16]=2,[INT32]=4,[UINT32]=4,[REAL16]=2};
    const uint8_t *p=span(r,type,32); f->kind=le32(p);
    if (!f->kind) return false;
    if (f->kind >= sizeof sizes || f->kind==UNSUPPORTED) fail(r,DIV_ERR_INVALID);
    f->name=str(r,pointer(r,add(type,4))); f->type=pointer(r,add(type,8)); f->width=le32(p+12);
    if (!f->name || f->width>INT32_MAX) fail(r,DIV_ERR_INVALID);
    if (!f->width) f->width=1;
    f->unit=f->kind==INLINE ? type_size(r,f->type,depth+1) : sizes[f->kind];
    if (!f->unit || f->unit>UINT32_MAX/f->width) fail(r,DIV_ERR_INVALID);
    return true;
}
static uint64_t type_size(reader_t *r, ref_t t, unsigned depth)
{
    if (depth>32) fail(r,DIV_ERR_INVALID);
    uint64_t size=0; field_t f;
    while (member(r,t,&f,depth)) { size+=f.unit*f.width; if (size>UINT32_MAX) fail(r,DIV_ERR_INVALID); t=add(t,32); }
    return size;
}
static field_t field(reader_t *r, object_t o, const char *name)
{
    field_t f;
    while (member(r,o.type,&f,0)) {
        f.data=o.data; uint64_t n=f.unit*f.width; (void)span(r,f.data,n);
        if (!strcmp(f.name,name)) return f;
        o.type=add(o.type,32); o.data=add(o.data,n);
    }
    return (field_t){0};
}
static array_t array(reader_t *r, object_t o, const char *name)
{
    field_t f=field(r,o,name); array_t a={0};
    if (f.kind!=REFERENCE_TO_ARRAY && f.kind!=ARRAY_OF_REFERENCES && f.kind!=REFERENCE_TO_VARIANT_ARRAY) return a;
    ref_t c=add(f.data,f.kind==REFERENCE_TO_VARIANT_ARRAY ? 4 : 0);
    a=(array_t){f.kind,le32(span(r,c,4)),f.kind==REFERENCE_TO_VARIANT_ARRAY ? pointer(r,f.data) : f.type,pointer(r,add(c,4))};
    if (a.count>INT32_MAX || (a.count && (!present(a.data)||!present(a.type)))) fail(r,DIV_ERR_INVALID);
    return a;
}
static uint64_t stride(reader_t *r, array_t a)
{
    if (!a.count) return 0;
    uint64_t n=a.kind==ARRAY_OF_REFERENCES ? 4 : type_size(r,a.type,0);
    if (!n) fail(r,DIV_ERR_INVALID);
    (void)span(r,a.data,n*a.count); return n;
}
static object_t item(reader_t *r, array_t a, uint32_t i)
{
    if (i>=a.count) fail(r,DIV_ERR_BOUNDS);
    ref_t p=add(a.data,stride(r,a)*i);
    object_t o={a.type,a.kind==ARRAY_OF_REFERENCES ? pointer(r,p) : p};
    if (!present(o.data)) fail(r,DIV_ERR_INVALID);
    return o;
}
static object_t target(reader_t *r, object_t o, const char *name)
{
    field_t f=field(r,o,name);
    if (f.kind==INLINE) return (object_t){f.type,f.data};
    if (f.kind!=REFERENCE && f.kind!=VARIANT_REFERENCE) fail(r,DIV_ERR_INVALID);
    object_t result={f.kind==VARIANT_REFERENCE ? pointer(r,f.data) : f.type,
                     pointer(r,add(f.data,f.kind==VARIANT_REFERENCE ? 4 : 0))};
    if (!present(result.type)||!present(result.data)) fail(r,DIV_ERR_INVALID);
    return result;
}
static uint32_t number(reader_t *r, field_t f, uint32_t i)
{
    if (i>=f.width || (f.kind!=INT32 && f.kind!=UINT32 && f.kind!=UINT8 && f.kind!=INT8 && f.kind!=UINT16 && f.kind!=INT16)) fail(r,DIV_ERR_INVALID);
    const uint8_t *p=span(r,add(f.data,f.unit*i),f.unit);
    return f.unit==1 ? p[0] : f.unit==2 ? (uint32_t)p[0]|(uint32_t)p[1]<<8 : le32(p);
}
static float real(reader_t *r, ref_t p)
{
    uint32_t bits=le32(span(r,p,4)); float v; memcpy(&v,&bits,4);
    if (!isfinite(v)) fail(r,DIV_ERR_INVALID);
    return v;
}
static unsigned char ascii_lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}
static bool same_name(const char *a, const char *b)
{
    while (*a && *b)
        if (ascii_lower((unsigned char)*a++) != ascii_lower((unsigned char)*b++)) return false;
    return *a==*b;
}
static unsigned char norm_tex_char(unsigned char c)
{
    return c == '\\' ? '/' : ascii_lower(c);
}
static bool same_tex_path(const char *a, const char *b)
{
    while (*a && *b)
        if (norm_tex_char((unsigned char)*a++) != norm_tex_char((unsigned char)*b++)) return false;
    return *a == *b;
}
static bool ascii_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static bool normalize_tex_basename(const char *s, char *out, size_t cap)
{
    const char *base = s, *dot = NULL;
    for (; *s; ++s) {
        if (*s == '/' || *s == '\\') { base = s + 1; dot = NULL; }
        else if (*s == '.') dot = s;
    }
    while (base < s && ascii_space(*base)) ++base;
    while (s > base && ascii_space(s[-1])) --s;
    if (!dot) dot = s;
    const char *stem_end = dot;
    while (stem_end > base && ascii_space(stem_end[-1])) --stem_end;
    size_t len = (size_t)(stem_end - base) + (size_t)(s - dot);
    if (!len || len >= cap) return false;
    while (base < stem_end) *out++ = (char)ascii_lower((unsigned char)*base++);
    while (dot < s) *out++ = (char)ascii_lower((unsigned char)*dot++);
    *out = '\0';
    return true;
}
static const char *string_field(reader_t *r, object_t o, const char *key)
{
    field_t f=field(r,o,key);
    return f.kind==STRING ? str(r,pointer(r,f.data)) : NULL;
}
static void cleanup(reader_t *r) { for (size_t i=0;i<DIV_BD_GR2_MAX_SECTIONS;i++) free(r->decompressed[i]); free(r->texture_names); free(r->fix); free(r->bytes); }
void div_bd_texture_free(div_bd_texture_t *tex) { if (tex) { free(tex->rgba); memset(tex,0,sizeof *tex); } }
void div_bd_mesh_material_free(div_bd_mesh_material_t *mat)
{
    if (mat) {
        free(mat->material_name);
        free(mat->texture_from_file);
        memset(mat, 0, sizeof *mat);
    }
}

static void decode_texture_obj(reader_t *r, object_t t)
{
    object_t image=item(r,array(r,t,"Images"),0), mip=item(r,array(r,image,"MIPLevels"),0);
    object_t layout=target(r,t,"Layout");
    uint32_t w=number(r,field(r,t,"Width"),0), h=number(r,field(r,t,"Height"),0);
    if (!w || !h || w>4096 || h>4096 || number(r,field(r,layout,"BytesPerPixel"),0)!=2) fail(r,DIV_ERR_INVALID);
    field_t bits=field(r,layout,"BitsForComponent"), shifts=field(r,layout,"ShiftForComponent");
    uint32_t b[4],s[4]; for (unsigned i=0;i<4;i++) { b[i]=number(r,bits,i); s[i]=number(r,shifts,i); }
    if (b[0]==5 && b[1]==6 && b[2]==5 && !s[0] && !s[1] && !s[2]) { s[1]=5; s[2]=11; }
    uint32_t mask=0;
    for (unsigned i=0;i<4;i++) {
        if (b[i]>8 || s[i]>16 || b[i]+s[i]>16 || (i<3 && !b[i])) fail(r,DIV_ERR_INVALID);
        uint32_t m=b[i] ? ((1u<<b[i])-1u)<<s[i] : 0;
        if (mask&m) fail(r,DIV_ERR_INVALID);
        mask|=m;
    }
    array_t a=array(r,mip,"PixelBytes"); if (!a.count) a=array(r,mip,"Pixels");
    if (a.count!=(uint64_t)w*h*2 || stride(r,a)!=1) fail(r,DIV_ERR_INVALID);
    const uint8_t *p=span(r,a.data,a.count); size_t n=(size_t)w*h;
    r->texture=(div_bd_texture_t){w,h,malloc(n*4),n*4}; if (!r->texture.rgba) fail(r,DIV_ERR_INTERNAL);
    for (size_t i=0;i<n;i++) {
        uint32_t pixel=(uint32_t)p[2*i]|(uint32_t)p[2*i+1]<<8;
        for (unsigned c=0;c<4;c++) {
            uint32_t v=b[c] ? (pixel>>s[c])&((1u<<b[c])-1u) : 0;
            r->texture.rgba[4*i+c]=(uint8_t)(b[c] ? (b[c]>=4 ? ((v << (8-b[c])) | (v >> (2*b[c]-8))) : (v*255u/((1u<<b[c])-1u))) : (c==3 ? 255 : 0));
        }
    }
}

static bool try_get_tex_entry_isolated(reader_t *r, array_t textures, uint32_t i,
                                       object_t *out_obj, const char **out_from)
{
    jmp_buf *saved = r->error, inner;
    r->error = &inner;
    if (setjmp(inner)) {
        r->error = saved;
        return false;
    }
    *out_obj = item(r, textures, i);
    *out_from = string_field(r, *out_obj, "FromFileName");
    r->error = saved;
    return true;
}

static bool try_decode_texture_isolated(reader_t *r, object_t tex_obj)
{
    jmp_buf *saved = r->error;
    jmp_buf inner;
    r->error = &inner;
    if (setjmp(inner)) {
        div_bd_texture_free(&r->texture);
        r->error = saved;
        return false;
    }
    decode_texture_obj(r, tex_obj);
    r->error = saved;
    return true;
}

static bool match_texture(reader_t *r, array_t textures, const char *const *names,
                          uint32_t name_count, uint32_t max_rank, uint32_t *out_rank)
{
    for (uint32_t ni = 0; ni < name_count; ++ni) {
        if (!names[ni] || !*names[ni]) continue;
        uint32_t rank = ni * 2u;
        if (rank >= max_rank) break;
        for (uint32_t i = 0; i < textures.count; ++i) {
            object_t obj;
            const char *from;
            if (!try_get_tex_entry_isolated(r, textures, i, &obj, &from)) continue;
            if (from && same_tex_path(from, names[ni]) &&
                try_decode_texture_isolated(r, obj)) {
                *out_rank = rank; return true;
            }
        }
        ++rank;
        if (rank >= max_rank) continue;
        size_t len = strlen(names[ni]);
        if (len >= SIZE_MAX / 2) fail(r, DIV_ERR_BOUNDS);
        size_t cap = len + 1;
        free(r->texture_names);
        r->texture_names = malloc(2 * cap);
        if (!r->texture_names) fail(r, DIV_ERR_INTERNAL);
        char *query = r->texture_names, *candidate = query + cap;
        if (normalize_tex_basename(names[ni], query, cap)) {
            for (uint32_t i = 0; i < textures.count; ++i) {
                object_t obj;
                const char *from;
                if (!try_get_tex_entry_isolated(r, textures, i, &obj, &from)) continue;
                if (from && normalize_tex_basename(from, candidate, cap) &&
                    !strcmp(candidate, query) && try_decode_texture_isolated(r, obj)) {
                    *out_rank = rank; return true;
                }
            }
        }
    }
    return false;
}

div_status_t div_bd_gr2_tex_pack_open(const char *path, div_bd_gr2_tex_pack_t **out_pack)
{
    if (out_pack) *out_pack = NULL;
    if (!path || !out_pack) return DIV_ERR_INVALID;
    div_bd_gr2_tex_pack_t *pack = calloc(1, sizeof *pack);
    if (!pack) return DIV_ERR_INTERNAL;
    jmp_buf err;
    pack->r.error = &err;
    if (setjmp(err)) {
        div_status_t status = pack->r.status;
        pack->r.error = NULL;
        div_bd_gr2_tex_pack_close(pack);
        return status;
    }
    object_t root = load(&pack->r, path);
    pack->textures = array(&pack->r, root, "Textures");
    pack->r.error = NULL;
    *out_pack = pack;
    return DIV_OK;
}

void div_bd_gr2_tex_pack_close(div_bd_gr2_tex_pack_t *pack)
{
    if (!pack) return;
    div_bd_texture_free(&pack->r.texture);
    cleanup(&pack->r);
    free(pack);
}

div_status_t div_bd_gr2_tex_pack_load_index(div_bd_gr2_tex_pack_t *pack,
                                            uint32_t texture_index, div_bd_texture_t *out_tex)
{
    if (out_tex) *out_tex = (div_bd_texture_t){0};
    if (!pack || !out_tex) return DIV_ERR_INVALID;
    jmp_buf err;
    pack->r.error = &err;
    if (setjmp(err)) {
        pack->r.error = NULL;
        div_bd_texture_free(&pack->r.texture);
        return pack->r.status;
    }
    decode_texture_obj(&pack->r, item(&pack->r, pack->textures, texture_index));
    *out_tex = pack->r.texture;
    pack->r.texture = (div_bd_texture_t){0};
    pack->r.error = NULL;
    return DIV_OK;
}

div_status_t div_bd_gr2_tex_pack_match(div_bd_gr2_tex_pack_t *pack,
                                       const char *const *names, uint32_t name_count,
                                       uint32_t max_rank, uint32_t *out_rank,
                                       div_bd_texture_t *out_tex)
{
    if (out_tex) *out_tex = (div_bd_texture_t){0};
    if (!pack || (!names && name_count) || !out_rank || !out_tex) return DIV_ERR_INVALID;
    if (name_count > UINT32_MAX / 2u) return DIV_ERR_BOUNDS;
    jmp_buf err;
    pack->r.error = &err;
    if (setjmp(err)) {
        pack->r.error = NULL;
        div_bd_texture_free(&pack->r.texture);
        return pack->r.status;
    }
    bool matched = match_texture(&pack->r, pack->textures, names, name_count, max_rank, out_rank);
    pack->r.error = NULL;
    if (!matched) return DIV_ERR_INVALID;
    *out_tex = pack->r.texture;
    pack->r.texture = (div_bd_texture_t){0};
    return DIV_OK;
}

static div_status_t load_texture_file(const char *path, uint32_t texture_index,
                                      const char *texture_name, bool exact_only,
                                      div_bd_texture_t *out_tex)
{
    *out_tex = (div_bd_texture_t){0};
    div_bd_gr2_tex_pack_t *pack;
    div_status_t status = div_bd_gr2_tex_pack_open(path, &pack);
    if (status != DIV_OK) return status;
    if (texture_name) {
        uint32_t rank;
        status = div_bd_gr2_tex_pack_match(pack, &texture_name, 1u, exact_only ? 1u : 2u, &rank, out_tex);
    } else {
        status = div_bd_gr2_tex_pack_load_index(pack, texture_index, out_tex);
    }
    div_bd_gr2_tex_pack_close(pack);
    return status;
}

div_status_t div_bd_gr2_load_texture_file(const char *path, uint32_t texture_index, div_bd_texture_t *out_tex)
{
    if (!path || !out_tex) return DIV_ERR_INVALID;
    return load_texture_file(path, texture_index, NULL, false, out_tex);
}

div_status_t div_bd_gr2_load_texture_by_name_file(const char *path, const char *texture_name,
                                                 div_bd_texture_t *out_tex)
{
    return div_bd_gr2_load_texture_by_name_ex_file(path, texture_name, false, out_tex);
}

div_status_t div_bd_gr2_load_texture_by_name_ex_file(const char *path, const char *texture_name,
                                                    bool exact_only, div_bd_texture_t *out_tex)
{
    if (!path || !texture_name || !*texture_name || !out_tex) return DIV_ERR_INVALID;
    return load_texture_file(path, 0, texture_name, exact_only, out_tex);
}

div_status_t div_bd_gr2_load_texture_match_file(const char *path, const char *const *names,
                                               uint32_t name_count, uint32_t max_rank,
                                               uint32_t *out_rank, div_bd_texture_t *out_tex)
{
    if (out_tex) *out_tex = (div_bd_texture_t){0};
    if (!path || (!names && name_count) || !out_rank || !out_tex) return DIV_ERR_INVALID;
    if (name_count > UINT32_MAX / 2u) return DIV_ERR_BOUNDS;
    div_bd_gr2_tex_pack_t *pack;
    div_status_t status = div_bd_gr2_tex_pack_open(path, &pack);
    if (status != DIV_OK) return status;
    status = div_bd_gr2_tex_pack_match(pack, names, name_count, max_rank, out_rank, out_tex);
    div_bd_gr2_tex_pack_close(pack);
    return status;
}


static bool optional_reference(reader_t *r, object_t o, const char *key, object_t *out)
{
    field_t f = field(r, o, key);
    if (f.kind != REFERENCE && f.kind != VARIANT_REFERENCE) return false;
    bool variant = f.kind == VARIANT_REFERENCE;
    *out = (object_t){variant ? pointer(r, f.data) : f.type,
                      pointer(r, add(f.data, variant ? 4 : 0))};
    return present(out->type) && present(out->data);
}

static const char *material_texture_name(reader_t *r, object_t material)
{
    object_t texture;
    return optional_reference(r, material, "Texture", &texture) ?
        string_field(r, texture, "FromFileName") : NULL;
}

static char *dup_string(const char *src)
{
    if (!src) return NULL;
    size_t len = strlen(src) + 1;
    char *copy = malloc(len);
    if (copy) memcpy(copy, src, len);
    return copy;
}

static void extract_material(reader_t *r, object_t mesh, div_bd_mesh_material_t *mat)
{
    array_t bindings = array(r, mesh, "MaterialBindings");
    const char *best_tex = NULL, *best_mat = NULL, *first_mat = NULL;
    unsigned best_rank = 0;
    for (uint32_t i = 0; i < bindings.count; ++i) {
        object_t material;
        if (!optional_reference(r, item(r, bindings, i), "Material", &material)) continue;
        const char *name = string_field(r, material, "Name");
        if (!first_mat && name && *name) first_mat = name;
        array_t maps = array(r, material, "Maps");
        for (uint32_t j = 0; j < maps.count && best_rank < 3; ++j) {
            object_t map = item(r, maps, j), mapped_material;
            const char *usage = string_field(r, map, "Usage");
            unsigned rank = usage && same_name(usage, "Diffuse Color") ? 3 :
                            (!usage || !*usage) ? 1 : 0;
            if (rank <= best_rank || !optional_reference(r, map, "Material", &mapped_material)) continue;
            const char *tex = material_texture_name(r, mapped_material);
            if (tex && *tex) { best_tex = tex; best_mat = name; best_rank = rank; }
        }
        if (best_rank < 2) {
            const char *tex = material_texture_name(r, material);
            if (tex && *tex) { best_tex = tex; best_mat = name; best_rank = 2; }
        }
        if (best_rank == 3) break;
    }
    const char *chosen_mat = best_tex ? best_mat : first_mat;
    mat->material_name = dup_string(chosen_mat);
    mat->texture_from_file = dup_string(best_tex);
    if ((chosen_mat && !mat->material_name) || (best_tex && !mat->texture_from_file)) {
        div_bd_mesh_material_free(mat);
        fail(r, DIV_ERR_INTERNAL);
    }
}

static bool try_extract_material_isolated(reader_t *r, array_t meshes, uint32_t ordinal,
                                          div_bd_mesh_material_t *out_mat)
{
    jmp_buf *saved = r->error, inner;
    r->error = &inner;
    if (setjmp(inner)) {
        div_bd_mesh_material_free(out_mat);
        r->error = saved;
        return false;
    }
    extract_material(r, item(r, meshes, ordinal), out_mat);
    r->error = saved;
    return true;
}

div_status_t div_bd_gr2_load_mesh_materials_file(const char *path, const uint32_t *mesh_ordinals,
                                                uint32_t count, div_bd_mesh_material_t *out_mats)
{
    if (!path || (count && (!mesh_ordinals || !out_mats))) return DIV_ERR_INVALID;
    for (uint32_t k = 0; k < count; ++k) out_mats[k] = (div_bd_mesh_material_t){0};
    if (!count) return DIV_OK;
    reader_t *r = calloc(1, sizeof *r);
    if (!r) return DIV_ERR_INTERNAL;
    jmp_buf err; r->error = &err;
    if (setjmp(err)) {
        div_status_t status = r->status;
        for (uint32_t j = 0; j < count; ++j) div_bd_mesh_material_free(&out_mats[j]);
        cleanup(r); free(r); return status;
    }
    object_t root = load(r, path);
    array_t meshes = array(r, root, "Meshes");
    bool any_ok = false, any_err = false;
    div_status_t first_err = DIV_ERR_INVALID;
    for (uint32_t k = 0; k < count; ++k) {
        r->status = DIV_OK;
        if (try_extract_material_isolated(r, meshes, mesh_ordinals[k], &out_mats[k])) {
            any_ok = true;
        } else if (r->status == DIV_ERR_INTERNAL) {
            fail(r, DIV_ERR_INTERNAL);
        } else if (!any_err) {
            any_err = true;
            first_err = r->status != DIV_OK ? r->status : DIV_ERR_INVALID;
        }
    }
    cleanup(r); free(r); return (!count || any_ok) ? DIV_OK : first_err;
}

div_status_t div_bd_gr2_load_mesh_material_file(const char *path, uint32_t mesh_index,
                                              div_bd_mesh_material_t *out_mat)
{
    return div_bd_gr2_load_mesh_materials_file(path, &mesh_index, 1u, out_mat);
}

static void extract_mesh(reader_t *r, object_t mesh, const char *name)
{
    if (name) { size_t n=strlen(name); if (n>=sizeof r->mesh.name) n=sizeof r->mesh.name-1; memcpy(r->mesh.name,name,n); }
    array_t bindings=array(r,mesh,"BoneBindings");
    if (bindings.count) {
        r->mesh.bone_binding_names=calloc(bindings.count,sizeof *r->mesh.bone_binding_names);
        if (!r->mesh.bone_binding_names) fail(r,DIV_ERR_INTERNAL);
        r->mesh.bone_binding_count=bindings.count;
        for (uint32_t i=0;i<bindings.count;i++) {
            field_t f=field(r,item(r,bindings,i),"BoneName");
            const char *n=f.kind==STRING ? str(r,pointer(r,f.data)) : NULL;
            if (n) snprintf(r->mesh.bone_binding_names[i],64,"%s",n);
        }
    }
    object_t vd=target(r,mesh,"PrimaryVertexData"), topology=target(r,mesh,"PrimaryTopology");
    array_t vertices=array(r,vd,"Vertices"), indices=array(r,topology,"Indices");
    if (!indices.count) indices=array(r,topology,"Indices16");
    uint64_t vs=stride(r,vertices), is=stride(r,indices);
    if (!vertices.count || !indices.count || indices.count%3 || (is!=2 && is!=4) || vertices.kind==ARRAY_OF_REFERENCES || indices.kind==ARRAY_OF_REFERENCES) fail(r,DIV_ERR_INVALID);
    object_t first={vertices.type,vertices.data};
    field_t pos=field(r,first,"Position"), normal=field(r,first,"Normal"), uv=field(r,first,"TextureCoordinates0");
    field_t weights=field(r,first,"BoneWeights"), bi=field(r,first,"BoneIndices");
    if ((weights.kind && (weights.kind!=NORMAL_UINT8 || weights.width!=4)) ||
        (bi.kind && (bi.kind!=UINT8 || bi.width!=4))) fail(r,DIV_ERR_INVALID);
    if (pos.kind!=REAL32 || pos.width!=3 || (normal.kind && (normal.kind!=REAL32 || normal.width!=3)) || (uv.kind && (uv.kind!=REAL32 || uv.width!=2))) fail(r,DIV_ERR_INVALID);
    if ((uint64_t)vertices.count*sizeof *r->mesh.vertices>SIZE_MAX || (uint64_t)indices.count*sizeof *r->mesh.indices>SIZE_MAX) fail(r,DIV_ERR_BOUNDS);
    r->mesh.vertex_count=vertices.count; r->mesh.index_count=indices.count;
    r->mesh.vertices=calloc(vertices.count,sizeof *r->mesh.vertices); r->mesh.indices=calloc(indices.count,sizeof *r->mesh.indices);
    if (!r->mesh.vertices || !r->mesh.indices) fail(r,DIV_ERR_INTERNAL);
    float radius=0;
    for (uint32_t i=0;i<vertices.count;i++) {
        div_bd_vertex_t *v=&r->mesh.vertices[i]; ref_t p=add(pos.data,vs*i);
        v->pos=(div_bd_vec3_t){real(r,p),real(r,add(p,4)),real(r,add(p,8))};
        if (normal.kind) { p=add(normal.data,vs*i); v->normal=(div_bd_vec3_t){real(r,p),real(r,add(p,4)),real(r,add(p,8))}; }
        if (uv.kind) { p=add(uv.data,vs*i); v->u=real(r,p); v->v=real(r,add(p,4)); }
        v->color_rgba=UINT32_MAX; v->bone_weights[0]=1.0f;
        if (weights.kind) { const uint8_t *q=span(r,add(weights.data,vs*i),4); for (unsigned j=0;j<4;j++) v->bone_weights[j]=q[j]/255.0f; }
        if (bi.kind) { const uint8_t *q=span(r,add(bi.data,vs*i),4); memcpy(v->bone_indices,q,4); }
        if (!i) r->mesh.bounds_min=r->mesh.bounds_max=v->pos;
        r->mesh.bounds_min.x=fminf(r->mesh.bounds_min.x,v->pos.x); r->mesh.bounds_min.y=fminf(r->mesh.bounds_min.y,v->pos.y); r->mesh.bounds_min.z=fminf(r->mesh.bounds_min.z,v->pos.z);
        r->mesh.bounds_max.x=fmaxf(r->mesh.bounds_max.x,v->pos.x); r->mesh.bounds_max.y=fmaxf(r->mesh.bounds_max.y,v->pos.y); r->mesh.bounds_max.z=fmaxf(r->mesh.bounds_max.z,v->pos.z);
        radius=fmaxf(radius,hypotf(hypotf(v->pos.x,v->pos.y),v->pos.z));
    }
    if (!isfinite(radius)) fail(r,DIV_ERR_INVALID);
    r->mesh.radius=radius; r->mesh.foot_y_min=r->mesh.bounds_min.z;
    for (uint32_t i=0;i<indices.count;i++) {
        const uint8_t *p=span(r,add(indices.data,is*i),is);
        uint32_t v=is==2 ? (uint32_t)p[0]|(uint32_t)p[1]<<8 : le32(p);
        if (v>=vertices.count) fail(r,DIV_ERR_INVALID);
        r->mesh.indices[i]=v;
    }
    if (!normal.kind) {
        for (uint32_t i=0;i<indices.count;i+=3) {
            div_bd_vertex_t *a=&r->mesh.vertices[r->mesh.indices[i]], *b=&r->mesh.vertices[r->mesh.indices[i+1]], *c=&r->mesh.vertices[r->mesh.indices[i+2]];
            div_bd_vec3_t u={b->pos.x-a->pos.x,b->pos.y-a->pos.y,b->pos.z-a->pos.z}, v={c->pos.x-a->pos.x,c->pos.y-a->pos.y,c->pos.z-a->pos.z};
            div_bd_vec3_t n={u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
            div_bd_vertex_t *vtx[3]={a,b,c};
            for (unsigned j=0;j<3;j++) { vtx[j]->normal.x+=n.x; vtx[j]->normal.y+=n.y; vtx[j]->normal.z+=n.z; }
        }
        for (uint32_t i=0;i<vertices.count;i++) {
            div_bd_vec3_t *n=&r->mesh.vertices[i].normal; float len=hypotf(hypotf(n->x,n->y),n->z);
            if (!isfinite(len)) fail(r,DIV_ERR_INVALID);
            if (len>0) { n->x/=len; n->y/=len; n->z/=len; } else n->z=1;
        }
    }
}

static div_status_t load_mesh_file(const char *path, const char *mesh_name, uint32_t mesh_index, bool by_index, div_bd_mesh_t *out_mesh)
{
    if (!path || !out_mesh) return DIV_ERR_INVALID;
    memset(out_mesh,0,sizeof *out_mesh);
    reader_t *r=calloc(1,sizeof *r); if (!r) return DIV_ERR_INTERNAL;
    jmp_buf err; r->error = &err;
    if (setjmp(err)) { div_status_t s=r->status; div_bd_gr2_free_mesh(&r->mesh); cleanup(r); free(r); return s; }
    object_t root=load(r,path); array_t meshes=array(r,root,"Meshes"); object_t mesh={nil,nil};
    const char *name=NULL;
    if (by_index && mesh_index >= meshes.count) fail(r,DIV_ERR_BOUNDS);
    for (uint32_t i=0;i<meshes.count;i++) {
        if (by_index && i != mesh_index) continue;
        object_t candidate=item(r,meshes,i); field_t nf=field(r,candidate,"Name");
        const char *n=nf.kind==STRING ? str(r,pointer(r,nf.data)) : NULL;
        if (by_index || !mesh_name || (n && same_name(n,mesh_name))) { mesh=candidate; name=n; break; }
    }
    if (!present(mesh.data)) fail(r,DIV_ERR_INVALID);
    extract_mesh(r,mesh,name);
    *out_mesh=r->mesh; cleanup(r); free(r); return DIV_OK;
}

div_status_t div_bd_gr2_load_mesh_file(const char *path, const char *mesh_name, div_bd_mesh_t *out_mesh)
{ return load_mesh_file(path, mesh_name, 0, false, out_mesh); }

div_status_t div_bd_gr2_load_mesh_index_file(const char *path, uint32_t mesh_index, div_bd_mesh_t *out_mesh)
{ return load_mesh_file(path, NULL, mesh_index, true, out_mesh); }

static bool mesh_contains(const char *s, const char *needle)
{
    for (; *s; ++s) {
        const char *a=s, *b=needle;
        while (*a && *b && tolower((unsigned char)*a)==tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

static bool is_skeleton_helper_name(const char *name)
{
    static const char *const digit_prefixes[] = {"bone", "bone_bw", "bone_sw", "bone_tail_", "bip", "connectbone"};
    for (size_t i=0; i<sizeof digit_prefixes/sizeof digit_prefixes[0]; ++i) {
        const char *a=name, *b=digit_prefixes[i];
        while (*a && *b && tolower((unsigned char)*a)==*b) { ++a; ++b; }
        if (!*b && (isdigit((unsigned char)*a) || (i==4 && *a==' '))) return true;
    }
    const char *prefixes[] = {"d bone ", "w-bone-"};
    for (size_t i=0; i<sizeof prefixes/sizeof prefixes[0]; ++i) {
        const char *a=name, *b=prefixes[i];
        while (*a && *b && tolower((unsigned char)*a)==*b) { ++a; ++b; }
        if (!*b) return true;
    }
    return mesh_contains(name," bip ");
}

static bool try_extract_mesh_isolated(reader_t *r, object_t mesh_obj, const char *name, div_bd_mesh_t *out_mesh)
{
    jmp_buf *saved = r->error, inner;
    r->error = &inner;
    if (setjmp(inner)) {
        div_bd_gr2_free_mesh(&r->mesh); memset(&r->mesh, 0, sizeof r->mesh);
        r->error = saved;
        return false;
    }
    extract_mesh(r, mesh_obj, name);
    r->error = saved;
    *out_mesh = r->mesh; memset(&r->mesh, 0, sizeof r->mesh);
    return true;
}

static bool try_batch_mesh(reader_t *r, array_t meshes, uint32_t i, bool multi_bone_only,
    bool skip_variants, div_bd_mesh_t *out_mesh)
{
    jmp_buf *saved = r->error, inner;
    r->error = &inner;
    if (setjmp(inner)) { r->error = saved; return false; }
    object_t mesh=item(r,meshes,i); field_t nf=field(r,mesh,"Name");
    const char *name=nf.kind==STRING ? str(r,pointer(r,nf.data)) : NULL;
    bool single_bone=array(r,mesh,"BoneBindings").count<=1;
    if (skip_variants && name && (mesh_contains(name,"pad_ medium") || mesh_contains(name,"pad_big") ||
        (single_bone && is_skeleton_helper_name(name)) ||
        (strlen(name)>=5 && (tolower((unsigned char)name[0])=='i') &&
         (tolower((unsigned char)name[1])=='m') && (tolower((unsigned char)name[2])=='p') &&
         (tolower((unsigned char)name[3])=='r' || tolower((unsigned char)name[3])=='s') && name[4]=='_'))) {
        r->error = saved; return false;
    }
    if (multi_bone_only && single_bone) {
        r->error = saved; return false;
    }
    bool ok=try_extract_mesh_isolated(r,mesh,name,out_mesh);
    r->error = saved;
    return ok;
}

div_status_t div_bd_gr2_load_mesh_batch_file(const char *path, div_bd_mesh_t *out_meshes,
    uint32_t *out_ordinals, uint32_t max_meshes, uint32_t *out_count, bool multi_bone_only, bool skip_variants)
{
    if (!out_count) return DIV_ERR_INVALID;
    *out_count=0;
    if (!path || (max_meshes && (!out_meshes || !out_ordinals))) return DIV_ERR_INVALID;
    reader_t *r=calloc(1,sizeof *r); if (!r) return DIV_ERR_INTERNAL;
    jmp_buf err; r->error = &err;
    if (setjmp(err)) {
        div_status_t s=r->status;
        div_bd_gr2_free_mesh(&r->mesh);
        for (uint32_t i=0;i<*out_count;i++) div_bd_gr2_free_mesh(&out_meshes[i]);
        *out_count=0; cleanup(r); free(r); return s;
    }
    object_t root=load(r,path); array_t meshes=array(r,root,"Meshes");
    bool any_failed=false; div_status_t first_err=DIV_OK;
    for (uint32_t i = 0; i < meshes.count && *out_count < max_meshes; ++i) {
        /* When multi_bone_only is true, prioritize meshes bound to >1 joint; callers pass false to include 0/1-bone rigid attachments. */
        r->status = DIV_OK;
        if (!try_batch_mesh(r,meshes,i,multi_bone_only,skip_variants,&out_meshes[*out_count])) {
            if (!any_failed && r->status != DIV_OK) { any_failed=true; first_err=r->status; }
            continue;
        }
        out_ordinals[*out_count]=i; ++*out_count;
    }
    if (*out_count == 0u && any_failed) { cleanup(r); free(r); return first_err; }
    cleanup(r); free(r); return DIV_OK;
}

static void copy_name(reader_t *r, object_t o, const char *key, char dst[64])
{
    field_t f=field(r,o,key);
    const char *s=f.kind==STRING ? str(r,pointer(r,f.data)) : NULL;
    if (s) snprintf(dst,64,"%s",s);
}

void div_bd_gr2_free_skeleton(div_bd_gr2_skeleton_t *skel)
{
    if (skel) { free(skel->bones); *skel=(div_bd_gr2_skeleton_t){0}; }
}

void div_bd_gr2_free_anim(div_bd_gr2_anim_t *anim)
{
    if (!anim) return;
    for (uint32_t i=0;i<anim->track_count;i++) {
        div_bd_gr2_track_t *t=&anim->tracks[i];
        free(t->pos.knots); free(t->pos.controls);
        free(t->ori.knots); free(t->ori.controls);
        free(t->scale_shear.knots); free(t->scale_shear.controls);
    }
    free(anim->tracks); *anim=(div_bd_gr2_anim_t){0};
}

div_status_t div_bd_gr2_load_skeleton_file(const char *path, div_bd_gr2_skeleton_t *out_skel)
{
    if (!path || !out_skel) return DIV_ERR_INVALID;
    *out_skel=(div_bd_gr2_skeleton_t){0};
    reader_t *r=calloc(1,sizeof *r); if (!r) return DIV_ERR_INTERNAL;
    jmp_buf err; r->error = &err;
    if (setjmp(err)) { div_status_t s=r->status; div_bd_gr2_free_skeleton(&r->skeleton); cleanup(r); free(r); return s; }
    object_t root=load(r,path), skeleton=item(r,array(r,root,"Skeletons"),0);
    array_t bones=array(r,skeleton,"Bones");
    if (!bones.count || (uint64_t)bones.count*sizeof *r->skeleton.bones>SIZE_MAX) fail(r,DIV_ERR_INVALID);
    r->skeleton.bones=calloc(bones.count,sizeof *r->skeleton.bones);
    if (!r->skeleton.bones) fail(r,DIV_ERR_INTERNAL);
    r->skeleton.bone_count=bones.count;
    for (uint32_t i=0;i<bones.count;i++) {
        object_t o=item(r,bones,i); div_bd_gr2_bone_t *b=&r->skeleton.bones[i];
        copy_name(r,o,"Name",b->name);
        field_t parent=field(r,o,"ParentIndex"), tr=field(r,o,"Transform"), inv=field(r,o,"InverseWorldTransform");
        if (parent.kind!=INT32 || tr.kind!=TRANSFORM || inv.kind!=REAL32 || inv.width!=16) fail(r,DIV_ERR_INVALID);
        uint32_t bits=number(r,parent,0); memcpy(&b->parent_index,&bits,4);
        if (b->parent_index < -1 || b->parent_index >= (int32_t)bones.count) fail(r,DIV_ERR_INVALID);
        for (unsigned j=0;j<3;j++) b->pos[j]=real(r,add(tr.data,4+4*j));
        for (unsigned j=0;j<4;j++) b->ori[j]=real(r,add(tr.data,16+4*j));
        for (unsigned j=0;j<9;j++) b->scale_shear[j]=real(r,add(tr.data,32+4*j));
        for (unsigned j=0;j<16;j++) b->inv_world.m[j]=real(r,add(inv.data,4*j));
    }
    *out_skel=r->skeleton; cleanup(r); free(r); return DIV_OK;
}

static void curve_array(reader_t *r, object_t o, const char *name, float **out, uint32_t *count)
{
    array_t a=array(r,o,name); if (!a.count) return;
    if (a.kind==ARRAY_OF_REFERENCES || stride(r,a)!=4 || (uint64_t)a.count*sizeof(float)>SIZE_MAX) fail(r,DIV_ERR_INVALID);
    *out=malloc((size_t)a.count*sizeof(float)); if (!*out) fail(r,DIV_ERR_INTERNAL);
    *count=a.count;
    for (uint32_t i=0;i<a.count;i++) (*out)[i]=real(r,add(a.data,4u*(uint64_t)i));
}
static void read_curve(reader_t *r, object_t track, const char *name, div_bd_gr2_curve_t *curve)
{
    field_t f=field(r,track,name); if (!f.kind) return;
    if (f.kind!=INLINE && f.kind!=REFERENCE && f.kind!=VARIANT_REFERENCE) fail(r,DIV_ERR_INVALID);
    object_t o=target(r,track,name); field_t data=field(r,o,"CurveData");
    if (data.kind==VARIANT_REFERENCE || data.kind==REFERENCE) {
        ref_t type=data.kind==VARIANT_REFERENCE ? pointer(r,data.data) : data.type;
        ref_t ptr=pointer(r,add(data.data,data.kind==VARIANT_REFERENCE ? 4 : 0));
        if (!present(type) || !present(ptr)) return;
        o=(object_t){type,ptr};
    } else if (data.kind==INLINE) o=(object_t){data.type,data.data};
    field_t d=field(r,o,"Degree");
    if (d.kind) { if (d.kind!=INT32 && d.kind!=UINT32) fail(r,DIV_ERR_INVALID); curve->degree=number(r,d,0); }
    curve_array(r,o,"Knots",&curve->knots,&curve->knot_count);
    curve_array(r,o,"Controls",&curve->controls,&curve->control_count);
}

div_status_t div_bd_gr2_load_anim_file(const char *path, div_bd_gr2_anim_t *out_anim)
{
    if (!path || !out_anim) return DIV_ERR_INVALID;
    *out_anim=(div_bd_gr2_anim_t){0};
    reader_t *r=calloc(1,sizeof *r); if (!r) return DIV_ERR_INTERNAL;
    jmp_buf err; r->error = &err;
    if (setjmp(err)) { div_status_t s=r->status; div_bd_gr2_free_anim(&r->anim); cleanup(r); free(r); return s; }
    object_t root=load(r,path), a=item(r,array(r,root,"Animations"),0);
    field_t duration=field(r,a,"Duration"), step=field(r,a,"TimeStep");
    if (duration.kind!=REAL32 || step.kind!=REAL32) fail(r,DIV_ERR_INVALID);
    r->anim.duration=real(r,duration.data); r->anim.time_step=real(r,step.data);
    object_t group=item(r,array(r,a,"TrackGroups"),0); array_t tracks=array(r,group,"TransformTracks");
    if (tracks.count) {
        if ((uint64_t)tracks.count*sizeof *r->anim.tracks>SIZE_MAX) fail(r,DIV_ERR_BOUNDS);
        r->anim.tracks=calloc(tracks.count,sizeof *r->anim.tracks); if (!r->anim.tracks) fail(r,DIV_ERR_INTERNAL);
        r->anim.track_count=tracks.count;
        for (uint32_t i=0;i<tracks.count;i++) {
            object_t o=item(r,tracks,i); div_bd_gr2_track_t *t=&r->anim.tracks[i];
            copy_name(r,o,"Name",t->name);
            read_curve(r,o,"PositionCurve",&t->pos); read_curve(r,o,"OrientationCurve",&t->ori);
            read_curve(r,o,"ScaleShearCurve",&t->scale_shear);
        }
    }
    *out_anim=r->anim; cleanup(r); free(r); return DIV_OK;
}

static void curve_eval(const div_bd_gr2_curve_t *c, unsigned dim, float t, float *out)
{
    if (!c || !out || !c->controls || !dim || dim > 9 ||
        c->control_count < dim || (c->control_count % dim) != 0) return;
    uint32_t n = c->control_count / dim;
    float result[9] = {0};
    if (n == 1u) {
        memcpy(result, c->controls, dim * sizeof(float));
        goto finish;
    }
    if (!c->knots || c->knot_count < n) return;
    for (uint32_t i = 1u; i < n; ++i)
        if (c->knots[i] < c->knots[i - 1u]) return;
    if (t <= c->knots[0]) {
        memcpy(result, c->controls, dim * sizeof(float));
        goto finish;
    }
    if (t >= c->knots[n - 1u]) {
        memcpy(result, c->controls + (size_t)(n - 1u) * dim, dim * sizeof(float));
        goto finish;
    }
    if (c->degree == 0u) {
        uint32_t k = 0u;
        while (k + 1u < n && c->knots[k + 1u] <= t) ++k;
        memcpy(result, c->controls + (size_t)k * dim, dim * sizeof(float));
        goto finish;
    }
    uint32_t d = c->degree;
    if (d >= n) d = n - 1u;
    if (d > 8u) d = 8u;
    uint32_t k;
    for (k = 1u; k < n - 1u; ++k) if (t <= c->knots[k]) break;
    float b[10] = {0};
    b[0] = 1.0f;
    for (uint32_t p = 1u; p <= d; ++p) {
        float next[10] = {0};
        for (uint32_t j = 0u; j < p; ++j) {
            int left_i = (int)k - (int)p + (int)j;
            int right_i = left_i + (int)p;
            float t_lo = c->knots[left_i < 0 ? 0 : (left_i >= (int)n ? (int)n - 1 : left_i)];
            float t_hi = c->knots[right_i < 0 ? 0 : (right_i >= (int)n ? (int)n - 1 : right_i)];
            float denom = t_hi - t_lo;
            float alpha = denom > 1e-7f ? (t - t_lo) / denom : 0.0f;
            if (alpha < 0.0f) alpha = 0.0f;
            if (alpha > 1.0f) alpha = 1.0f;
            next[j] += (1.0f - alpha) * b[j];
            next[j + 1u] += alpha * b[j];
        }
        memcpy(b, next, sizeof(next));
    }
    float ref_q[4] = {0};
    bool have_ref = false;
    for (uint32_t j = 0u; j <= d; ++j) {
        int ci = (int)k - (int)d + (int)j;
        if (ci < 0) ci = 0;
        if (ci >= (int)n) ci = (int)n - 1;
        const float *ctrl = c->controls + (size_t)ci * dim;
        float sign = 1.0f;
        if (dim == 4u) {
            if (!have_ref) { memcpy(ref_q, ctrl, 4u * sizeof(float)); have_ref = true; }
            else {
                float dot = ref_q[0]*ctrl[0] + ref_q[1]*ctrl[1] + ref_q[2]*ctrl[2] + ref_q[3]*ctrl[3];
                if (dot < 0.0f) sign = -1.0f;
            }
        }
        for (unsigned m = 0u; m < dim; ++m) result[m] += b[j] * sign * ctrl[m];
    }
finish:
    if (dim == 4u) {
        float len = sqrtf(result[0]*result[0] + result[1]*result[1] + result[2]*result[2] + result[3]*result[3]);
        if (len > 0.0f) for (unsigned m = 0u; m < 4u; ++m) result[m] /= len;
        else return;
    }
    memcpy(out, result, dim * sizeof(float));
}
static div_bd_mat4_t local_matrix(const float p[3], const float q[4], const float s[9])
{
    float x=q[0], y=q[1], z=q[2], w=q[3], len=sqrtf(x*x+y*y+z*z+w*w);
    if (len>0) { x/=len; y/=len; z/=len; w/=len; } else { x=y=z=0; w=1; }
    float rot[9]={1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w),
                  2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w),
                  2*(x*z+y*w),2*(y*z-x*w),1-2*(x*x+y*y)};
    div_bd_mat4_t m={{0}};
    for (unsigned col=0;col<3;col++) for (unsigned row=0;row<3;row++)
        for (unsigned k=0;k<3;k++) m.m[col*4+row]+=rot[k*3+row]*s[col*3+k];
    m.m[12]=p[0]; m.m[13]=p[1]; m.m[14]=p[2]; m.m[15]=1; return m;
}
static div_bd_mat4_t matrix_mul(const div_bd_mat4_t *a, const div_bd_mat4_t *b)
{
    div_bd_mat4_t result={{0}};
    for (unsigned c=0;c<4;c++) for (unsigned row=0;row<4;row++)
        for (unsigned k=0;k<4;k++) result.m[c*4+row]+=a->m[k*4+row]*b->m[c*4+k];
    return result;
}
div_status_t div_bd_gr2_eval_anim(const div_bd_gr2_skeleton_t *skel, const div_bd_gr2_anim_t *anim,
                                  float time_sec, div_bd_mat4_t *world, div_bd_mat4_t *skin)
{
    if (!skel || !anim || !world || !skin || !skel->bone_count || !skel->bones ||
        (anim->track_count && !anim->tracks) || !isfinite(time_sec) || !isfinite(anim->duration)) return DIV_ERR_INVALID;
    size_t n=skel->bone_count;
    if (n>SIZE_MAX/sizeof(div_bd_mat4_t) || n>SIZE_MAX/sizeof(uint32_t)) return DIV_ERR_BOUNDS;
    div_bd_mat4_t *local=malloc(n*sizeof *local); uint8_t *state=calloc(n,1); uint32_t *stack=malloc(n*sizeof *stack);
    if (!local || !state || !stack) { free(local); free(state); free(stack); return DIV_ERR_INTERNAL; }
    float t=anim->duration>0 ? fmodf(time_sec,anim->duration) : 0;
    if (t<0) t+=anim->duration;
    for (uint32_t i=0;i<skel->bone_count;i++) {
        const div_bd_gr2_bone_t *b=&skel->bones[i]; float p[3],q[4],s[9];
        memcpy(p,b->pos,sizeof p); memcpy(q,b->ori,sizeof q); memcpy(s,b->scale_shear,sizeof s);
        for (uint32_t j=0;j<anim->track_count;j++) if (same_name(b->name,anim->tracks[j].name)) {
            curve_eval(&anim->tracks[j].pos,3,t,p); curve_eval(&anim->tracks[j].ori,4,t,q);
            curve_eval(&anim->tracks[j].scale_shear,9,t,s); break;
        }
        local[i]=local_matrix(p,q,s);
    }
    div_status_t status=DIV_OK;
    for (uint32_t i=0;i<skel->bone_count && status==DIV_OK;i++) {
        size_t used=0; int32_t cur=(int32_t)i;
        while (cur>=0 && (uint32_t)cur<skel->bone_count && state[cur]==0) {
            state[cur]=1; stack[used++]=(uint32_t)cur; cur=skel->bones[cur].parent_index;
        }
        if (cur < -1 || (cur>=0 && ((uint32_t)cur>=skel->bone_count || state[cur]==1))) { status=DIV_ERR_INVALID; break; }
        while (used) {
            uint32_t j=stack[--used]; int32_t parent=skel->bones[j].parent_index;
            world[j]=parent<0 ? local[j] : matrix_mul(&world[parent],&local[j]);
            skin[j]=matrix_mul(&world[j],&skel->bones[j].inv_world); state[j]=2;
        }
    }
    free(stack); free(state); free(local); return status;
}
static div_bd_vec3_t transform_vec(const div_bd_mat4_t *m, div_bd_vec3_t v, float w)
{
    return (div_bd_vec3_t){m->m[0]*v.x+m->m[4]*v.y+m->m[8]*v.z+m->m[12]*w,
                           m->m[1]*v.x+m->m[5]*v.y+m->m[9]*v.z+m->m[13]*w,
                           m->m[2]*v.x+m->m[6]*v.y+m->m[10]*v.z+m->m[14]*w};
}
div_status_t div_bd_gr2_skin_mesh(const div_bd_mesh_t *src, const div_bd_gr2_skeleton_t *skel,
                                  const div_bd_mat4_t *world, const div_bd_mat4_t *skin, div_bd_mesh_t *out)
{
    if (!src || !skel || !world || !skin || !out || src==out || !skel->bones || !skel->bone_count ||
        (src->vertex_count && !src->vertices) || (src->index_count && !src->indices) ||
        (src->bone_binding_count && !src->bone_binding_names)) return DIV_ERR_INVALID;
    *out=(div_bd_mesh_t){0};
    if ((uint64_t)src->vertex_count*sizeof *out->vertices>SIZE_MAX || (uint64_t)src->index_count*sizeof *out->indices>SIZE_MAX ||
        (uint64_t)src->bone_binding_count*sizeof(int32_t)>SIZE_MAX) return DIV_ERR_BOUNDS;
    int32_t *map=src->bone_binding_count ? malloc((size_t)src->bone_binding_count*sizeof *map) : NULL;
    out->vertices=src->vertex_count ? malloc((size_t)src->vertex_count*sizeof *out->vertices) : NULL;
    out->indices=src->index_count ? malloc((size_t)src->index_count*sizeof *out->indices) : NULL;
    out->bone_binding_names=src->bone_binding_count ? malloc((size_t)src->bone_binding_count*sizeof *out->bone_binding_names) : NULL;
    if ((src->bone_binding_count && (!map || !out->bone_binding_names)) || (src->vertex_count && !out->vertices) || (src->index_count && !out->indices)) {
        free(map); div_bd_gr2_free_mesh(out); return DIV_ERR_INTERNAL;
    }
    memcpy(out->name,src->name,sizeof out->name); out->vertex_count=src->vertex_count; out->index_count=src->index_count;
    out->bone_binding_count=src->bone_binding_count;
    if (src->vertex_count) memcpy(out->vertices,src->vertices,(size_t)src->vertex_count*sizeof *out->vertices);
    if (src->index_count) memcpy(out->indices,src->indices,(size_t)src->index_count*sizeof *out->indices);
    if (src->bone_binding_count) memcpy(out->bone_binding_names,src->bone_binding_names,(size_t)src->bone_binding_count*sizeof *out->bone_binding_names);
    for (uint32_t i=0;i<src->bone_binding_count;i++) {
        map[i]=-1; for (uint32_t j=0;j<skel->bone_count;j++) if (same_name(src->bone_binding_names[i],skel->bones[j].name)) { map[i]=(int32_t)j; break; }
    }
    div_bd_mat4_t identity={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    for (uint32_t i=0;i<src->vertex_count;i++) {
        div_bd_vertex_t *v=&out->vertices[i]; div_bd_vec3_t p={0}, norm={0};
        if (src->bone_binding_count==1 && map[0]>=0) {
            const div_bd_mat4_t *m=src->bounds_max.z<60 ? &world[map[0]] : &skin[map[0]];
            p=transform_vec(m,v->pos,1); norm=transform_vec(m,v->normal,0);
        } else if (src->bone_binding_count>1) {
            for (unsigned k=0;k<4;k++) {
                uint32_t b=v->bone_indices[k]; const div_bd_mat4_t *m=b<src->bone_binding_count && map[b]>=0 ? &skin[map[b]] : &identity;
                div_bd_vec3_t a=transform_vec(m,v->pos,1), n=transform_vec(m,v->normal,0); float w=v->bone_weights[k];
                p.x+=w*a.x; p.y+=w*a.y; p.z+=w*a.z; norm.x+=w*n.x; norm.y+=w*n.y; norm.z+=w*n.z;
            }
        } else { p=v->pos; norm=v->normal; }
        float len=hypotf(hypotf(norm.x,norm.y),norm.z); if (len>0) { norm.x/=len; norm.y/=len; norm.z/=len; }
        v->pos=p; v->normal=norm;
        if (!i) out->bounds_min=out->bounds_max=p;
        out->bounds_min.x=fminf(out->bounds_min.x,p.x); out->bounds_min.y=fminf(out->bounds_min.y,p.y); out->bounds_min.z=fminf(out->bounds_min.z,p.z);
        out->bounds_max.x=fmaxf(out->bounds_max.x,p.x); out->bounds_max.y=fmaxf(out->bounds_max.y,p.y); out->bounds_max.z=fmaxf(out->bounds_max.z,p.z);
        out->radius=fmaxf(out->radius,hypotf(hypotf(p.x,p.y),p.z));
    }
    out->foot_y_min=out->bounds_min.z; free(map); return DIV_OK;
}
