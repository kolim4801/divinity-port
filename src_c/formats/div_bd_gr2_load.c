/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/bd3d.h"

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
    uint8_t *bytes; section_t sections[DIV_BD_GR2_MAX_SECTIONS];
    uint32_t count; fix_t *fix; size_t nfix; jmp_buf error;
    div_status_t status; div_bd_mesh_t mesh; div_bd_texture_t texture;
} reader_t;
typedef struct { ref_t type, data; } object_t;
typedef struct { const char *name; uint32_t kind, width; uint64_t unit; ref_t type, data; } field_t;
typedef struct { uint32_t kind, count; ref_t type, data; } array_t;
static const ref_t nil = {UINT32_MAX, 0};
static void fail(reader_t *r, div_status_t status) { r->status = status; longjmp(r->error, 1); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static ref_t add(ref_t r, uint64_t n) { r.off += n; return r; }
static bool present(ref_t r) { return r.sec != UINT32_MAX; }
static const uint8_t *span(reader_t *r, ref_t p, uint64_t n)
{
    if (p.sec >= r->count || p.off > r->sections[p.sec].size || n > r->sections[p.sec].size - p.off)
        fail(r, DIV_ERR_BOUNDS);
    return r->sections[p.sec].data + p.off;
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
        if (le32(p) || le32(p+8)!=le32(p+12)) fail(r,DIV_ERR_INVALID);
        r->sections[i]=(section_t){file_span(r,le32(p+4),le32(p+8),header,total),le32(p+8)};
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
            (void)span(r,from,4); (void)span(r,to,0);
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
static bool same_name(const char *a, const char *b)
{
    while (*a && *b) { unsigned char x=(unsigned char)*a++, y=(unsigned char)*b++; if(x>='A'&&x<='Z') x+=32; if(y>='A'&&y<='Z') y+=32; if(x!=y) return false; }
    return *a==*b;
}
static void cleanup(reader_t *r) { free(r->fix); free(r->bytes); }
void div_bd_texture_free(div_bd_texture_t *tex) { if (tex) { free(tex->rgba); memset(tex,0,sizeof *tex); } }

div_status_t div_bd_gr2_load_texture_file(const char *path, uint32_t texture_index, div_bd_texture_t *out_tex)
{
    if (!path || !out_tex) return DIV_ERR_INVALID;
    memset(out_tex,0,sizeof *out_tex);
    reader_t *r=calloc(1,sizeof *r); if (!r) return DIV_ERR_INTERNAL;
    if (setjmp(r->error)) { div_status_t s=r->status; div_bd_texture_free(&r->texture); cleanup(r); free(r); return s; }
    object_t root=load(r,path), t=item(r,array(r,root,"Textures"),texture_index);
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
    *out_tex=r->texture; cleanup(r); free(r); return DIV_OK;
}

div_status_t div_bd_gr2_load_mesh_file(const char *path, const char *mesh_name, div_bd_mesh_t *out_mesh)
{
    if (!path || !out_mesh) return DIV_ERR_INVALID;
    memset(out_mesh,0,sizeof *out_mesh);
    reader_t *r=calloc(1,sizeof *r); if (!r) return DIV_ERR_INTERNAL;
    if (setjmp(r->error)) { div_status_t s=r->status; div_bd_gr2_free_mesh(&r->mesh); cleanup(r); free(r); return s; }
    object_t root=load(r,path); array_t meshes=array(r,root,"Meshes"); object_t mesh={nil,nil};
    const char *name=NULL;
    for (uint32_t i=0;i<meshes.count;i++) {
        object_t candidate=item(r,meshes,i); field_t nf=field(r,candidate,"Name");
        const char *n=nf.kind==STRING ? str(r,pointer(r,nf.data)) : NULL;
        if (!mesh_name || (n && same_name(n,mesh_name))) { mesh=candidate; name=n; break; }
    }
    if (!present(mesh.data)) fail(r,DIV_ERR_INVALID);
    if (name) { size_t n=strlen(name); if (n>=sizeof r->mesh.name) n=sizeof r->mesh.name-1; memcpy(r->mesh.name,name,n); }
    object_t vd=target(r,mesh,"PrimaryVertexData"), topology=target(r,mesh,"PrimaryTopology");
    array_t vertices=array(r,vd,"Vertices"), indices=array(r,topology,"Indices");
    if (!indices.count) indices=array(r,topology,"Indices16");
    uint64_t vs=stride(r,vertices), is=stride(r,indices);
    if (!vertices.count || !indices.count || indices.count%3 || (is!=2 && is!=4) || vertices.kind==ARRAY_OF_REFERENCES || indices.kind==ARRAY_OF_REFERENCES) fail(r,DIV_ERR_INVALID);
    object_t first={vertices.type,vertices.data};
    field_t pos=field(r,first,"Position"), normal=field(r,first,"Normal"), uv=field(r,first,"TextureCoordinates0");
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
    *out_mesh=r->mesh; cleanup(r); free(r); return DIV_OK;
}
