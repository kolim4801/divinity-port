/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/audio.h"
#include "divinity/formats.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#endif

#define RATE 48000u
#define PATH_CAP 4096u
#define MAX_FRAMES (RATE * 600u)
#ifdef _WIN32
static void *lib_open(const char *n) { return (void *)LoadLibraryA(n); }
static void lib_close(void *h) { if (h) (void)FreeLibrary((HMODULE)h); }
static bool sym(void *h, const char *n, void *p, size_t z) { FARPROC q = GetProcAddress((HMODULE)h, n); if (!q || z != sizeof(q)) return false; memcpy(p, &q, z); return true; }
static SRWLOCK lock = SRWLOCK_INIT;
static void lock_al(void) { AcquireSRWLockExclusive(&lock); }
static void unlock_al(void) { ReleaseSRWLockExclusive(&lock); }
#else
static void *lib_open(const char *n) { return dlopen(n, RTLD_NOW | RTLD_LOCAL); }
static void lib_close(void *h) { if (h) (void)dlclose(h); }
static bool sym(void *h, const char *n, void *p, size_t z) { void *q = dlsym(h, n); if (!q || z != sizeof(q)) return false; memcpy(p, &q, z); return true; }
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void lock_al(void) { (void)pthread_mutex_lock(&lock); }
static void unlock_al(void) { (void)pthread_mutex_unlock(&lock); }
#endif
static uint16_t u16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)u16(p) | (uint32_t)u16(p+2) << 16; }
static float sample16(const uint8_t *p) { uint16_t x = u16(p); return (float)(x < 32768u ? (int)x : (int)x - 65536) / 32768.0f; }
static div_status_t resample(const float *in, size_t count, uint32_t rate, float **out, uint32_t *frames)
{
    if (!count || !rate) return DIV_ERR_INVALID;
    uint64_t n = ((uint64_t)count * RATE + rate - 1u) / rate;
    if (n > MAX_FRAMES) n = MAX_FRAMES;
    float *p = malloc((size_t)n * sizeof(*p));
    if (!p) return DIV_ERR_INTERNAL;
    for (uint64_t i = 0; i < n; ++i) {
        uint64_t pos = i * rate; size_t a = (size_t)(pos / RATE);
        if (a >= count) a = count - 1;
        size_t b = a + 1 < count ? a + 1 : a;
        float t = (float)(pos % RATE) / (float)RATE;
        p[i] = in[a] + (in[b] - in[a]) * t;
    }
    *out = p; *frames = (uint32_t)n; return DIV_OK;
}
div_status_t div_live_audio_decode_wav(const uint8_t *data, size_t len, float **out, uint32_t *frames)
{
    if (!out || !frames) return DIV_ERR_INVALID;
    *out = NULL; *frames = 0;
    if (!data || len < 12 || memcmp(data,"RIFF",4) || memcmp(data+8,"WAVE",4)) return DIV_ERR_INVALID;
    uint64_t end64 = (uint64_t)u32(data+4) + 8u;
    if (end64 > len || end64 < 12) return DIV_ERR_INVALID;
    size_t end = (size_t)end64, pos = 12, bytes = 0; const uint8_t *pcm = NULL;
    uint16_t channels = 0, bits = 0, align = 0, format = 0; uint32_t rate = 0;
    while (pos < end) {
        if (end - pos < 8) return DIV_ERR_INVALID;
        uint32_t n = u32(data+pos+4); size_t start = pos+8;
        if ((uint64_t)n + (n & 1u) > end-start) return DIV_ERR_INVALID;
        if (!memcmp(data+pos,"fmt ",4)) {
            if (n < 16) return DIV_ERR_INVALID;
            format=u16(data+start); channels=u16(data+start+2); rate=u32(data+start+4);
            align=u16(data+start+12); bits=u16(data+start+14);
        } else if (!memcmp(data+pos,"data",4) && !pcm) { pcm=data+start; bytes=n; }
        pos=start+(size_t)n+(n&1u);
    }
    if (format != 1 || (channels != 1 && channels != 2) || (bits != 8 && bits != 16) || !rate || !pcm || align != channels*(bits/8u) || bytes % align) return DIV_ERR_INVALID;
    size_t count=bytes/align; uint64_t limit=((uint64_t)MAX_FRAMES*rate+RATE-1u)/RATE;
    if (count > limit) count=(size_t)limit;
    if (!count || count > SIZE_MAX/sizeof(float)) return DIV_ERR_INVALID;
    float *mono=malloc(count*sizeof(*mono)); if (!mono) return DIV_ERR_INTERNAL;
    for (size_t i=0;i<count;i++) { float v=0; for (unsigned c=0;c<channels;c++) { const uint8_t *p=pcm+i*align+c*(bits/8u); v += bits==8 ? ((float)*p-128.0f)/128.0f : sample16(p); } mono[i]=v/(float)channels; }
    div_status_t result=resample(mono,count,rate,out,frames); free(mono); return result;
}

typedef struct { const uint8_t *data; size_t size, pos; } reader_t;
typedef struct { size_t (*read)(void *,size_t,size_t,void *); int (*seek)(void *,int64_t,int); int (*close)(void *); long (*tell)(void *); } callbacks_t;
typedef struct { int version; int channels; long rate; long bitrate_upper, bitrate_nominal, bitrate_lower, bitrate_window; void *codec_setup; } vorbis_info_t;
static size_t read_cb(void *p,size_t size,size_t n,void *ctx) { reader_t *r=ctx; if (!size) return 0; size_t avail=(r->size-r->pos)/size; if (n>avail) n=avail; memcpy(p,r->data+r->pos,n*size); r->pos+=n*size; return n; }
static int seek_cb(void *ctx,int64_t off,int whence) { reader_t *r=ctx; size_t base; if (whence==SEEK_SET) base=0; else if (whence==SEEK_CUR) base=r->pos; else if (whence==SEEK_END) base=r->size; else return -1; if (off<0) { uint64_t mag=(uint64_t)(-(off+1))+1u; if (mag>base) return -1; base-=(size_t)mag; } else { if ((uint64_t)off>r->size-base) return -1; base+=(size_t)off; } r->pos=base; return 0; }
static long tell_cb(void *ctx) { reader_t *r=ctx; return r->pos>LONG_MAX ? -1 : (long)r->pos; }
div_status_t div_live_audio_decode_ogg(const uint8_t *data,size_t len,float **out,uint32_t *frames)
{
    if (!out || !frames) return DIV_ERR_INVALID;
    *out=NULL; *frames=0;
    if (!data || !len) return DIV_ERR_INVALID;
#ifdef _WIN32
    void *lib=lib_open("libvorbisfile-3.dll");
#elif defined(__APPLE__)
    void *lib=lib_open("libvorbisfile.dylib");
#else
    void *lib=lib_open("libvorbisfile.so.3");
#endif
    if (!lib) return DIV_ERR_UNSUPPORTED;
    int (*open_cb)(void *,void *,const char *,long,callbacks_t); vorbis_info_t *(*info)(void *,int);
    long (*read_v)(void *,char *,int,int,int,int,int *); int (*clear)(void *);
    if (!sym(lib,"ov_open_callbacks",&open_cb,sizeof(open_cb)) || !sym(lib,"ov_info",&info,sizeof(info)) || !sym(lib,"ov_read",&read_v,sizeof(read_v)) || !sym(lib,"ov_clear",&clear,sizeof(clear))) { lib_close(lib); return DIV_ERR_UNSUPPORTED; }
    union { max_align_t align; unsigned char bytes[4096]; } vf={0}; reader_t r={data,len,0}; callbacks_t cb={read_cb,seek_cb,NULL,tell_cb};
    if (open_cb(&r,vf.bytes,NULL,0,cb)) { lib_close(lib); return DIV_ERR_UNSUPPORTED; }
    vorbis_info_t *vi=info(vf.bytes,-1); div_status_t result=DIV_ERR_UNSUPPORTED;
    if (vi && vi->rate>0 && vi->rate<=192000 && vi->channels>0 && vi->channels<=8) {
        uint32_t rate=(uint32_t)vi->rate; unsigned ch=(unsigned)vi->channels;
        uint64_t max_in_frames=((uint64_t)MAX_FRAMES*rate+RATE-1u)/RATE;
        if (max_in_frames>SIZE_MAX/sizeof(float)) max_in_frames=SIZE_MAX/sizeof(float);
        size_t limit=(size_t)max_in_frames, cap=(size_t)rate*16u, count=0;
        if (cap>limit) cap=limit;
        float *mono=malloc(cap*sizeof(*mono));
        if (!mono) result=DIV_ERR_INTERNAL;
        else {
            char buf[8192]; int stream=0; long got;
            while ((got=read_v(vf.bytes,buf,(int)sizeof(buf),0,2,1,&stream))>0) {
                vorbis_info_t *current=info(vf.bytes,stream); if (!current || current->rate!=(long)rate || current->channels!=(int)ch || (size_t)got%(ch*2u)) { count=0; break; }
                size_t n=(size_t)got/(ch*2u);
                if (n>limit-count) { result=DIV_ERR_BOUNDS; count=0; break; }
                if (n>cap-count) {
                    size_t next=cap;
                    while (next<count+n) next=next>limit/2u?limit:next*2u;
                    float *grown=realloc(mono,next*sizeof(*mono));
                    if (!grown) { result=DIV_ERR_INTERNAL; count=0; break; }
                    mono=grown; cap=next;
                }
                for (size_t i=0;i<n;i++) { float v=0; for (unsigned c=0;c<ch;c++) v+=sample16((const uint8_t *)buf+(i*ch+c)*2u); mono[count++]=v/(float)ch; }
            }
            if (got<0) count=0;
            if (count) result=resample(mono,count,rate,out,frames);
            free(mono);
        }
    }
    (void)clear(vf.bytes); lib_close(lib); return result;
}

static bool resolve_path(char out[PATH_CAP],const char *root,const char *rel)
{
    size_t n=strlen(root); if (!n || n>=PATH_CAP) return false; memcpy(out,root,n+1);
    while (*rel) {
        while (*rel=='/' || *rel=='\\') rel++;
        if (!*rel) break;
        const char *end=rel; while (*end && *end!='/' && *end!='\\') end++;
        size_t len=(size_t)(end-rel); if (len>=PATH_CAP || (len==1 && rel[0]=='.') || (len==2 && rel[0]=='.' && rel[1]=='.')) return false;
        const char *name=rel;
#ifndef _WIN32
        char found[PATH_CAP]; DIR *d=opendir(out); if (!d) return false; bool match=false; struct dirent *e;
        while ((e=readdir(d))) { if (strlen(e->d_name)!=len) continue; size_t i=0; while (i<len && tolower((unsigned char)e->d_name[i])==tolower((unsigned char)rel[i])) i++; if (i==len) { memcpy(found,e->d_name,len+1); match=true; break; } }
        closedir(d); if (!match) return false; name=found;
#endif
        if (n+len+2>PATH_CAP) return false;
        if (out[n-1]!='/' && out[n-1]!='\\') out[n++]='/';
        memcpy(out+n,name,len); n+=len; out[n]=0; rel=end;
    }
    return true;
}
static bool read_file(const char *path,uint8_t **out,size_t *len)
{
    FILE *f=fopen(path,"rb"); if (!f) return false; if (fseek(f,0,SEEK_END)) { fclose(f); return false; } long n=ftell(f); if (n<0 || fseek(f,0,SEEK_SET)) { fclose(f); return false; }
    uint8_t *p=malloc(n ? (size_t)n : 1u); if (!p) { fclose(f); return false; } bool ok=fread(p,1,(size_t)n,f)==(size_t)n; fclose(f); if (!ok) { free(p); return false; } *out=p; *len=(size_t)n; return true;
}
static bool load_asset(const char *path,bool ogg,float **pcm,uint32_t *frames)
{
    uint8_t *data; size_t len; if (!read_file(path,&data,&len)) return false;
    div_status_t s=ogg ? div_live_audio_decode_ogg(data,len,pcm,frames) : div_live_audio_decode_wav(data,len,pcm,frames); free(data); return s==DIV_OK;
}
static bool has_ext(const char *name,const char *ext) { size_t n=strlen(name), e=strlen(ext); if (n<e) return false; name+=n-e; while (*ext) { if (tolower((unsigned char)*name++)!=tolower((unsigned char)*ext++)) return false; } return true; }
static void scan_assets(div_live_audio_t *a,const char *root,const char *rel,bool music,unsigned *slot)
{
    char path[PATH_CAP]; if (!resolve_path(path,root,rel)) return;
#ifdef _WIN32
    char pattern[PATH_CAP]; int written=snprintf(pattern,sizeof(pattern),"%s/*",path); if (written<0 || (size_t)written>=sizeof(pattern)) return;
    WIN32_FIND_DATAA entry; HANDLE h=FindFirstFileA(pattern,&entry); if (h==INVALID_HANDLE_VALUE) return;
    do { const char *name=entry.cFileName;
#else
    DIR *d=opendir(path); if (!d) return; struct dirent *entry;
    while ((entry=readdir(d))) { const char *name=entry->d_name;
#endif
        if (!has_ext(name,music ? ".ogg" : ".wav")) continue;
        char file[PATH_CAP]; int n=snprintf(file,sizeof(file),"%s/%s",path,name); if (n<0 || (size_t)n>=sizeof(file)) continue;
        if (music) { if (load_asset(file,true,&a->music_pcm,&a->music_frames)) break; }
        else if (*slot<4 && load_asset(file,false,&a->sfx_pcm[*slot],&a->sfx_frames[*slot])) { ++*slot; if (*slot==4) break; }
#ifdef _WIN32
    } while (FindNextFileA(h,&entry)); FindClose(h);
#else
    } closedir(d);
#endif
}
static void load_dd(div_live_audio_t *a,const char *root)
{
    char path[PATH_CAP]; uint8_t *data; size_t len; if (!resolve_path(path,root,"dat/sound.cmp") || !read_file(path,&data,&len)) return;
    div_cmp_archive_t archive; if (div_cmp_parse(data,len,&archive)==DIV_OK) {
        unsigned slot=0;
        for (uint32_t i=0;i<archive.count;i++) {
            div_cmp_entry_t *e=&archive.entries[i]; bool music=e->format==DIV_PAYLOAD_OGG && !a->music_pcm; bool sfx=e->format==DIV_PAYLOAD_WAV && slot<4;
            if (!music && !sfx) continue;
            uint8_t *buf=malloc(e->size ? e->size : 1u); if (!buf) continue; size_t n=0;
            if (div_cmp_read_entry(&archive,data,len,i,buf,e->size,&n)==DIV_OK) {
                if (music) (void)div_live_audio_decode_ogg(buf,n,&a->music_pcm,&a->music_frames);
                else if (div_live_audio_decode_wav(buf,n,&a->sfx_pcm[slot],&a->sfx_frames[slot])==DIV_OK) slot++;
            } free(buf);
        } div_cmp_free(&archive);
    } free(data);
}

typedef struct {
    void (*gen_sources)(int,unsigned *); void (*delete_sources)(int,const unsigned *);
    void (*gen_buffers)(int,unsigned *); void (*delete_buffers)(int,const unsigned *);
    void (*buffer_data)(unsigned,int,const void *,int,int); void (*queue)(unsigned,int,const unsigned *);
    void (*unqueue)(unsigned,int,unsigned *); void (*play)(unsigned); void (*get_source)(unsigned,int,int *);
    int (*get_error)(void); char (*set_context)(void *); void *(*get_context)(void);
} al_api_t;
static bool al_api(div_openal_bridge_t *b,al_api_t *a)
{
    void *h=b->lib_handle; if (!h || !b->context) return false;
#define S(field,name) sym(h,name,&a->field,sizeof(a->field))
    return S(gen_sources,"alGenSources") && S(delete_sources,"alDeleteSources") && S(gen_buffers,"alGenBuffers") && S(delete_buffers,"alDeleteBuffers") && S(buffer_data,"alBufferData") && S(queue,"alSourceQueueBuffers") && S(unqueue,"alSourceUnqueueBuffers") && S(play,"alSourcePlay") && S(get_source,"alGetSourcei") && S(get_error,"alGetError") && S(set_context,"alcSetThreadContext") && S(get_context,"alcGetThreadContext");
#undef S
}
static bool al_enter(al_api_t *api,void *context,void **prev) { lock_al(); *prev=api->get_context(); if (!api->set_context(context)) { unlock_al(); return false; } return true; }
static void al_leave(al_api_t *api,void *prev) { (void)api->set_context(prev); unlock_al(); }
static void play_voice(div_live_audio_t *a,const float *pcm,uint32_t frames,float gain,bool loop)
{
    if (!pcm || !frames) return;
    div_audio_voice_desc_t d={0}; d.pcm=pcm; d.frame_count=frames; d.sample_rate=RATE; d.gain=gain; d.pitch=1.0f; d.ref_dist=1.0f; d.max_dist=10000.0f; d.looping=loop; d.priority=loop ? 100u : 50u; uint32_t id; (void)div_eax_dsp_play_voice(&a->dsp,&d,&id);
}
div_status_t div_live_audio_init(div_live_audio_t *a,const char *root,bool bd,bool headless)
{
    if (!a) return DIV_ERR_INVALID;
    memset(a,0,sizeof(*a)); div_status_t s=div_eax_dsp_init(&a->dsp,RATE,bd ? DIV_EAX_CATACOMBS : DIV_EAX_TAVERN); if (s!=DIV_OK) return s;
    if (!headless) {
        (void)div_openal_bridge_init(&a->oal,true); al_api_t api; void *prev;
        if (al_api(&a->oal,&api) && al_enter(&api,a->oal.context,&prev)) {
            (void)api.get_error(); api.gen_sources(1,&a->oal_source); api.gen_buffers(4,a->oal_buffers);
            if (api.get_error()==0 && a->oal_source && a->oal_buffers[0] && a->oal_buffers[1] && a->oal_buffers[2] && a->oal_buffers[3]) a->oal_streaming=true;
            else { if (a->oal_source) api.delete_sources(1,&a->oal_source); for (unsigned i=0;i<4;i++) if (a->oal_buffers[i]) api.delete_buffers(1,&a->oal_buffers[i]); a->oal_source=0; memset(a->oal_buffers,0,sizeof(a->oal_buffers)); }
            al_leave(&api,prev);
        }
    }
    if (root) {
        if (!bd) load_dd(a,root);
        else { char path[PATH_CAP]; unsigned slot=0;
            if (resolve_path(path,root,"Wav/music/beyond divinity.ogg")) (void)load_asset(path,true,&a->music_pcm,&a->music_frames);
            if (!a->music_pcm) scan_assets(a,root,"Wav/music",true,&slot);
            if (resolve_path(path,root,"Wav/Ambience/Dungeon.ogg")) (void)load_asset(path,true,&a->ambient_pcm,&a->ambient_frames);
            scan_assets(a,root,"Wav/Steps",false,&slot); if (slot<4) scan_assets(a,root,"Wav/UserInterface2",false,&slot);
        }
    }
    a->music_loaded=a->music_pcm!=NULL; for (unsigned i=0;i<DIV_LIVE_AUDIO_MAX_SFX;i++) if (a->sfx_pcm[i]) a->sfx_loaded=true;
    play_voice(a,a->music_pcm,a->music_frames,0.45f,true); play_voice(a,a->ambient_pcm,a->ambient_frames,0.25f,true); a->initialized=true; return DIV_OK;
}
void div_live_audio_play_sfx(div_live_audio_t *a,uint32_t slot,float gain) { if (!a || !a->initialized) return; slot%=DIV_LIVE_AUDIO_MAX_SFX; play_voice(a,a->sfx_pcm[slot],a->sfx_frames[slot],gain,false); }
void div_live_audio_tick(div_live_audio_t *a,uint32_t frames)
{
    if (!a || !a->initialized) return;
    while (frames) {
        unsigned n=frames>1024u ? 1024u : frames; float pcm[2048]; int16_t samples[2048]; div_eax_dsp_mix_stereo(&a->dsp,pcm,n); double sum=0;
        for (unsigned i=0;i<n*2u;i++) { double v=pcm[i]; sum+=v*v; if (a->muted) v=0; if (v>1) v=1; if (v< -1) v=-1; samples[i]=(int16_t)(v*32767.0); }
        a->frames_mixed+=n; a->rms_accum+=sum; a->rms_samples+=(uint64_t)n*2u; double rms=sqrt(sum/(n*2u)); if (rms>a->peak_rms) a->peak_rms=rms;
        al_api_t api; void *prev;
        if (a->oal_streaming && al_api(&a->oal,&api) && al_enter(&api,a->oal.context,&prev)) {
            int processed=0,queued=0,state=0;
            api.get_source(a->oal_source,0x1015,&queued);
            api.get_source(a->oal_source,0x1016,&processed);
            while (processed-- > 0 && queued > 0) {
                unsigned b=0; api.unqueue(a->oal_source,1,&b);
                unsigned index=0;
                while (index < (unsigned)queued && a->oal_buffers[index] != b) index++;
                if (index == (unsigned)queued) { a->oal_streaming=false; break; }
                for (unsigned j=index; j+1u<(unsigned)queued; j++) a->oal_buffers[j]=a->oal_buffers[j+1u];
                a->oal_buffers[--queued]=b;
            }
            if (a->oal_streaming && queued>=0 && queued<4) {
                unsigned b=a->oal_buffers[queued];
                api.buffer_data(b,0x1103,samples,(int)(n*2u*sizeof(*samples)),RATE);
                api.queue(a->oal_source,1,&b);
            }
            api.get_source(a->oal_source,0x1010,&state); if (state!=0x1012) api.play(a->oal_source); al_leave(&api,prev);
        }
        frames-=n;
    }
}
void div_live_audio_set_muted(div_live_audio_t *a,bool muted) { if (a) a->muted=muted; }
void div_live_audio_shutdown(div_live_audio_t *a)
{
    if (!a) return;
    al_api_t api; void *prev; if (a->oal_streaming && al_api(&a->oal,&api) && al_enter(&api,a->oal.context,&prev)) { api.delete_sources(1,&a->oal_source); api.delete_buffers(4,a->oal_buffers); al_leave(&api,prev); }
    div_openal_bridge_shutdown(&a->oal); free(a->music_pcm); free(a->ambient_pcm); for (unsigned i=0;i<DIV_LIVE_AUDIO_MAX_SFX;i++) free(a->sfx_pcm[i]); memset(a,0,sizeof(*a));
}
