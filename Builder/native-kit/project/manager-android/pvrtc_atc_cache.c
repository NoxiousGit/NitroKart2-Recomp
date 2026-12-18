#define _POSIX_C_SOURCE 200809L
#include "pvrtc_atc_cache.h"
#include <GLES/gl.h>
#include <android/log.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef NK2_HD
#include <jni.h>
#endif

enum { HEADER_SIZE=48, RECORD_SIZE=40, CHAIN_SIZE=32, HD_CHAIN_SIZE=44, LEVEL_SIZE=20, MAX_LEVELS=13,
       ATC_RGB=0x8c92, ATC_RGBA=0x87ee, ATC_EXPLICIT=0x8c93, ETC1_RGB=0x8d64 };

struct Nk2AtcCache {
    const uint8_t *data;
    size_t size;
    uint32_t count;
    uint64_t failed_records[8];
    bool chains;
    bool hd;
    const uint8_t *active;
    unsigned staged_count;
    size_t staged_size;
#ifndef NK2_RELEASE_STAGING
    size_t staging_capacity;
#endif
    uint8_t *staging;
};

static uint32_t word(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

static unsigned format_bit(uint32_t format) {
    if (format==ATC_RGB) return NK2_ATC_RGB_PASSED;
    if (format==ATC_RGBA) return NK2_ATC_RGBA_PASSED;
    if (format==ATC_EXPLICIT) return NK2_ATC_EXPLICIT_PASSED;
    if (format==ETC1_RGB) return NK2_ETC1_PASSED;
    return 0;
}

static uint64_t fingerprint(const void *pixels, uint32_t size) {
    const uint8_t *src=pixels;
    uint64_t hash=UINT64_C(14695981039346656037);
    for (uint32_t i=0;i<size;++i) hash=(hash^src[i])*UINT64_C(1099511628211);
    return hash;
}

static uint64_t signature(const uint8_t *row) { return word(row) | (uint64_t)word(row+4)<<32; }

static unsigned chain_stride(const Nk2AtcCache *cache) {
    return cache->hd ? HD_CHAIN_SIZE : cache->chains ? CHAIN_SIZE : RECORD_SIZE;
}

static bool failed_record(const Nk2AtcCache *cache,const uint8_t *record) {
    size_t index=(record-cache->data-HEADER_SIZE)/chain_stride(cache);
    return cache->failed_records[index/64] & (UINT64_C(1)<<(index%64));
}

static void mark_failed_record(Nk2AtcCache *cache,const uint8_t *record) {
    size_t index=(record-cache->data-HEADER_SIZE)/chain_stride(cache);
    cache->failed_records[index/64]|=UINT64_C(1)<<(index%64);
}

static uint32_t mip_side(uint32_t size, unsigned mip) { return size>>mip ? size>>mip : 1; }

static uint32_t pvrtc_bytes(uint32_t w,uint32_t h) { return (w<8?8:w)*(h<8?8:h)/2; }

static uint32_t block_bytes(uint32_t w,uint32_t h,uint32_t format) {
    return ((w+3)/4)*((h+3)/4)*(format==ATC_RGBA || format==ATC_EXPLICIT ? 16 : 8);
}

static bool side_valid(uint32_t n) { return n && n<=4096 && !(n&(n-1)); }

static int compare_base(const uint8_t *row, uint64_t digest, uint32_t format, uint32_t width, uint32_t height) {
    if (signature(row)!=digest) return signature(row)<digest ? -1 : 1;
    if (word(row+8)!=format) return word(row+8)<format ? -1 : 1;
    if (word(row+12)!=width) return word(row+12)<width ? -1 : 1;
    if (word(row+16)!=height) return word(row+16)<height ? -1 : 1;
    return 0;
}

static bool valid_chains(const uint8_t *data, size_t size, uint32_t count) {
    if (count>512 || word(data+44)!=CHAIN_SIZE || size<HEADER_SIZE+CHAIN_SIZE*count) return false;
    size_t directory=HEADER_SIZE+CHAIN_SIZE*count;
    for (uint32_t i=0;i<count;++i) {
        const uint8_t *chain=data+HEADER_SIZE+CHAIN_SIZE*i;
        uint32_t format=word(chain+8), w=word(chain+12), h=word(chain+16), levels=word(chain+24);
        if ((format!=0x8c00 && format!=0x8c02) || !side_valid(w) || !side_valid(h) ||
            !format_bit(word(chain+20)) || !levels || levels>MAX_LEVELS ||
            (levels>1 && levels!=32u-(unsigned)__builtin_clz(w>h?w:h)) || word(chain+28)!=directory ||
            LEVEL_SIZE*levels>size-directory) return false;
        if (i && compare_base(chain-CHAIN_SIZE,signature(chain),format,w,h)>=0) return false;
        if (signature(data+directory)!=signature(chain)) return false;
        directory+=LEVEL_SIZE*levels;
    }
    size_t payload=directory;
    for (uint32_t i=0;i<count;++i) {
        const uint8_t *chain=data+HEADER_SIZE+CHAIN_SIZE*i;
        const uint8_t *level=data+word(chain+28);
        for (unsigned j=0;j<word(chain+24);++j,level+=LEVEL_SIZE) {
            uint32_t w=mip_side(word(chain+12),j), h=mip_side(word(chain+16),j);
            uint32_t bytes=block_bytes(w,h,word(chain+20));
            if (word(level+8)!=pvrtc_bytes(w,h) || word(level+12)!=payload || word(level+16)!=bytes ||
                bytes>size-payload) return false;
            payload+=bytes;
        }
    }
    return payload==size;
}

static bool valid_hd_chains(const uint8_t *data, size_t size, uint32_t count) {
    if (count>512 || word(data+44)!=HD_CHAIN_SIZE || size<HEADER_SIZE+HD_CHAIN_SIZE*count) return false;
    size_t directory=HEADER_SIZE+HD_CHAIN_SIZE*count;
    for (uint32_t i=0;i<count;++i) {
        const uint8_t *chain=data+HEADER_SIZE+HD_CHAIN_SIZE*i;
        uint32_t format=word(chain+8), w=word(chain+12), h=word(chain+16);
        uint32_t codec=word(chain+20), levels=word(chain+24), scale=word(chain+32);
        bool rgba=false;
#ifdef NK2_RASTER_HD
        rgba=format==GL_RGBA;
#endif
        unsigned sprite_bytes=rgba ? 4u : 0u;
        bool scale_valid=scale==2 || scale==4;
#ifdef NK2_RASTER_3
        if (format==GL_UNSIGNED_SHORT_4_4_4_4) sprite_bytes=2;
        scale_valid=scale_valid || scale==8;
#endif
        if ((format!=0x8c00 && format!=0x8c02 && !sprite_bytes) || !side_valid(w) || !side_valid(h) ||
            (codec && codec!=ATC_RGB && codec!=ATC_RGBA) || !scale_valid ||
            w*scale>2048 || h*scale>2048 || levels!=(sprite_bytes ? 1u : 32u-(unsigned)__builtin_clz(w>h?w:h)) ||
            word(chain+28)!=directory || LEVEL_SIZE*levels>size-directory) return false;
        if (i && compare_base(chain-HD_CHAIN_SIZE,signature(chain),format,w,h)>=0) return false;
        if (signature(data+directory)!=signature(chain)) return false;
        for (unsigned j=0;j<levels;++j,directory+=LEVEL_SIZE) {
            const uint8_t *level=data+directory;
            if (word(level+8)!=(sprite_bytes ? w*h*sprite_bytes : pvrtc_bytes(mip_side(w,j),mip_side(h,j))) ||
                word(level+12) || word(level+16)) return false;
        }
    }
    size_t payload=directory;
    for (uint32_t i=0;i<count;++i) {
        const uint8_t *chain=data+HEADER_SIZE+HD_CHAIN_SIZE*i;
        uint32_t scale=word(chain+32), w=word(chain+12)*scale, h=word(chain+16)*scale;
        uint32_t codec=word(chain+20);
        if (word(chain+36)!=payload || (!codec && word(chain+40))) return false;
        for (unsigned plane=0;plane<(codec ? 2u : 1u);++plane) {
            if (plane && word(chain+40)!=payload) return false;
            for (unsigned j=0;j<32u-(unsigned)__builtin_clz(w>h?w:h);++j) {
                uint32_t mw=mip_side(w,j), mh=mip_side(h,j);
                size_t bytes=plane ? block_bytes(mw,mh,codec) : 4u*mw*mh;
                if (bytes>size-payload) return false;
                payload+=bytes;
            }
        }
    }
    return payload==size;
}

static Nk2AtcCache *open_cache(const char *path, bool hd) {
    static const uint8_t version[]={ 'N','K','2','A','T','C','1',0 };
    static const uint8_t chains[]={ 'N','K','2','A','T','C','2',0 };
    static const uint8_t hd_chains[]={ 'N','K','2','H','D','T','1',0 };
    static const uint8_t volume_hash[]={
        0x1c,0xd1,0x5a,0xf3,0x41,0x62,0xa6,0x5b,0x5f,0x86,0x35,0xa0,0x2a,0x11,0x36,0x0e,
        0x9c,0xc5,0x42,0x7a,0x84,0x42,0x4a,0xf3,0x6c,0xbc,0xc1,0x53,0x9b,0x20,0xc4,0x7b
    };
    if (!path || !*path) return NULL;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return NULL;
    struct stat st;
    const uint8_t *data=MAP_FAILED;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>=HEADER_SIZE && st.st_size<=128*1024*1024)
        data=mmap(NULL,(size_t)st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (data==MAP_FAILED) return NULL;

    size_t size=(size_t)st.st_size;
    uint32_t count=word(data+40);
    bool grouped=hd || !memcmp(data,chains,sizeof chains);
    if (memcmp(data+8,volume_hash,sizeof volume_hash) || !count) goto invalid;
    if (hd) {
        if (memcmp(data,hd_chains,sizeof hd_chains) || !valid_hd_chains(data,size,count)) goto invalid;
    } else if (grouped) {
        if (!valid_chains(data,size,count)) goto invalid;
    } else {
    if (memcmp(data,version,sizeof version) ||
        !count || count>14 || word(data+44)!=RECORD_SIZE || size<HEADER_SIZE+RECORD_SIZE*count) goto invalid;
    size_t cursor=HEADER_SIZE+RECORD_SIZE*count;
    for (uint32_t i=0;i<count;++i) {
        const uint8_t *r=data+HEADER_SIZE+RECORD_SIZE*i;
        uint32_t src=word(r+20), dst=word(r+28);
        uint32_t bytes=1024u*1024/(dst==ATC_RGB ? 2 : 1);
        if (word(r+8) || word(r+12)!=1024 || word(r+16)!=1024 || (src!=0x8c00 && src!=0x8c02) ||
            word(r+24)!=1024u*1024/2 || (dst!=ATC_RGB && dst!=ATC_RGBA) || word(r+32)!=cursor ||
            word(r+36)!=bytes || bytes>size-cursor) goto invalid;
        cursor+=bytes;
    }
    if (cursor!=size) goto invalid;
    }
    Nk2AtcCache *cache=malloc(sizeof *cache);
    if (!cache) goto invalid;
    *cache=(Nk2AtcCache){.data=data,.size=size,.count=count,.chains=grouped,.hd=hd};
    return cache;
invalid:
    munmap((void *)data,size);
    return NULL;
}

Nk2AtcCache *nk2_atc_open(const char *path) { return open_cache(path,false); }
Nk2AtcCache *nk2_hd_open(const char *path) { return open_cache(path,true); }

#ifdef NK2_HUD_25
size_t nk2_hd_release_payload_pages(Nk2AtcCache *cache) {
    if (!cache || !cache->hd || cache->active) return 0;
    long result=sysconf(_SC_PAGESIZE);
    if (result<=0) return 0;
    const size_t page=(size_t)result;
    const size_t first=word(cache->data+HEADER_SIZE+36);
    const size_t start=((first+page-1)/page)*page;
    if (start>=cache->size) return 0;
    size_t size=cache->size-start;
    // Drop the process mappings of clean payload pages. The file and its
    // directory stay mapped, and the kernel can keep the file cache warm.
    return madvise((void *)(cache->data+start),size,MADV_DONTNEED)==0 ? size : 0;
}
#endif

void nk2_atc_close(Nk2AtcCache *cache) {
    if (!cache) return;
    munmap((void *)cache->data,cache->size);
    free(cache->staging);
    free(cache);
}

#ifdef NK2_HD
JNIEXPORT jboolean JNICALL Java_org_nitrokart2_manager_LauncherActivity_validateHdTextureTable(
        JNIEnv *env,jclass cls,jstring file) {
    (void)cls;
    if (!file) return JNI_FALSE;
    const char *path=(*env)->GetStringUTFChars(env,file,NULL);
    if (!path) return JNI_FALSE;
    Nk2AtcCache *cache=nk2_hd_open(path);
    (*env)->ReleaseStringUTFChars(env,file,path);
    if (!cache) return JNI_FALSE;
    nk2_atc_close(cache);
    return JNI_TRUE;
}
#endif

static bool upload_pilot(Nk2AtcCache *cache, unsigned formats, const uint32_t w[8], const void *pixels) {
    if (!cache || !formats || w[0]!=GL_TEXTURE_2D || w[1] || w[3]!=1024 || w[4]!=1024 ||
        w[5] || w[6]!=1024u*1024/2 || !pixels) return false;
    uint64_t hash=fingerprint(pixels,w[6]);
    for (uint32_t i=0;i<cache->count;++i) {
        const uint8_t *r=cache->data+HEADER_SIZE+RECORD_SIZE*i;
        uint32_t format=word(r+28);
        unsigned bit=format_bit(format);
        if (word(r)!=(uint32_t)hash || word(r+4)!=(uint32_t)(hash>>32) || word(r+20)!=w[2] ||
            !(bit&formats) || failed_record(cache,r)) continue;
        GLsizei bytes=(GLsizei)word(r+36);
        glCompressedTexImage2D(GL_TEXTURE_2D,0,format,1024,1024,0,bytes,cache->data+word(r+32));
        GLenum error=glGetError();
        if (error) {
            mark_failed_record(cache,r);
            __android_log_print(ANDROID_LOG_WARN,"NK2Manager","atc_fallback source=%016llx format=%x error=%x",
                                (unsigned long long)hash,format,error);
            return false;
        }
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","atc_upload=%016llx format=%x size=1024x1024 bytes=%d rgba_bytes=4194304",
                            (unsigned long long)hash,format,bytes);
        return true;
    }
    return false;
}

static void finish_chain(Nk2AtcCache *cache) {
#ifdef NK2_RELEASE_STAGING
    free(cache->staging);
    cache->staging=NULL;
#endif
    cache->active=NULL;
    cache->staged_count=0;
    cache->staged_size=0;
}

bool nk2_atc_flush(Nk2AtcCache *cache,Nk2TextureFallback fallback,void *owner) {
    if (!cache || !cache->active) return true;
    const uint8_t *chain=cache->active;
    size_t offset=0;
    bool ok=true;
    for (unsigned j=0;j<cache->staged_count;++j) {
        uint32_t w=mip_side(word(chain+12),j), h=mip_side(word(chain+16),j);
        uint32_t bytes=pvrtc_bytes(w,h);
        uint32_t words[8]={GL_TEXTURE_2D,j,word(chain+8),w,h,0,bytes,0};
        if (!fallback(owner,words,cache->staging+offset)) ok=false;
        offset+=bytes;
    }
    finish_chain(cache);
    return ok;
}

static const uint8_t *find_chain(Nk2AtcCache *cache,const uint32_t w[8],uint64_t digest) {
    uint32_t first=0,end=cache->count;
    while (first<end) {
        uint32_t middle=first+(end-first)/2;
        const uint8_t *row=cache->data+HEADER_SIZE+chain_stride(cache)*middle;
        int order=compare_base(row,digest,w[2],w[3],w[4]);
        if (!order) return row;
        if (order<0) first=middle+1;
        else end=middle;
    }
    return NULL;
}

static bool chain_matches_render_reference(uint64_t source,uint32_t format) {
    // The Galaxy renders dark bands on beach.png and beachroad.png in ATC RGB.
    // Their original PVRTC mip chains decoded to RGBA8 render correctly.
    // Match the verified source bytes so GL object reuse cannot affect the choice.
    return format!=ATC_RGB ||
           (source!=UINT64_C(0xd13c41c8b2859245) && source!=UINT64_C(0xecd03c8a92cfdb66));
}

static Nk2AtcResult upload_single_level(Nk2AtcCache *cache,const uint8_t *chain) {
    const uint8_t *row=cache->data+word(chain+28);
    uint32_t format=word(chain+20), width=word(chain+12), height=word(chain+16), bytes=word(row+16);
    glCompressedTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,bytes,cache->data+word(row+12));
    GLenum error=glGetError();
    if (error) {
        mark_failed_record(cache,chain);
        __android_log_print(ANDROID_LOG_WARN,"NK2Manager","atc_chain_fallback source=%016llx format=%x mip=0 error=%x",
                            (unsigned long long)signature(chain),format,error);
        return NK2_ATC_BYPASS;
    }
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","atc_chain_upload=%016llx format=%x size=%ux%u levels=1 bytes=%u rgba_bytes=%u",
                        (unsigned long long)signature(chain),format,width,height,bytes,width*height*4);
    return NK2_ATC_HANDLED;
}

static bool stage_matches(const Nk2AtcCache *cache, const uint32_t w[8], uint64_t digest) {
    const uint8_t *chain=cache->active;
    unsigned j=cache->staged_count;
    const uint8_t *row=cache->data+word(chain+28)+LEVEL_SIZE*j;
    return w[1]==j && word(chain+8)==w[2] && mip_side(word(chain+12),j)==w[3] &&
           mip_side(word(chain+16),j)==w[4] && word(row+8)==w[6] && signature(row)==digest;
}

static bool upload_hd_chain(const Nk2AtcCache *cache,const uint8_t *chain,uint32_t codec,bool base_only) {
    uint32_t scale=word(chain+32), w=word(chain+12)*scale, h=word(chain+16)*scale;
    const uint8_t *pixels=cache->data+word(chain+(codec ? 40 : 36));
    unsigned levels=base_only ? 1 : 32u-(unsigned)__builtin_clz(w>h?w:h);
#ifdef NK2_HUD_25
    const uint8_t *first=pixels;
    struct timespec start={0}, end={0};
    clock_gettime(CLOCK_MONOTONIC,&start);
#endif
    for (unsigned j=0;j<levels;++j) {
        uint32_t mw=mip_side(w,j), mh=mip_side(h,j);
        if (codec) {
            uint32_t bytes=block_bytes(mw,mh,codec);
            glCompressedTexImage2D(GL_TEXTURE_2D,j,codec,mw,mh,0,bytes,pixels);
            pixels+=bytes;
        } else {
            glTexImage2D(GL_TEXTURE_2D,j,GL_RGBA,mw,mh,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
            pixels+=4u*mw*mh;
        }
        if (glGetError()!=GL_NO_ERROR) return false;
    }
#ifdef NK2_RASTER_HD
    GLint texture=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
#ifdef NK2_HUD_25
    clock_gettime(CLOCK_MONOTONIC,&end);
    int64_t elapsed=((int64_t)end.tv_sec-start.tv_sec)*1000000+(end.tv_nsec-start.tv_nsec)/1000;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","hd_texture=%016llx size=%ux%u format=%x texture=%d levels=%u bytes=%zu upload_us=%lld",
                        (unsigned long long)signature(chain),w,h,codec ? codec : GL_RGBA,texture,levels,
                        (size_t)(pixels-first),(long long)elapsed);
#else
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","hd_texture=%016llx size=%ux%u format=%x texture=%d levels=%u",
                        (unsigned long long)signature(chain),w,h,codec ? codec : GL_RGBA,texture,levels);
#endif
#else
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","hd_texture=%016llx size=%ux%u format=%x",
                        (unsigned long long)signature(chain),w,h,codec ? codec : GL_RGBA);
#endif
    return true;
}

#ifdef NK2_RASTER_HD
bool nk2_hd_submit_sprite(Nk2AtcCache *const *tables,size_t count,uint32_t width,uint32_t height,uint32_t type,
                          const void *pixels,bool base_only) {
    if (!pixels || !side_valid(width) || !side_valid(height) || width>1024 || height>1024) return false;
    unsigned size=type==GL_UNSIGNED_BYTE ? 4u : 0u;
#ifdef NK2_RASTER_3
    if (type==GL_UNSIGNED_SHORT_4_4_4_4) size=2;
#endif
    if (!size) return false;
    const uint32_t identity[8]={GL_TEXTURE_2D,0,size==4 ? GL_RGBA : type,width,height,0,width*height*size,0};
    uint64_t digest=0;
    bool hashed=false;
    for (size_t i=0;i<count;++i) {
        Nk2AtcCache *cache=tables[i];
        if (!cache) continue;
        if (!hashed) {
            digest=fingerprint(pixels,identity[6]);
            hashed=true;
        }
        const uint8_t *chain=find_chain(cache,identity,digest);
        if (!chain || failed_record(cache,chain)) continue;
        if (upload_hd_chain(cache,chain,0,base_only)) return true;
        mark_failed_record(cache,chain);
    }
    return false;
}
#endif

Nk2AtcResult nk2_atc_submit(Nk2AtcCache *cache,unsigned formats,const uint32_t w[8],const void *pixels,
                           Nk2TextureFallback fallback,void *owner) {
    if (!cache) return NK2_ATC_BYPASS;
    if (!cache->chains) return upload_pilot(cache,formats,w,pixels) ? NK2_ATC_HANDLED : NK2_ATC_BYPASS;
    bool eligible=(formats || cache->hd) && pixels && w[0]==GL_TEXTURE_2D && (w[2]==0x8c00 || w[2]==0x8c02) &&
                  side_valid(w[3]) && side_valid(w[4]) && !w[5] && pvrtc_bytes(w[3],w[4])==w[6];
    uint64_t digest=eligible && (!w[1] || cache->active) ? fingerprint(pixels,w[6]) : 0;
    if (cache->active && (!eligible || !stage_matches(cache,w,digest)) && !nk2_atc_flush(cache,fallback,owner))
        return NK2_ATC_ERROR;
    if (!cache->active) {
        if (!eligible || w[1]) return NK2_ATC_BYPASS;
        const uint8_t *chain=find_chain(cache,w,digest);
        if (!chain || (!cache->hd && !(formats&format_bit(word(chain+20)))) || failed_record(cache,chain))
            return NK2_ATC_BYPASS;
        if (!cache->hd && !chain_matches_render_reference(digest,word(chain+20))) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","atc_chain_render_fallback=%016llx format=%x",
                                (unsigned long long)digest,word(chain+20));
            return NK2_ATC_BYPASS;
        }
        // The caller still owns the original PVRTC bytes and can fall back immediately.
        if (!cache->hd && word(chain+24)==1) return upload_single_level(cache,chain);
        size_t needed=0;
        const uint8_t *row=cache->data+word(chain+28);
        for (unsigned j=0;j<word(chain+24);++j) needed+=word(row+LEVEL_SIZE*j+8);
#ifdef NK2_RELEASE_STAGING
        cache->staging=malloc(needed);
        if (!cache->staging) return NK2_ATC_BYPASS;
#else
        if (needed>cache->staging_capacity) {
            uint8_t *storage=realloc(cache->staging,needed);
            if (!storage) return NK2_ATC_BYPASS;
            cache->staging=storage;
            cache->staging_capacity=needed;
        }
#endif
        cache->active=chain;
    }
    memcpy(cache->staging+cache->staged_size,pixels,w[6]);
    cache->staged_size+=w[6];
    const uint8_t *chain=cache->active;
    if (++cache->staged_count<word(chain+24)) return NK2_ATC_QUEUED;

    if (cache->hd) {
        uint32_t codec=word(chain+20);
        if (((formats&format_bit(codec)) && chain_matches_render_reference(signature(chain),codec) &&
             upload_hd_chain(cache,chain,codec,false)) ||
            upload_hd_chain(cache,chain,0,false)) {
            finish_chain(cache);
            return NK2_ATC_HANDLED;
        }
        mark_failed_record(cache,chain);
#ifdef NK2_RASTER_HD
        __android_log_print(ANDROID_LOG_WARN,"NK2Manager","hd_original_fallback=%016llx",
                            (unsigned long long)signature(chain));
#endif
        return nk2_atc_flush(cache,fallback,owner) ? NK2_ATC_HANDLED : NK2_ATC_ERROR;
    }

    uint32_t format=word(chain+20), width=word(chain+12), height=word(chain+16);
    uint32_t gpu=0,rgba=0;
    const uint8_t *row=cache->data+word(chain+28);
    for (unsigned j=0;j<cache->staged_count;++j,row+=LEVEL_SIZE) {
        uint32_t bytes=word(row+16), mw=mip_side(width,j), mh=mip_side(height,j);
        glCompressedTexImage2D(GL_TEXTURE_2D,j,format,mw,mh,0,bytes,cache->data+word(row+12));
        GLenum error=glGetError();
        if (error) {
            mark_failed_record(cache,chain);
            __android_log_print(ANDROID_LOG_WARN,"NK2Manager","atc_chain_fallback source=%016llx format=%x mip=%u error=%x",
                                (unsigned long long)signature(chain),format,j,error);
            return nk2_atc_flush(cache,fallback,owner) ? NK2_ATC_HANDLED : NK2_ATC_ERROR;
        }
        gpu+=bytes;
        rgba+=mw*mh*4;
    }
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","atc_chain_upload=%016llx format=%x size=%ux%u levels=%u bytes=%u rgba_bytes=%u",
                        (unsigned long long)signature(chain),format,width,height,cache->staged_count,gpu,rgba);
    finish_chain(cache);
    return NK2_ATC_HANDLED;
}
