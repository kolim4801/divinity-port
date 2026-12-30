/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/audio.h"
#include "divinity/formats.h"
#include <ctype.h>
#include <errno.h>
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
#include <sys/stat.h>
#endif

#define RATE 48000u
#define PATH_CAP 4096u
#define MAX_FRAMES (RATE * 600u)
static const size_t SFX_CACHE_MAX_BYTES = 16u * 1024u * 1024u;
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
static uint32_t count_loose_voice_files(const char *root, const char *rel)
{
    char path[PATH_CAP]; uint32_t count = 0u;
    if (!resolve_path(path, root, rel)) return 0u;
#ifdef _WIN32
    char pattern[PATH_CAP];
    int n = snprintf(pattern, sizeof(pattern), "%s/*", path);
    if (n < 0 || (size_t)n >= sizeof(pattern)) return 0u;
    WIN32_FIND_DATAA entry; HANDLE h = FindFirstFileA(pattern, &entry);
    if (h == INVALID_HANDLE_VALUE) return 0u;
    do {
        if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            (has_ext(entry.cFileName, ".ogg") || has_ext(entry.cFileName, ".wav"))) ++count;
    } while (FindNextFileA(h, &entry));
    FindClose(h);
#else
    DIR *d = opendir(path); if (!d) return 0u;
    struct dirent *entry;
    while ((entry = readdir(d))) {
        if (has_ext(entry->d_name, ".ogg") || has_ext(entry->d_name, ".wav")) {
            char file[PATH_CAP];
            int n = snprintf(file, sizeof(file), "%s/%s", path, entry->d_name);
            if (n < 0 || (size_t)n >= sizeof(file)) continue;
            struct stat st;
            if (stat(file, &st) == 0 && S_ISREG(st.st_mode)) ++count;
        }
    }
    closedir(d);
#endif
    return count;
}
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
typedef struct { uint64_t start, end; } cmp_range_t;
static int compare_cmp_ranges(const void *a, const void *b)
{
    const cmp_range_t *x = a, *y = b;
    return (x->start > y->start) - (x->start < y->start);
}
static bool parse_cmp_header_streaming(const char *path, div_cmp_archive_t *out_arch)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long flen = ftell(f);
    if (flen <= 4 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    uint8_t hdr4[4];
    if (fread(hdr4, 1, 4, f) != 4) { fclose(f); return false; }
    uint32_t count = u32(hdr4);
    if (count == 0u || count > DIV_MAX_ARCHIVE_ENTRIES) { fclose(f); return false; }
    div_cmp_entry_t *entries = calloc(count, sizeof(*entries));
    if (!entries) { fclose(f); return false; }
    for (uint32_t i = 0; i < count; ++i) {
        if (fread(hdr4, 1, 4, f) != 4) { free(entries); fclose(f); return false; }
        uint32_t nlen = u32(hdr4);
        if (nlen == 0u || nlen >= DIV_MAX_NAME_LEN) { free(entries); fclose(f); return false; }
        uint8_t rec[DIV_MAX_NAME_LEN + 13u];
        size_t rbytes = (size_t)nlen + 13u;
        if (fread(rec, 1, rbytes, f) != rbytes || rec[nlen] != 0) {
            free(entries); fclose(f); return false;
        }
        entries[i].name_len = nlen;
        memcpy(entries[i].raw_name, rec, (size_t)nlen + 1u);
        entries[i].offset = u32(rec + nlen + 1u);
        entries[i].size = u32(rec + nlen + 5u);
        entries[i].reserved = u32(rec + nlen + 9u);
        if (entries[i].reserved != 0u || entries[i].size == 0u ||
            (uint64_t)entries[i].offset + entries[i].size > (uint64_t)flen) {
            free(entries); fclose(f); return false;
        }
    }
    long data_start = ftell(f);
    fclose(f);
    if (data_start < 0 || (uint64_t)data_start > UINT32_MAX) { free(entries); return false; }
    cmp_range_t *ranges = malloc((size_t)count * sizeof(*ranges));
    if (!ranges) { free(entries); return false; }
    for (uint32_t i = 0; i < count; ++i) {
        ranges[i].start = entries[i].offset;
        ranges[i].end = ranges[i].start + entries[i].size;
        if (ranges[i].start < (uint64_t)data_start || ranges[i].end > (uint64_t)flen) {
            free(ranges); free(entries); return false;
        }
    }
    qsort(ranges, count, sizeof(*ranges), compare_cmp_ranges);
    for (uint32_t i = 1; i < count; ++i)
        if (ranges[i].start < ranges[i - 1u].end) { free(ranges); free(entries); return false; }
    free(ranges);
    out_arch->count = count;
    out_arch->data_start = (uint32_t)data_start;
    out_arch->entries = entries;
    out_arch->file_size = (size_t)flen;
    return true;
}

static bool load_cmp_audio(const char *path, const div_cmp_archive_t *archive, uint32_t idx,
                           float **pcm, uint32_t *frames)
{
    if (idx >= archive->count) return false;
    const div_cmp_entry_t *e = &archive->entries[idx];
    if (e->size < 4u || e->size > 16u * 1024u * 1024u) return false;
    uint8_t *raw = malloc(e->size);
    if (!raw) return false;
    FILE *f = fopen(path, "rb");
    bool ok = f && fseek(f, (long)e->offset, SEEK_SET) == 0 &&
              fread(raw, 1, e->size, f) == e->size;
    if (f) fclose(f);
    if (ok) {
        div_audio_payload_kind_t kind = div_cmp_detect_format(raw, e->size);
        ok = (kind == DIV_PAYLOAD_OGG ? div_live_audio_decode_ogg(raw, e->size, pcm, frames) :
              kind == DIV_PAYLOAD_WAV ? div_live_audio_decode_wav(raw, e->size, pcm, frames) :
              DIV_ERR_UNSUPPORTED) == DIV_OK;
    }
    free(raw);
    return ok;
}

static bool ci_contains(const char *hay, const char *needle);

static bool dd_non_music(const char *name)
{
    static const char *const prefixes[] = {"voice", "sfx", "fx", "amb", "env", "foot", "ui", "hit", "die", "crit", "step", "spell", "door", "chest", "click"};
    for (const char *p = name; *p; ++p) {
        if (p != name && p[-1] != '/' && p[-1] != '\\') continue;
        for (size_t i = 0; i < sizeof prefixes / sizeof prefixes[0]; ++i) {
            size_t j = 0;
            while (prefixes[i][j] && p[j] && tolower((unsigned char)p[j]) == prefixes[i][j]) ++j;
            if (!prefixes[i][j]) return true;
        }
    }
    return false;
}

static void load_dd(div_live_audio_t *a, const char *root)
{
    char path[PATH_CAP];
    if (!resolve_path(path, root, "dat/sound.cmp") ||
        !parse_cmp_header_streaming(path, &a->sound_archive)) return;
    snprintf(a->sound_cmp_path, sizeof(a->sound_cmp_path), "%s", path);
    a->sound_index_loaded = true;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint32_t wavs[64], nwav = 0, sfx_slot = 0;
    int32_t music = -1, combat = -1, ambient = -1;
    int music_rank = 0, combat_rank = 0, best_score[DIV_SFX_COUNT] = {0};
    for (uint32_t i = 0; i < a->sound_archive.count; ++i) {
        const div_cmp_entry_t *e = &a->sound_archive.entries[i];
        uint8_t magic[12];
        if (e->size < 12u || fseek(f, (long)e->offset, SEEK_SET) != 0 ||
            fread(magic, 1, sizeof(magic), f) != sizeof(magic)) continue;
        div_audio_payload_kind_t kind = div_cmp_detect_format(magic, sizeof(magic));
        char dec[DIV_MAX_NAME_LEN]; size_t dlen = 0;
        if (div_cmp_decode_name_default(e->raw_name, e->name_len, dec, sizeof(dec), &dlen) != DIV_OK) dec[0] = '\0';
        (void)dlen;
        if (kind == DIV_PAYLOAD_OGG && !dd_non_music(dec) && a->dd1_music_count < 64u)
            a->dd1_music_entries[a->dd1_music_count++] = i;
        else if (kind == DIV_PAYLOAD_WAV && nwav < 64u) wavs[nwav++] = i;
        if (kind == DIV_PAYLOAD_OGG) {
            int mr = ci_contains(dec, "wav\\music\\4.ogg") ? 2 : ci_contains(dec, "wav\\music\\Loc1All.inOne.ogg") ? 1 : 0;
            int cr = ci_contains(dec, "wav\\music\\fightdrums3.ogg") ? 2 : ci_contains(dec, "wav\\music\\SceletonFight.ogg") ? 1 : 0;
            if (mr > music_rank) { music_rank = mr; music = (int32_t)i; }
            if (cr > combat_rank) { combat_rank = cr; combat = (int32_t)i; }
            if (ambient < 0 && ci_contains(dec, "wav\\Ambience\\GenDay01.ogg")) ambient = (int32_t)i;
        } else if (kind == DIV_PAYLOAD_WAV) {
            if (sfx_slot < 4u && load_cmp_audio(path, &a->sound_archive, i,
                                                &a->sfx_pcm[sfx_slot], &a->sfx_frames[sfx_slot])) ++sfx_slot;
            const char *primary[DIV_SFX_COUNT] = {"Steps\\", "UserInterface2\\Buttons\\Open", "Impact & Swoosh\\ObjectAttack\\", "Blood01", "Magespecial", "Explosion02", "appear.wav", "LevelUp.wav", "Objects\\Open&Close\\", "Chest", "Objects\\Drop\\", "Objects\\Drop\\", "potBreak", "Impact & Swoosh\\", "Bodyfall01Armor", "MaleWarrior\\hd1_1"};
            const char *alternate[DIV_SFX_COUNT] = {NULL, "UserInterface2\\Buttons\\", "Swoosh", "Impact & Swoosh\\Blood", "Magic02\\", "Explosion", "Magic02\\", NULL, NULL, "Objects\\Open&Close\\", NULL, NULL, "Objects\\Drop\\", NULL, "Bodyfall", "Hero\\"};
            for (unsigned ev = 0; ev < DIV_SFX_COUNT; ++ev) {
                const char *raw = (const char *)e->raw_name;
                int score = (ci_contains(dec, primary[ev]) || ci_contains(raw, primary[ev])) ? 2 :
                    (ci_contains(dec, alternate[ev]) || ci_contains(raw, alternate[ev])) ? 1 : 0;
                if (ev == DIV_SFX_GOLD && (ci_contains(dec, "Objects\\Drop\\") || ci_contains(raw, "Objects\\Drop\\")))
                    score = (ci_contains(dec, "coin") || ci_contains(dec, "gold") || ci_contains(dec, "belt") ||
                             ci_contains(raw, "coin") || ci_contains(raw, "gold") || ci_contains(raw, "belt")) ? 2 : 1;
                if (score > best_score[ev]) { best_score[ev] = score; a->sfx_event_indices[ev] = (int32_t)i; }
            }
        }
    }
    fclose(f);
    for (uint32_t i = 0; i < DIV_SFX_COUNT && nwav; ++i)
        if (!best_score[i]) a->sfx_event_indices[i] = (int32_t)wavs[i % nwav];
    if (music < 0 && a->dd1_music_count) music = (int32_t)a->dd1_music_entries[0];
    if (combat < 0 && a->dd1_music_count > 1u) combat = (int32_t)a->dd1_music_entries[1];
    bool music_loaded = music >= 0 && load_cmp_audio(path, &a->sound_archive, (uint32_t)music,
                                                      &a->music_pcm, &a->music_frames);
    for (uint32_t i = 0; i < a->dd1_music_count; ++i) {
        if (music_loaded && (int32_t)a->dd1_music_entries[i] != music) continue;
        if (music_loaded || ((int32_t)a->dd1_music_entries[i] != music &&
            load_cmp_audio(path, &a->sound_archive, a->dd1_music_entries[i],
                           &a->music_pcm, &a->music_frames))) {
            a->loaded_music_track_index = i;
            break;
        }
    }
    if (combat >= 0)
        (void)load_cmp_audio(path, &a->sound_archive, (uint32_t)combat,
                             &a->combat_music_pcm, &a->combat_music_frames);
    if (ambient >= 0) (void)load_cmp_audio(path, &a->sound_archive, (uint32_t)ambient, &a->ambient_pcm, &a->ambient_frames);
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
static uint32_t play_voice(div_live_audio_t *a,const float *pcm,uint32_t frames,float gain,bool loop)
{
    if (!pcm || !frames) return 0u;
    div_audio_voice_desc_t d={0}; d.pcm=pcm; d.frame_count=frames; d.sample_rate=RATE; d.gain=gain; d.pitch=1.0f; d.ref_dist=1.0f; d.max_dist=10000.0f; d.looping=loop; d.priority=loop ? 100u : 50u;
    uint32_t id=0u;
    if (div_eax_dsp_play_voice(&a->dsp,&d,&id)!=DIV_OK) return 0u;
    return id;
}

static bool ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == nl) return true;
    }
    return false;
}

static void scan_bd_dir(div_live_audio_t *a, const char *root, const char *rel,
                        int event, const char *hint, bool music)
{
    char dir[PATH_CAP], fallback[PATH_CAP] = {0}, preferred[PATH_CAP] = {0};
    if (!resolve_path(dir, root, rel)) return;
#ifdef _WIN32
    char pattern[PATH_CAP];
    int n = snprintf(pattern, sizeof(pattern), "%s/*", dir);
    if (n < 0 || (size_t)n >= sizeof(pattern)) return;
    WIN32_FIND_DATAA entry; HANDLE h = FindFirstFileA(pattern, &entry);
    if (h == INVALID_HANDLE_VALUE) return;
    do { const char *name = entry.cFileName;
#else
    DIR *d = opendir(dir); if (!d) return; struct dirent *entry;
    while ((entry = readdir(d))) { const char *name = entry->d_name;
#endif
        if (!has_ext(name, music ? ".ogg" : ".wav")) continue;
        char file[PATH_CAP];
        int written = snprintf(file, sizeof(file), "%s/%s", dir, name);
        if (written < 0 || (size_t)written >= sizeof(file)) continue;
        if (music) {
            float *pcm = NULL; uint32_t frames = 0;
            if (load_asset(file, true, &pcm, &frames)) {
                if (!a->music_pcm) { a->music_pcm = pcm; a->music_frames = frames; }
                else if (frames != a->music_frames || memcmp(pcm, a->music_pcm, (size_t)frames * sizeof(float)) != 0) {
                    a->combat_music_pcm = pcm; a->combat_music_frames = frames; break;
                } else free(pcm);
            }
        } else {
            if (!fallback[0]) snprintf(fallback, sizeof(fallback), "%s", file);
            if (hint && ci_contains(name, hint)) { snprintf(preferred, sizeof(preferred), "%s", file); break; }
        }
#ifdef _WIN32
    } while (FindNextFileA(h, &entry)); FindClose(h);
#else
    } closedir(d);
#endif
    if (!music) {
        const char *selected = preferred[0] ? preferred : fallback;
        if (strlen(selected) < sizeof(a->sfx_event_paths[0]))
            memcpy(a->sfx_event_paths[event], selected, strlen(selected) + 1u);
    }
}

static div_eax_preset_t preset_from_name(const char *name, div_eax_preset_t fallback)
{
    if (!name || !name[0]) return fallback;
    if (ci_contains(name, "sewer")) return DIV_EAX_VERDISTIS_SEWERS;
    if (ci_contains(name, "cave") || ci_contains(name, "dung") || ci_contains(name, "crypt") ||
        ci_contains(name, "cellar") || ci_contains(name, "catacomb")) return DIV_EAX_CATACOMBS;
    if (ci_contains(name, "tavern") || ci_contains(name, "inn")) return DIV_EAX_TAVERN;
    if (ci_contains(name, "dwar")) return DIV_EAX_DWARVEN_HALLS;
    if (ci_contains(name, "aleroth") || ci_contains(name, "hall") || ci_contains(name, "temple") ||
        ci_contains(name, "counsil") || ci_contains(name, "council")) return DIV_EAX_ALEROTH_HALL;
    if (ci_contains(name, "dark")) return DIV_EAX_DARK_FOREST;
    if (ci_contains(name, "citadel") || ci_contains(name, "imp")) return DIV_EAX_IMP_CITADEL;
    if (ci_contains(name, "battle")) return DIV_EAX_BATTLEFIELDS;
    return fallback;
}

static void set_voice_gain(div_eax_dsp_t *dsp, uint32_t voice_id, float gain)
{
    if (!dsp || voice_id == 0u) return;
    for (uint32_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i) {
        if (dsp->voices[i].active && dsp->voices[i].id == voice_id) {
            dsp->voices[i].desc.gain = gain;
            return;
        }
    }
}

static void load_voice_cmp(div_live_audio_t *a, const char *root)
{
    const size_t in_mem_limit = 32u * 1024u * 1024u;
    char path[PATH_CAP];
    if (!resolve_path(path, root, "localizations/english/voice.cmp")) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
    long flen = ftell(f);
    if (flen <= 4 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return; }
    snprintf(a->voice_cmp_path, sizeof(a->voice_cmp_path), "%s", path);
    if ((size_t)flen <= in_mem_limit) {
        uint8_t *buf = malloc((size_t)flen);
        if (buf && fread(buf, 1, (size_t)flen, f) == (size_t)flen) {
            if (div_cmp_parse(buf, (size_t)flen, &a->voice_archive) == DIV_OK) {
                a->voice_blob = buf;
                a->voice_blob_size = (size_t)flen;
                a->voice_index_loaded = true;
                fclose(f);
                return;
            }
        }
        free(buf);
        fclose(f);
        return;
    }
    /* Stream directory header only for large retail archives (>32 MiB). */
    uint8_t hdr4[4];
    if (fread(hdr4, 1, 4, f) != 4) { fclose(f); return; }
    uint32_t count = u32(hdr4);
    if (count == 0u || count > DIV_MAX_ARCHIVE_ENTRIES) { fclose(f); return; }
    div_cmp_entry_t *entries = calloc(count, sizeof(*entries));
    if (!entries) { fclose(f); return; }
    for (uint32_t i = 0; i < count; ++i) {
        if (fread(hdr4, 1, 4, f) != 4) { free(entries); fclose(f); return; }
        uint32_t nlen = u32(hdr4);
        if (nlen == 0u || nlen >= DIV_MAX_NAME_LEN) { free(entries); fclose(f); return; }
        uint8_t rec[DIV_MAX_NAME_LEN + 13u];
        size_t rbytes = (size_t)nlen + 13u;
        if (fread(rec, 1, rbytes, f) != rbytes || rec[nlen] != 0) {
            free(entries); fclose(f); return;
        }
        entries[i].name_len = nlen;
        memcpy(entries[i].raw_name, rec, (size_t)nlen + 1u);
        entries[i].offset = u32(rec + nlen + 1u);
        entries[i].size = u32(rec + nlen + 5u);
        entries[i].reserved = u32(rec + nlen + 9u);
        if (entries[i].reserved != 0u || entries[i].size == 0u ||
            (uint64_t)entries[i].offset + entries[i].size > (uint64_t)flen) {
            free(entries); fclose(f); return;
        }
    }
    long data_start = ftell(f);
    fclose(f);
    if (data_start < 0) { free(entries); return; }
    a->voice_archive.count = count;
    a->voice_archive.data_start = (uint32_t)data_start;
    a->voice_archive.entries = entries;
    a->voice_archive.file_size = (size_t)flen;
    a->voice_index_loaded = true;
}

static void load_dd_audio_meta(div_live_audio_t *a, const char *root)
{
    char path[PATH_CAP];
    uint8_t *data = NULL;
    size_t len = 0;
    if (resolve_path(path, root, "sound/music.dat") && read_file(path, &data, &len)) {
        (void)div_music_parse(data, len, &a->music_table);
        free(data);
    }
    data = NULL; len = 0;
    if (resolve_path(path, root, "sound/reverbs.dat") && read_file(path, &data, &len)) {
        (void)div_reverbs_parse(data, len, &a->reverbs);
        free(data);
    }
    data = NULL; len = 0;
    if (resolve_path(path, root, "sound/reverbregions.dat") && read_file(path, &data, &len)) {
        (void)div_reverb_regions_parse((const char *)data, len, &a->reverb_regions);
        free(data);
    }
    load_voice_cmp(a, root);
}

div_status_t div_live_audio_init(div_live_audio_t *a,const char *root,bool bd,bool headless)
{
    if (!a) return DIV_ERR_INVALID;
    memset(a,0,sizeof(*a));
    a->is_bd = bd;
    a->loaded_music_track_index = UINT32_MAX;
    for (unsigned i = 0; i < DIV_SFX_COUNT; ++i) a->sfx_event_indices[i] = -1;
    for (unsigned i = 0; i < DIV_LIVE_AUDIO_SFX_CACHE; ++i) a->sfx_cache[i].event_id = -1;
    a->active_reverb_preset = bd ? DIV_EAX_CATACOMBS : DIV_EAX_TAVERN;
    div_status_t s=div_eax_dsp_init(&a->dsp,RATE,a->active_reverb_preset); if (s!=DIV_OK) return s;
    if (!headless) {
        (void)div_openal_bridge_init(&a->oal,true); al_api_t api; void *prev;
        if (al_api(&a->oal,&api) && al_enter(&api,a->oal.context,&prev)) {
            (void)api.get_error(); api.gen_sources(1,&a->oal_source); api.gen_buffers(4,a->oal_buffers);
            if (api.get_error()==0 && a->oal_source && a->oal_buffers[0] && a->oal_buffers[1] && a->oal_buffers[2] && a->oal_buffers[3]) a->oal_streaming=true;
            else { if (a->oal_source) api.delete_sources(1,&a->oal_source); for (unsigned i=0;i<4;i++) if (a->oal_buffers[i]) api.delete_buffers(1,&a->oal_buffers[i]); a->oal_source=0; memset(a->oal_buffers,0,sizeof(a->oal_buffers)); }
            al_leave(&api,prev);
        }
#if defined(__linux__)
        if (!a->oal_streaming) {
            void *lib = lib_open("libasound.so.2");
            if (lib) {
                int (*open_fn)(void **, const char *, int, int) = NULL;
                int (*params_fn)(void *, int, int, unsigned int, unsigned int, int, unsigned int) = NULL;
                long (*writei_fn)(void *, const void *, unsigned long) = NULL;
                int (*prepare_fn)(void *) = NULL;
                int (*close_fn)(void *) = NULL;
                if (sym(lib, "snd_pcm_open", &open_fn, sizeof(open_fn)) &&
                    sym(lib, "snd_pcm_set_params", &params_fn, sizeof(params_fn)) &&
                    sym(lib, "snd_pcm_writei", &writei_fn, sizeof(writei_fn)) &&
                    sym(lib, "snd_pcm_prepare", &prepare_fn, sizeof(prepare_fn)) &&
                    sym(lib, "snd_pcm_close", &close_fn, sizeof(close_fn))) {
                    void *pcm = NULL;
                    /* SND_PCM_STREAM_PLAYBACK=0, SND_PCM_FORMAT_S16_LE=2, SND_PCM_ACCESS_RW_INTERLEAVED=3 */
                    if (open_fn(&pcm, "default", 0, 1) == 0 && pcm) {
                        if (params_fn(pcm, 2, 3, 2u, RATE, 1, 50000u) == 0) {
                            a->alsa_lib = lib;
                            a->alsa_pcm = pcm;
                            a->alsa_writei = writei_fn;
                            a->alsa_prepare = prepare_fn;
                            a->alsa_close = close_fn;
                            a->alsa_streaming = true;
                        } else {
                            (void)close_fn(pcm);
                            lib_close(lib);
                        }
                    } else {
                        lib_close(lib);
                    }
                } else {
                    lib_close(lib);
                }
            }
        }
#endif
    }
    if (root) {
        snprintf(a->data_root, sizeof(a->data_root), "%s", root);
        a->is_bd = bd;
        if (!bd) {
            load_dd_audio_meta(a, root);
            load_dd(a,root);
} else {
    char path[PATH_CAP]; unsigned slot = 0;
    scan_bd_dir(a, root, "Wav/music", 0, NULL, true);
    if (resolve_path(path,root,"Wav/Ambience/Dungeon.ogg")) (void)load_asset(path,true,&a->ambient_pcm,&a->ambient_frames);
    scan_assets(a,root,"Wav/Steps",false,&slot);
    if (slot < 4u) scan_assets(a,root,"Wav/UserInterface2",false,&slot);
    static const char *dirs[DIV_SFX_COUNT] = {
        "Steps", "UserInterface2", "Impact & Swoosh", "Impact & Swoosh",
        "Hero", "Magic", "Magic", "Hero", "Objects", "Objects", "Objects",
        "Objects", "Objects", "Impact & Swoosh", "Monsters", "Hero"
    };
    static const char *hints[DIV_SFX_COUNT] = {
        "step", "click", "swoosh", "blood", "HeroCast", "fireball", "heal",
        "LevelUp", "door", "chest", "pickup", "gold", "potion", "bow", "bodyfall", "hurt"
    };
    for (unsigned i = 0; i < DIV_SFX_COUNT; ++i) {
        char rel[128]; snprintf(rel, sizeof(rel), "Wav/%s", dirs[i]);
        scan_bd_dir(a, root, rel, (int)i, hints[i], false);
    }
    for (unsigned act = 1u; act <= 4u; ++act) {
        char rel[64]; div_cmp_archive_t tmp = {0};
        snprintf(rel, sizeof(rel), "Acts/Act%u/Voice/voice.cmp", act);
        bool found = resolve_path(path, root, rel);
#ifdef _WIN32
        if (found) found = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
#endif
        if (found) {
            if (parse_cmp_header_streaming(path, &tmp)) {
                a->bd_voice_count += tmp.count;
                div_cmp_free(&tmp);
            }
        } else {
            snprintf(rel, sizeof(rel), "Acts/Act%u/Voice", act);
            a->bd_voice_count += count_loose_voice_files(root, rel);
        }
    }
    (void)div_live_audio_load_bd_act_voice(a, 1u);
        }
    }
    a->music_loaded=a->music_pcm!=NULL; for (unsigned i=0;i<DIV_LIVE_AUDIO_MAX_SFX;i++) if (a->sfx_pcm[i]) a->sfx_loaded=true;
    a->music_vol = 1.0f; a->sfx_vol = 1.0f;
    a->music_voice_id = play_voice(a,a->music_pcm,a->music_frames,0.45f,true);
    a->combat_voice_id = play_voice(a,a->combat_music_pcm,a->combat_music_frames,0.0f,true);
    (void)play_voice(a,a->ambient_pcm,a->ambient_frames,0.25f,true);
    a->initialized=true; return DIV_OK;
}
void div_live_audio_set_volumes(div_live_audio_t *a, uint8_t music_vol_pct, uint8_t sfx_vol_pct)
{
    if (!a || !a->initialized) return;
    a->music_vol = (float)(music_vol_pct > 100u ? 100u : music_vol_pct) / 100.0f;
    a->sfx_vol = (float)(sfx_vol_pct > 100u ? 100u : sfx_vol_pct) / 100.0f;
    set_voice_gain(&a->dsp, a->music_voice_id, 0.45f * a->music_vol *
                   (a->combat_voice_id && a->combat_music_pcm ? 1.0f - a->music_fade_t : 1.0f));
    set_voice_gain(&a->dsp, a->combat_voice_id, 0.45f * a->music_vol * a->music_fade_t);
}
void div_live_audio_play_sfx(div_live_audio_t *a,uint32_t slot,float gain) { if (!a || !a->initialized) return; slot%=DIV_LIVE_AUDIO_MAX_SFX; (void)play_voice(a,a->sfx_pcm[slot],a->sfx_frames[slot],gain * a->sfx_vol,false); }

void div_live_audio_play_event(div_live_audio_t *a, div_sfx_event_t ev, float gain)
{
    if (!a || !a->initialized || (int)ev < 0 || ev >= DIV_SFX_COUNT) return;
    div_sfx_cache_entry_t *slot = NULL;
    for (unsigned i = 0; i < DIV_LIVE_AUDIO_SFX_CACHE; ++i) {
        div_sfx_cache_entry_t *e = &a->sfx_cache[i];
        if (e->pcm && e->event_id >= 0 && e->event_id < DIV_SFX_COUNT &&
            (e->event_id == (int32_t)ev ||
             (a->is_bd ? a->sfx_event_paths[ev][0] && strcmp(a->sfx_event_paths[ev], a->sfx_event_paths[e->event_id]) == 0 :
              a->sfx_event_indices[ev] >= 0 && a->sfx_event_indices[ev] == a->sfx_event_indices[e->event_id]))) { slot = e; break; }
    }
    if (!slot) {
        bool indexed = a->is_bd ? a->sfx_event_paths[ev][0] != '\0' : a->sfx_event_indices[ev] >= 0;
        if (!indexed) { div_live_audio_play_sfx(a, (uint32_t)ev % 4u, gain); return; }
        float *pcm = NULL; uint32_t frames = 0;
        bool ok = a->is_bd ? load_asset(a->sfx_event_paths[ev], false, &pcm, &frames) :
            load_cmp_audio(a->sound_cmp_path, &a->sound_archive, (uint32_t)a->sfx_event_indices[ev], &pcm, &frames);
        if (!ok || !pcm || !frames) { free(pcm); return; }
        size_t new_bytes = (size_t)frames * sizeof(*pcm), total = 0;
        if (new_bytes > SFX_CACHE_MAX_BYTES) { free(pcm); return; }
        for (unsigned i = 0; i < DIV_LIVE_AUDIO_SFX_CACHE; ++i)
            if (a->sfx_cache[i].pcm) total += (size_t)a->sfx_cache[i].frames * sizeof(*pcm);
        while (total > SFX_CACHE_MAX_BYTES - new_bytes) {
            div_sfx_cache_entry_t *oldest = NULL;
            for (unsigned i = 0; i < DIV_LIVE_AUDIO_SFX_CACHE; ++i) {
                div_sfx_cache_entry_t *e = &a->sfx_cache[i];
                if (e->pcm && (!oldest || e->last_used < oldest->last_used)) oldest = e;
            }
            if (!oldest) break;
            for (unsigned i = 0; i < DIV_AUDIO_MAX_VOICES; ++i)
                if (a->dsp.voices[i].active && a->dsp.voices[i].desc.pcm == oldest->pcm)
                    (void)div_eax_dsp_stop_voice(&a->dsp, a->dsp.voices[i].id);
            total -= (size_t)oldest->frames * sizeof(*pcm);
            free(oldest->pcm); *oldest = (div_sfx_cache_entry_t){.event_id = -1};
        }
        for (unsigned i = 0; i < DIV_LIVE_AUDIO_SFX_CACHE; ++i) {
            div_sfx_cache_entry_t *e = &a->sfx_cache[i];
            if (!slot || !e->pcm || (slot->pcm && e->last_used < slot->last_used)) slot = e;
            if (!e->pcm) break;
        }
        /* Several overlapping plays can reference the same cached buffer. */
        for (unsigned i = 0; i < DIV_AUDIO_MAX_VOICES; ++i)
            if (a->dsp.voices[i].active && a->dsp.voices[i].desc.pcm == slot->pcm && slot->pcm)
                (void)div_eax_dsp_stop_voice(&a->dsp, a->dsp.voices[i].id);
        free(slot->pcm);
        slot->event_id = (int32_t)ev; slot->pcm = pcm; slot->frames = frames;
    }
    slot->last_used = ++a->sfx_cache_clock;
    slot->voice_id = play_voice(a, slot->pcm, slot->frames, gain * a->sfx_vol, false);
}

static void update_music_crossfade(div_live_audio_t *a, int32_t tile_x, bool in_combat)
{
    uint32_t count = a->music_table.count ? a->music_table.count : a->dd1_music_count;
    if (in_combat && count) {
        a->music_track_index = (count > 1u) ? 1u : 0u;
    } else if (count) {
        uint32_t next_track = (uint32_t)(((tile_x < 0 ? -(int64_t)tile_x : (int64_t)tile_x) / 32) % count);
        a->music_track_index = next_track;
        if (next_track != a->loaded_music_track_index && a->music_fade_t <= 0.01f)
            (void)div_live_audio_select_track(a, next_track);
    }
    float goal = in_combat ? 1.0f : 0.0f;
    if (a->music_fade_t < goal) {
        a->music_fade_t += 0.05f;
        if (a->music_fade_t > goal) a->music_fade_t = goal;
    } else if (a->music_fade_t > goal) {
        a->music_fade_t -= 0.05f;
        if (a->music_fade_t < goal) a->music_fade_t = goal;
    }
    bool has_combat = (a->combat_voice_id != 0u && a->combat_music_pcm != NULL);
    set_voice_gain(&a->dsp, a->music_voice_id, 0.45f * a->music_vol *
                   (has_combat ? (1.0f - 0.35f * a->music_fade_t) : 1.0f));
    set_voice_gain(&a->dsp, a->combat_voice_id, 0.45f * a->music_vol *
                   (has_combat ? a->music_fade_t : 0.0f));
}

void div_live_audio_update_zone_ex(div_live_audio_t *a, const char *zone_name, bool is_indoor,
                                   int32_t tile_x, int32_t tile_y, bool in_combat)
{
    if (!a || !a->initialized) return;
    a->last_spatial_tx = tile_x; a->last_spatial_ty = tile_y;
    a->last_in_combat = in_combat; a->spatial_initialized = true;
    div_eax_preset_t fallback = is_indoor ? (a->is_bd ? DIV_EAX_CATACOMBS : DIV_EAX_TAVERN) :
                                          (a->is_bd ? DIV_EAX_IMP_CITADEL : DIV_EAX_FOREST_PLAINS);
    div_eax_preset_t target = fallback;
    if (in_combat) target = DIV_EAX_BATTLEFIELDS;
    else if (zone_name && zone_name[0]) {
        const char *name = zone_name;
        if (strlen(name) >= 7u && tolower((unsigned char)name[0]) == 'r' &&
            tolower((unsigned char)name[1]) == 'e' && tolower((unsigned char)name[2]) == 'g' &&
            tolower((unsigned char)name[3]) == 'i' && tolower((unsigned char)name[4]) == 'o' &&
            tolower((unsigned char)name[5]) == 'n' && name[6] == '_') name += 7;
        target = preset_from_name(name, fallback);
        bool found = false;
        for (uint32_t p = 0; p < a->reverbs.preset_count && !found; ++p) {
            const div_reverb_preset_t *pr = &a->reverbs.presets[p];
            for (uint32_t r = 0; r < pr->region_count; ++r) {
                const char *region = a->reverbs.regions[pr->region_offset + r];
                if (ci_contains(region, name) || ci_contains(name, region)) {
                    target = preset_from_name(pr->name, a->active_reverb_preset);
                    found = true; break;
                }
            }
        }
    }
    if (target != a->active_reverb_preset) {
        (void)div_eax_dsp_set_preset(&a->dsp, target, 400u);
        a->active_reverb_preset = target;
    }
    update_music_crossfade(a, tile_x, in_combat);
}

void div_live_audio_update_zone(div_live_audio_t *a, const char *zone_name, int32_t tile_x, int32_t tile_y, bool in_combat)
{
    div_live_audio_update_zone_ex(a, zone_name, false, tile_x, tile_y, in_combat);
}

div_status_t div_live_audio_play_sound_cue(div_live_audio_t *a, uint32_t cue_id, float gain)
{
    if (!a || !a->initialized || !a->sound_index_loaded || a->sound_archive.count == 0u) return DIV_ERR_UNSUPPORTED;
    uint32_t idx = cue_id % a->sound_archive.count;
    const div_cmp_entry_t *e = &a->sound_archive.entries[idx];
    if (e->size == 0u || e->size > 16u * 1024u * 1024u) return DIV_ERR_BOUNDS;
    uint8_t *raw = malloc(e->size);
    if (!raw) return DIV_ERR_INTERNAL;
    FILE *f = fopen(a->sound_cmp_path, "rb");
    if (!f) { free(raw); return DIV_ERR_INVALID; }
    bool ok = fseek(f, (long)e->offset, SEEK_SET) == 0 && fread(raw, 1, e->size, f) == e->size;
    fclose(f);
    if (!ok) { free(raw); return DIV_ERR_INVALID; }
    float *pcm = NULL; uint32_t frames = 0;
    div_status_t st = div_cmp_detect_format(raw, e->size) == DIV_PAYLOAD_OGG
        ? div_live_audio_decode_ogg(raw, e->size, &pcm, &frames)
        : div_live_audio_decode_wav(raw, e->size, &pcm, &frames);
    free(raw);
    if (st != DIV_OK || !pcm || !frames) { free(pcm); return st == DIV_OK ? DIV_ERR_INVALID : st; }
    /* Mix into slot 3 safely (stop existing voice 3? No, keep dedicated slot or free only after stop). */
    div_eax_dsp_stop_voice(&a->dsp, a->active_voice_id);
    a->active_voice_id = 0u;
    free(a->voice_pcm);
    a->voice_pcm = pcm;
    a->voice_frames = frames;
    a->active_voice_id = play_voice(a, a->voice_pcm, a->voice_frames, gain * a->sfx_vol, false);
    return DIV_OK;
}

void div_live_audio_update_spatial(div_live_audio_t *a, int32_t tile_x, int32_t tile_y, bool in_combat)
{
    div_live_audio_update_zone_ex(a, NULL, false, tile_x, tile_y, in_combat);
}

static int cmp_track_names(const void *pa, const void *pb)
{
    return strcmp((const char *)pa, (const char *)pb);
}

uint32_t div_live_audio_bd_voice_count(const div_live_audio_t *a)
{
    return a ? a->bd_voice_count : 0u;
}

div_status_t div_live_audio_select_track(div_live_audio_t *a, uint32_t track_idx)
{
    if (!a || !a->initialized || !a->data_root[0]) return DIV_ERR_INVALID;
    char chosen[PATH_CAP];
    chosen[0] = '\0';
    int32_t cmp_idx = -1;
    bool is_ogg = false;
    float *new_pcm = NULL;
    uint32_t new_frames = 0u;
    if (!a->is_bd) {
        if (a->music_table.count) {
            if (track_idx >= a->music_table.count) return DIV_ERR_BOUNDS;
            const char *fname = a->music_table.entries[track_idx].file;
            if (fname[0]) {
                char rel[512];
                snprintf(rel, sizeof(rel), "sound/%.480s", fname);
                if (!resolve_path(chosen, a->data_root, rel) ||
                    !load_asset(chosen, has_ext(chosen, ".ogg"), &new_pcm, &new_frames)) {
                    snprintf(rel, sizeof(rel), "music/%.480s", fname);
                    if (!resolve_path(chosen, a->data_root, rel) ||
                        !load_asset(chosen, has_ext(chosen, ".ogg"), &new_pcm, &new_frames)) chosen[0] = '\0';
                }
                if (!chosen[0]) {
                    char rel_music[512];
                    snprintf(rel_music, sizeof(rel_music), "wav\\music\\%.480s", fname);
                    cmp_idx = div_cmp_find_by_name(&a->sound_archive, rel_music);
                    if (cmp_idx < 0) {
                        snprintf(rel_music, sizeof(rel_music), "wav\\Ambience\\%.480s", fname);
                        cmp_idx = div_cmp_find_by_name(&a->sound_archive, rel_music);
                    }
                    if (cmp_idx < 0) {
                        const char *base = fname;
                        for (const char *p = fname; *p; ++p) if (*p == '/' || *p == '\\') base = p + 1;
                        for (uint32_t i = 0; i < a->sound_archive.count; ++i) {
                            const div_cmp_entry_t *e = &a->sound_archive.entries[i];
                            char dec[DIV_MAX_NAME_LEN];
                            if (div_cmp_decode_name_default(e->raw_name, e->name_len, dec, sizeof(dec), NULL) != DIV_OK) dec[0] = '\0';
                            const char *names[] = {dec, e->raw_name};
                            for (unsigned j = 0; j < 2; ++j) {
                                const char *entry_base = names[j];
                                for (const char *p = names[j]; *p; ++p) if (*p == '/' || *p == '\\') entry_base = p + 1;
                                if (strlen(entry_base) == strlen(base) && ci_contains(entry_base, base)) { cmp_idx = (int32_t)i; break; }
                            }
                            if (cmp_idx >= 0) break;
                        }
                    }
                }
            }
            if (!chosen[0] && cmp_idx < 0) return DIV_ERR_INVALID;
        } else {
            if (track_idx >= a->dd1_music_count) return DIV_ERR_BOUNDS;
            cmp_idx = (int32_t)a->dd1_music_entries[track_idx];
        }
        is_ogg = has_ext(chosen, ".ogg");
    } else {
        char mdir[PATH_CAP];
        if (!resolve_path(mdir, a->data_root, "Wav/music")) return DIV_ERR_INVALID;
        char names[64][256];
        uint32_t ncount = 0u;
#ifdef _WIN32
        char pat[PATH_CAP];
        if (snprintf(pat, sizeof(pat), "%s/*", mdir) < (int)sizeof(pat)) {
            WIN32_FIND_DATAA fe; HANDLE h = FindFirstFileA(pat, &fe);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (ncount < 64u && strlen(fe.cFileName) < sizeof(names[0]) &&
                        (has_ext(fe.cFileName, ".ogg") || has_ext(fe.cFileName, ".wav")))
                        snprintf(names[ncount++], sizeof(names[0]), "%s", fe.cFileName);
                } while (FindNextFileA(h, &fe));
                FindClose(h);
            }
        }
#else
        DIR *md = opendir(mdir);
        if (!md) return DIV_ERR_INVALID;
        struct dirent *me;
        while ((me = readdir(md)) != NULL) {
            if (ncount < 64u && strlen(me->d_name) < sizeof(names[0]) &&
                (has_ext(me->d_name, ".ogg") || has_ext(me->d_name, ".wav")))
                snprintf(names[ncount++], sizeof(names[0]), "%s", me->d_name);
        }
        closedir(md);
#endif
        if (ncount == 0u || track_idx >= ncount) return DIV_ERR_BOUNDS;
        qsort(names, ncount, sizeof(names[0]), cmp_track_names);
        int written = snprintf(chosen, sizeof(chosen), "%s/%s", mdir, names[track_idx]);
        if (written < 0 || (size_t)written >= sizeof(chosen)) return DIV_ERR_BOUNDS;
        is_ogg = has_ext(chosen, ".ogg");
    }

    if ((!new_pcm && !(chosen[0] ? load_asset(chosen, is_ogg, &new_pcm, &new_frames) : load_cmp_audio(a->sound_cmp_path, &a->sound_archive, (uint32_t)cmp_idx, &new_pcm, &new_frames))) || !new_pcm || !new_frames) {
        free(new_pcm);
        return DIV_ERR_INVALID;
    }

    /* Stop old music voice BEFORE freeing its PCM buffer (zero UAF). */
    if (a->music_voice_id != 0u) {
        (void)div_eax_dsp_stop_voice(&a->dsp, a->music_voice_id);
        a->music_voice_id = 0u;
    }
    free(a->music_pcm);
    a->music_pcm = new_pcm;
    a->music_frames = new_frames;
    a->music_loaded = true;
    a->music_track_index = track_idx;
    a->loaded_music_track_index = track_idx;
    a->music_voice_id = play_voice(a, a->music_pcm, a->music_frames,
                                   0.45f * a->music_vol * (1.0f - a->music_fade_t), true);
    return DIV_OK;
}

div_status_t div_live_audio_load_bd_act_voice(div_live_audio_t *a, uint32_t act)
{
    if (!a || !a->is_bd || !a->data_root[0] || act < 1u || act > 4u) return DIV_ERR_INVALID;
    if (a->active_voice_id) (void)div_eax_dsp_stop_voice(&a->dsp, a->active_voice_id);
    a->active_voice_id = 0u;
    free(a->voice_pcm); a->voice_pcm = NULL; a->voice_frames = 0u;
    free(a->voice_blob); a->voice_blob = NULL; a->voice_blob_size = 0u;
    div_cmp_free(&a->voice_archive); a->voice_index_loaded = false;
    a->voice_cmp_path[0] = '\0'; a->active_bd_voice_act = 0u;
    char rel[64], path[PATH_CAP];
    snprintf(rel, sizeof(rel), "Acts/Act%u/Voice/voice.cmp", act);
    if (!resolve_path(path, a->data_root, rel) || !parse_cmp_header_streaming(path, &a->voice_archive))
        return DIV_ERR_INVALID;
    snprintf(a->voice_cmp_path, sizeof(a->voice_cmp_path), "%s", path);
    a->voice_index_loaded = true; a->active_bd_voice_act = act;
    return DIV_OK;
}

static div_status_t play_voice_entry_index(div_live_audio_t *a, uint32_t idx)
{
    if (idx >= a->voice_archive.count) return DIV_ERR_BOUNDS;
    const div_cmp_entry_t *e = &a->voice_archive.entries[idx];
    if (e->size == 0u || e->size > 16u * 1024u * 1024u) return DIV_ERR_BOUNDS;

    uint8_t *raw = malloc(e->size);
    if (!raw) return DIV_ERR_INTERNAL;
    size_t got = 0;
    if (a->voice_blob != NULL) {
        if (div_cmp_read_entry(&a->voice_archive, a->voice_blob, a->voice_blob_size, idx, raw, e->size, &got) != DIV_OK) {
            free(raw);
            return DIV_ERR_INVALID;
        }
    } else {
        FILE *f = fopen(a->voice_cmp_path, "rb");
        if (!f) { free(raw); return DIV_ERR_INVALID; }
        bool ok = fseek(f, (long)e->offset, SEEK_SET) == 0 && fread(raw, 1, e->size, f) == e->size;
        fclose(f);
        if (!ok) { free(raw); return DIV_ERR_INVALID; }
        got = e->size;
    }

    div_audio_payload_kind_t kind = div_cmp_detect_format(raw, got);
    float *new_pcm = NULL;
    uint32_t new_frames = 0;
    div_status_t st = DIV_ERR_UNSUPPORTED;
    if (kind == DIV_PAYLOAD_WAV) {
        st = div_live_audio_decode_wav(raw, got, &new_pcm, &new_frames);
    } else if (kind == DIV_PAYLOAD_OGG) {
        st = div_live_audio_decode_ogg(raw, got, &new_pcm, &new_frames);
    }
    free(raw);
    if (st != DIV_OK || !new_pcm || !new_frames) {
        free(new_pcm);
        return st == DIV_OK ? DIV_ERR_INVALID : st;
    }

    /* Stop any active voice BEFORE freeing its backing PCM buffer (zero UAF). */
    if (a->active_voice_id != 0u) {
        (void)div_eax_dsp_stop_voice(&a->dsp, a->active_voice_id);
        a->active_voice_id = 0u;
    }
    free(a->voice_pcm);
    a->voice_pcm = new_pcm;
    a->voice_frames = new_frames;
    a->active_voice_id = play_voice(a, a->voice_pcm, a->voice_frames, 0.85f * a->sfx_vol, false);
    return DIV_OK;
}

div_status_t div_live_audio_play_voice_name(div_live_audio_t *a, const char *cue_name)
{
    if (!a || !a->initialized || !cue_name || !cue_name[0]) return DIV_ERR_INVALID;
    if (!a->voice_index_loaded || !a->voice_archive.count) return DIV_ERR_UNSUPPORTED;
    int32_t idx = div_cmp_find_by_name(&a->voice_archive, cue_name);
    if (idx < 0) return DIV_ERR_BOUNDS;
    div_status_t st = play_voice_entry_index(a, (uint32_t)idx);
    if (st == DIV_OK) snprintf(a->last_voice_cue_name, sizeof a->last_voice_cue_name, "%s", cue_name);
    return st;
}

div_status_t div_live_audio_play_voice_cue(div_live_audio_t *a, uint32_t voice_cue_id)
{
    if (!a || !a->initialized) return DIV_ERR_INVALID;
    if (!a->voice_index_loaded || !a->voice_archive.count) return DIV_ERR_UNSUPPORTED;
    if (!a->is_bd && voice_cue_id > 0u) {
        char name[64];
        snprintf(name, sizeof name, "voice\\mv_%u.ogg", voice_cue_id);
        int32_t idx = div_cmp_find_by_name(&a->voice_archive, name);
        if (idx < 0) {
            snprintf(name, sizeof name, "voice\\mv_%u_1.ogg", voice_cue_id);
            idx = div_cmp_find_by_name(&a->voice_archive, name);
        }
        if (idx >= 0) {
            div_status_t st = play_voice_entry_index(a, (uint32_t)idx);
            if (st == DIV_OK) {
                a->last_voice_cue_id = voice_cue_id;
                snprintf(a->last_voice_cue_name, sizeof a->last_voice_cue_name, "%s", name);
            }
            return st;
        }
    }
    const div_cmp_entry_t *first = &a->voice_archive.entries[0];
    char dec[DIV_MAX_NAME_LEN];
    if (div_cmp_decode_name_default(first->raw_name, first->name_len, dec, sizeof dec, NULL) != DIV_OK) dec[0] = '\0';
    const char *names[] = {dec, first->raw_name};
    for (unsigned i = 0; i < 2; ++i) {
        const char *name = names[i];
        if (strlen(name) >= 6u && tolower((unsigned char)name[0]) == 'v' && tolower((unsigned char)name[1]) == 'o' &&
            tolower((unsigned char)name[2]) == 'i' && tolower((unsigned char)name[3]) == 'c' &&
            tolower((unsigned char)name[4]) == 'e' && (name[5] == '\\' || name[5] == '/' || name[5] == '_')) return DIV_ERR_BOUNDS;
    }
    if (voice_cue_id >= a->voice_archive.count) return DIV_ERR_BOUNDS;
    div_status_t st = play_voice_entry_index(a, voice_cue_id);
    if (st == DIV_OK) a->last_voice_cue_id = voice_cue_id;
    return st;
}

void div_live_audio_push_pcm_s16(div_live_audio_t *a, const int16_t *pcm, size_t frames, uint32_t sample_rate, uint32_t channels)
{
    if (!a || !a->initialized || !pcm || frames == 0u || sample_rate == 0u || channels == 0u) return;
    double sum = 0.0;
    size_t n = frames * channels;
    for (size_t i = 0; i < n; ++i) {
        double v = (double)pcm[i] / 32768.0;
        sum += v * v;
    }
    a->frames_mixed += (uint64_t)frames;
    a->rms_accum += sum;
    a->rms_samples += (uint64_t)n;
    double rms = sqrt(sum / (double)n);
    if (rms > a->peak_rms) a->peak_rms = rms;
    al_api_t api; void *prev;
    if (a->oal_streaming && (channels == 1u || channels == 2u) &&
        al_api(&a->oal, &api) && al_enter(&api, a->oal.context, &prev)) {
        int processed = 0, queued = 0, state = 0;
        api.get_source(a->oal_source, 0x1015, &queued);
        api.get_source(a->oal_source, 0x1016, &processed);
        while (processed-- > 0 && queued > 0) {
            unsigned b = 0; api.unqueue(a->oal_source, 1, &b);
            unsigned index = 0;
            while (index < (unsigned)queued && a->oal_buffers[index] != b) index++;
            if (index == (unsigned)queued) { a->oal_streaming = false; break; }
            for (unsigned j = index; j + 1u < (unsigned)queued; ++j) a->oal_buffers[j] = a->oal_buffers[j + 1u];
            a->oal_buffers[--queued] = b;
        }
        if (a->oal_streaming && queued >= 0 && queued < 4 && !a->muted) {
            unsigned b = a->oal_buffers[queued];
            int fmt = (channels == 2u) ? 0x1103 : 0x1101;
            api.buffer_data(b, fmt, pcm, (int)(n * sizeof(int16_t)), (int)sample_rate);
            api.queue(a->oal_source, 1, &b);
        }
        api.get_source(a->oal_source, 0x1010, &state);
        if (state != 0x1012) api.play(a->oal_source);
        al_leave(&api, prev);
    }
#if defined(__linux__)
    else if (a->alsa_streaming && a->alsa_pcm && a->alsa_writei && channels == 2u && !a->muted) {
        long r = a->alsa_writei(a->alsa_pcm, pcm, (unsigned long)frames);
        if ((r == -EPIPE || r == -ESTRPIPE) && a->alsa_prepare) (void)a->alsa_prepare(a->alsa_pcm);
    }
#endif
}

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
#if defined(__linux__)
        else if (a->alsa_streaming && a->alsa_pcm && a->alsa_writei && !a->muted) {
            long r = a->alsa_writei(a->alsa_pcm, samples, (unsigned long)n);
            if ((r == -EPIPE || r == -ESTRPIPE) && a->alsa_prepare) (void)a->alsa_prepare(a->alsa_pcm);
        }
#endif
        frames-=n;
    }
}
void div_live_audio_set_muted(div_live_audio_t *a,bool muted) { if (a) a->muted=muted; }
void div_live_audio_shutdown(div_live_audio_t *a)
{
    if (!a) return;
    if (a->active_voice_id != 0u) (void)div_eax_dsp_stop_voice(&a->dsp, a->active_voice_id);
    if (a->music_voice_id != 0u) (void)div_eax_dsp_stop_voice(&a->dsp, a->music_voice_id);
    if (a->combat_voice_id != 0u) (void)div_eax_dsp_stop_voice(&a->dsp, a->combat_voice_id);
    al_api_t api; void *prev; if (a->oal_streaming && al_api(&a->oal,&api) && al_enter(&api,a->oal.context,&prev)) { api.delete_sources(1,&a->oal_source); api.delete_buffers(4,a->oal_buffers); al_leave(&api,prev); }
#if defined(__linux__)
    if (a->alsa_pcm && a->alsa_close) (void)a->alsa_close(a->alsa_pcm);
    if (a->alsa_lib) lib_close(a->alsa_lib);
#endif
    div_openal_bridge_shutdown(&a->oal);
    free(a->voice_pcm); free(a->voice_blob);
    div_cmp_free(&a->voice_archive);
    div_cmp_free(&a->sound_archive);
    div_music_free(&a->music_table);
    div_reverbs_free(&a->reverbs);
    div_reverb_regions_free(&a->reverb_regions);
    for (unsigned i = 0; i < DIV_LIVE_AUDIO_SFX_CACHE; ++i) {
        for (unsigned j = 0; j < DIV_AUDIO_MAX_VOICES; ++j)
            if (a->sfx_cache[i].pcm && a->dsp.voices[j].active && a->dsp.voices[j].desc.pcm == a->sfx_cache[i].pcm)
                (void)div_eax_dsp_stop_voice(&a->dsp, a->dsp.voices[j].id);
        free(a->sfx_cache[i].pcm);
    }
    free(a->music_pcm); free(a->combat_music_pcm); free(a->ambient_pcm);
    for (unsigned i=0;i<DIV_LIVE_AUDIO_MAX_SFX;i++) free(a->sfx_pcm[i]);
    memset(a,0,sizeof(*a));
}
