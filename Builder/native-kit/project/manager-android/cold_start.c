#define _POSIX_C_SOURCE 200809L
#include "application_state.h"
#include <android/log.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/time.h>
#include <unistd.h>

#include "cold_links.inc"

extern uint8_t nk2_context_text[0x1c6000];
int nk2_cold_aot(ApplicationState *state);
enum { host_return = 0x3000a000 };
static pthread_mutex_t launch_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    ApplicationState *s;
    Nk3Runtime *rt;
    uint32_t symbols[symbol_count];
    uint32_t pool, application, delegate, screen, window, bundle, root_string, parent_string, docs_string;
    uint32_t head, mutex, destructors[3][3], destructor_count;
    int archive;
    bool opened;
} Startup;

static uint8_t *address(Startup *b, uint32_t ptr, size_t size, bool write) {
    if (size <= 0x1000 && ptr-0xfffff000u <= 0x1000-size)
        return b->s->bytes + 0x2000 + (ptr-0xfffff000u);
    if (size <= 0x10000 && ptr-0x1c7000u <= 0x10000-size)
        return b->s->bytes + 0x5000 + (ptr-0x1c7000u);
    if (!write && size <= sizeof nk2_context_text && ptr-0x1000u <= sizeof nk2_context_text-size)
        return nk2_context_text + (ptr-0x1000u);
    return size <= UINT32_MAX ? nk2_guest_span(&b->rt->memory, ptr, (uint32_t)size) : NULL;
}

static bool read_exact(int fd, uint8_t *dest, size_t count, off_t offset) {
    size_t done = 0;
    while (done < count) {
        ssize_t n = pread(fd, dest+done, count-done, offset+(off_t)done);
        if (n < 0 && errno==EINTR) continue;
        if (n <= 0) return false;
        done += (size_t)n;
    }
    return true;
}

static bool store_string(Startup *b, uint32_t ptr, const char *text) {
    size_t n = strlen(text)+1;
    uint8_t *out = address(b,ptr,n,true);
    if (!out) return false;
    memcpy(out,text,n);
    return true;
}

static bool equals(Startup *b, uint32_t ptr, const char *text) {
    size_t n = strlen(text)+1;
    const uint8_t *bytes = address(b,ptr,n,false);
    return bytes && !memcmp(bytes,text,n);
}

static bool fresh_object(Startup *b, uint32_t *slot, uint32_t cls, uint32_t size) {
    if (*slot || !(*slot = nk3_alloc(b->rt,size))) return false;
    nk3_put_word(address(b,*slot,4,true),cls);
    return true;
}

static bool objc(Startup *b, uint32_t *r) {
    uint32_t receiver = r[0], sel = r[1];
    if (sel == 0x19cb66) { // alloc
        uint32_t *out = receiver == b->symbols[symbol_NSAutoreleasePool] ? &b->pool :
                        receiver == b->symbols[symbol_UIWindow] ? &b->window : NULL;
        if (!out || !fresh_object(b,out,receiver,8)) return false;
        r[0] = *out;
    } else if (receiver == b->pool && equals(b,sel,"init")) {
        return true;
    } else if (receiver == b->application && (equals(b,sel,"setStatusBarHidden:") ||
                                               equals(b,sel,"setIdleTimerDisabled:"))) {
        if (r[2] != 1) return false;
        r[0] = 0;
    } else if (receiver == b->symbols[symbol_UIScreen] && equals(b,sel,"mainScreen")) {
        if (!fresh_object(b,&b->screen,receiver,8)) return false;
        r[0] = b->screen;
    } else if (receiver == b->window && equals(b,sel,"initWithFrame:")) {
        uint8_t *tail = address(b,r[13],8,false);
        const float dimensions[2] = {320,480};
        if (r[2] || r[3] || !tail || memcmp(tail,dimensions,8)) return false;
    } else if (receiver == b->symbols[symbol_NSBundle] && equals(b,sel,"mainBundle")) {
        if (!fresh_object(b,&b->bundle,receiver,8)) return false;
        r[0] = b->bundle;
    } else if (receiver == b->bundle && equals(b,sel,"resourcePath")) {
        if (!fresh_object(b,&b->root_string,0,8)) return false;
        r[0] = b->root_string;
    } else if (receiver == b->root_string && equals(b,sel,"stringByDeletingLastPathComponent")) {
        if (!fresh_object(b,&b->parent_string,0,8)) return false;
        r[0] = b->parent_string;
    } else if (receiver == b->parent_string && equals(b,sel,"stringByAppendingString:")) {
        if (r[2] != 0x1d2d18 || !equals(b,nk2_image_word(b->s,r[2]+8),"/Documents/") ||
            !fresh_object(b,&b->docs_string,0,8)) return false;
        r[0] = b->docs_string;
    } else if (equals(b,sel,"getCString:")) {
        const char *value = receiver==b->root_string ? "/bundle" : receiver==b->docs_string ? "/Documents/" : NULL;
        if (!value || !store_string(b,r[2],value)) return false;
        r[0] = 0;
    } else return false;
    return true;
}

static bool startup_service(Startup *b) {
    uint32_t *r = b->s->r;
    uint32_t a = r[0], second = r[1], third = r[2], fourth = r[3];
    uint8_t *p;
    switch (r[15]) {
    case 0x195388: { // gettimeofday
        struct timeval now;
        if (second || !(p=address(b,a,8,true)) || gettimeofday(&now,NULL)) return false;
        nk3_put_word(p,(uint32_t)now.tv_sec);
        nk3_put_word(p+4,(uint32_t)now.tv_usec);
        r[0]=0;
        break;
    }
    case 0x19516c: // __cxa_atexit
        if (b->destructor_count >= 3) return false;
        memcpy(b->destructors[b->destructor_count++],r,12);
        r[0]=0;
        break;
    case 0x1957d8: // pthread_mutex_init; guest object identity, host lock used by the middleware
        if (!a || second || b->mutex) return false;
        b->mutex=a;
        r[0]=0;
        break;
    case 0x195754:
        if (!objc(b,r)) return false;
        break;
    case 0x19576c: { // CGRect returned indirectly
        float bounds[4]={0,0,320,480};
        if (second!=b->screen || !equals(b,third,"bounds") || !(p=address(b,a,sizeof bounds,true))) return false;
        memcpy(p,bounds,sizeof bounds);
        break;
    }
    case 0x195130: // UIApplicationMain, transfer into the registered delegate
        if (a!=1 || !(p=address(b,second,8,false)) || nk2_read_le32(p+4) ||
            !equals(b,nk2_read_le32(p),"/bundle/CBNK2") || third || fourth!=0x1d2d28 ||
            !equals(b,nk2_image_word(b->s,fourth+8),"iFuseAppDelegate") ||
            !fresh_object(b,&b->delegate,0x1d2dc4,24) || !fresh_object(b,&b->application,0,8)) return false;
        r[0]=b->delegate; r[1]=0x19ca04; r[2]=b->application;
        r[14]=host_return; r[15]=0x138438;
        return true;
    case 0x1958ec: // strlen
        if (!equals(b,a,"/bundle")) return false;
        r[0]=7;
        break;
    case 0x195868: { // setenv
        bool bundle=equals(b,a,"FUSEAPPPATH");
        if (third!=1 || (!bundle && !equals(b,a,"FUSEAPP_SAVEPATH"))) return false;
        const char *value=bundle?"/bundle/":"/Documents/";
        if (!equals(b,second,value) || !store_string(b,ram_base+(bundle?0x1000:0x1040),value)) return false;
        r[0]=0;
        break;
    }
    case 0x19513c:
    case 0x195154: // SjLj registration and unregistration
        p=address(b,a,44,true);
        if (!p || nk2_read_le32(p+24)!=b->symbols[symbol_gxx_personality_sj0]) return false;
        if (r[15]==0x19513c) {
            if (a==b->head) return false;
            nk3_put_word(p,b->head);
            b->head=a;
        } else {
            if (a!=b->head) return false;
            b->head=nk2_read_le32(p);
        }
        r[0]=0;
        break;
    case 0x1956f4: // malloc with the same alignment as later guest allocations
        if (!a || a>UINT32_MAX-15 || !(r[0]=nk3_alloc(b->rt,(a+15u)&~15u))) return false;
        break;
    case 0x19534c:
        if (!equals(b,a,"FUSEAPPPATH")) return false;
        r[0]=ram_base+0x1000;
        break;
    case 0x1958a4:
        if (!equals(b,second,"%s%s") || !equals(b,third,"/bundle/") || !equals(b,fourth,"data.vfs") ||
            !store_string(b,a,"/bundle/data.vfs")) return false;
        r[0]=16;
        break;
    case 0x195784:
        if (!equals(b,a,"/bundle/data.vfs") || second || b->opened || lseek(b->archive,0,SEEK_SET)!=0) return false;
        b->opened=true; r[0]=3;
        break;
    case 0x195808: {
        if (!b->opened || a!=3 || !(p=address(b,second,third,true))) return false;
        ssize_t n;
        do { n=read(b->archive,p,third); } while (n<0 && errno==EINTR);
        if (n<0) return false;
        r[0]=(uint32_t)n;
        break;
    }
    default: return false;
    }
    r[15]=r[14]&~1u;
    b->s->cpsr=(b->s->cpsr&~32u)|((r[14]&1u)<<5);
    return true;
}

static bool run_to(Startup *b, uint32_t entry, uint32_t until) {
    uint32_t *r=b->s->r;
    r[15]=entry&~1u;
    b->s->cpsr=(b->s->cpsr&~32u)|((entry&1u)<<5);
    for (unsigned hops=0; hops<2000; ++hops) {
        int rc=nk2_cold_aot(b->s);
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","cold rc=%d pc=%x lr=%x",rc,r[15],r[14]);
            return false;
        }
        if (r[15]==until) return true;
        if (r[15]>=0x19507c && !startup_service(b)) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","cold import=%x lr=%x a=%x b=%x",r[15],r[14],r[0],r[1]);
            return false;
        }
    }
    return false;
}

static bool cold_launch(Startup *b, int image) {
    if (!read_exact(image,nk2_context_text,sizeof nk2_context_text,0) ||
        !read_exact(image,b->s->bytes+0x5000,0xf000,0x1c6000)) return false;
    for (unsigned i=0;i<symbol_count;++i) {
        if (!(b->symbols[i]=nk3_alloc(b->rt,8))) return false;
        if (i>=symbol_kCFRunLoopCommonModes) {
            uint32_t object=nk3_alloc(b->rt,8);
            if (!object) return false;
            nk3_put_word(address(b,b->symbols[i],4,true),object);
        }
    }
    for (size_t i=0;i<sizeof local_bindings/sizeof *local_bindings;++i)
        nk3_put_word(b->s->bytes+0x5000+(local_bindings[i][0]-0x1c7000),local_bindings[i][1]);
    for (size_t i=0;i<sizeof host_slots/sizeof *host_slots;++i)
        nk3_put_word(b->s->bytes+0x5000+(host_slots[i][0]-0x1c7000),b->symbols[host_slots[i][1]]);
    uint32_t *r=b->s->r;
    const uint32_t sp=0xfffffe00;
    for (uint32_t at=0x1c701c;at<0x1c702c;at+=4) {
        r[13]=sp; r[14]=host_return;
        if (!run_to(b,nk2_image_word(b->s,at),host_return) || r[13]!=sp) return false;
    }
    r[13]=sp;
    uint8_t *argv=address(b,sp,20,true);
    nk3_put_word(argv,1);
    nk3_put_word(argv+4,ram_base+0x1080);
    memset(argv+8,0,12);
    if (!store_string(b,ram_base+0x1080,"/bundle/CBNK2")) return false;
    return run_to(b,0x3078,0x44b8) && b->head && b->opened && b->destructor_count==3 && b->mutex &&
           nk2_image_word(b->s,0x1d39d0)==b->delegate && nk2_image_word(b->s,0x1d6930)==b->window;
}

JNIEXPORT jint JNICALL Java_org_nitrokart2_manager_ManagerActivity_runCold(JNIEnv *env,jobject activity,
        jint archive,jobject surface,jint image,jstring saves,jstring catalog,jbyteArray pixels) {
    ApplicationState *s=calloc(1,sizeof *s+nk2_play_memory_size+80);
    if (!s) return -300;
    Startup b={.s=s,.archive=archive};
    Nk2GuestMemory memory={s->bytes,ram_size,ram_base};
    b.rt=nk3_create(memory,0x20000,NULL,NULL,NULL);
    int result=-301;
    pthread_mutex_lock(&launch_lock);
    if (b.rt && cold_launch(&b,image)) {
        result=-302;
        uint32_t vfs=nk2_image_word(s,0x1d5780);
        const uint8_t *obj=address(&b,vfs,16,false);
        const uint8_t *index=obj ? address(&b,nk2_read_le32(obj+8),9444,false) : NULL;
        jmethodID verify=(*env)->GetMethodID(env,(*env)->GetObjectClass(env,activity),"verifyColdIndex","([B)Z");
        jbyteArray bytes=(*env)->NewByteArray(env,9444);
        if (obj && index && nk2_read_le32(obj+4)==787 && verify && bytes) {
            (*env)->SetByteArrayRegion(env,bytes,0,9444,(const jbyte *)index);
            if (!(*env)->ExceptionCheck(env) && (*env)->CallBooleanMethod(env,activity,verify,bytes)) {
                uint32_t mask=0;
                const char *directory=(*env)->GetStringUTFChars(env,saves,NULL);
                if (directory) {
                    const char *language=(*env)->GetStringUTFChars(env,catalog,NULL);
                    if (language) {
                        result=nk2_create_display(env,activity,surface,s,b.rt,NULL,&mask,image,directory,language,b.head,archive,pixels);
                        (*env)->ReleaseStringUTFChars(env,catalog,language);
                    }
                    (*env)->ReleaseStringUTFChars(env,saves,directory);
                }
            }
        }
    }
    pthread_mutex_unlock(&launch_lock);
    nk3_destroy(b.rt);
    free(s);
    return result;
}
