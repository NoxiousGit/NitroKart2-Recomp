#include "application_state.h"
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>

enum { context_size = 11 * 4,
       manager = 0x30011bc0, app_start = manager + 544, display_call = 0x44b8,
       table_bytes = 787 * 12, record_bytes = 24 + 60 + table_bytes };

int nk2_application_aot(ApplicationState *state);

static uint8_t *stack_frame(ApplicationState *s, uint32_t address) {
    uint32_t offset = address - 0xfffff000u;
    if ((address & 3) || offset > 0x1000 - context_size) return NULL;
    return s->bytes + 0x2000 + offset;
}

static bool sjlj(ApplicationState *s, uint32_t *head, bool push) {
    uint32_t address = s->r[0];
    uint8_t *frame = stack_frame(s, address);
    if (!frame) return false;
    if (push) {
        uint32_t lsda, landing;
        switch (s->r[14]) {
        case 0x4a34: lsda = 0x1c4434; landing = 0x4a58; break;
        case 0x4464: lsda = 0x1c4426; landing = 0x4910; break;
        case 0x121e84: lsda = 0x1c6342; landing = 0x121eb4; break;
        case 0x12dd8c: lsda = 0x1c63d6; landing = 0x12ddcc; break;
        default: return false;
        }
        if (address == *head ||
            nk2_read_le32(frame + 24) != 0x374cc989 ||
            nk2_read_le32(frame + 28) != lsda || nk2_read_le32(frame + 36) != landing ||
            nk2_read_le32(frame + 40) != s->r[13]) return false;
        memcpy(frame, head, 4);
        *head = address;
    } else {
        if (*head != address || (s->r[14] != 0x4a80 && s->r[14] != 0x12de10 && s->r[14] != 0x121f04))
            return false;
        *head = nk2_read_le32(frame);
    }
    return true;
}

static uint8_t *guest_buffer(ApplicationState *s, uint32_t address, uint32_t size) {
    uint32_t offset = address - 0xfffff000u;
    if (size <= 4096 && offset <= 4096 - size) return s->bytes + 0x2000 + offset;
    offset = address - ram_base;
    if (size <= ram_size && offset <= ram_size - size) return s->bytes + offset;
    return NULL;
}

static int advance(ApplicationState *s, Nk3Runtime *runtime, uint32_t *head, int archive) {
    static const char root[] = "/bundle/";
    static const char path[] = "/bundle/data.vfs";
    off_t cursor = 0;
    bool opened = false;
    for (int service = 0; service < 64; ++service) {
        int result = nk2_application_aot(s);
        if (result) return result;
        switch (s->r[15]) {
        case display_call:
            if (lseek(archive,cursor,SEEK_SET) != cursor) return -16;
            return *head != 0 ? 0 : -4;
        case 0x19513c:
        case 0x195154:
            if (!sjlj(s, head, s->r[15] == 0x19513c)) return -5;
            break;
        case 0x1956f4:
            if (s->r[14] != 0x12ffb8) return -6;
            if (s->r[0] > UINT32_MAX - 15u) return -7;
            s->r[0] = nk3_alloc(runtime, (s->r[0] + 15u) & ~15u);
            if (!s->r[0]) return -7;
            break;
        case 0x19534c: // getenv("FUSEAPPPATH")
            if (s->r[0] != 0x19c8a0 || s->r[14] != 0x12db4c) return -11;
            memcpy(s->bytes + 0x1000, root, sizeof root);
            s->r[0] = ram_base + 0x1000;
            break;
        case 0x1958a4: { // sprintf(path, "%s%s", root, resource)
            uint8_t *out = guest_buffer(s, s->r[0], sizeof path);
            if (!out || s->r[14] != 0x12db70 || s->r[1] != 0x1967e8 ||
                s->r[2] != ram_base + 0x1000 || s->r[3] != 0x195a20) return -12;
            memcpy(out, path, sizeof path);
            s->r[0] = sizeof path - 1;
            break;
        }
        case 0x195784: { // Darwin open for the caller-supplied, read-only bundle member
            const uint8_t *name = guest_buffer(s, s->r[0], sizeof path);
            if (!name || memcmp(name, path, sizeof path) || s->r[1] || opened) return -13;
            opened = true;
            s->r[0] = 3;
            break;
        }
        case 0x195808: {
            if (!opened || s->r[0] != 3 || s->r[2] > ram_size) return -14;
            uint8_t *out = guest_buffer(s, s->r[1], s->r[2]);
            if (!out) return -14;
            ssize_t count;
            do { count = pread(archive, out, s->r[2], cursor); } while (count < 0 && errno == EINTR);
            if (count < 0) return -15;
            cursor += count;
            s->r[0] = (uint32_t)count;
            break;
        }
        default:
            return -8;
        }
        s->r[15] = s->r[14];
    }
    return -9;
}

JNIEXPORT jint JNICALL Java_org_nitrokart2_manager_ManagerActivity_runApplication(
        JNIEnv *env, jobject activity, jbyteArray prior, jbyteArray arena, jint archive, jbyteArray observed,
        jobject surface, jbyteArray cells, jint executable, jstring saves, jbyteArray pixels) {
    enum { prefix_bytes = 68 + 0x4000 + 64 };
    if ((*env)->GetArrayLength(env, prior) != prefix_bytes ||
        (*env)->GetArrayLength(env, arena) != ram_size ||
        (*env)->GetArrayLength(env, observed) != record_bytes) return -1;
    size_t capacity=boot_ram;
#ifdef NK2_INTERACTIVE
    capacity=nk2_play_memory_size;
#endif
    ApplicationState *s = calloc(1,sizeof(*s)+capacity+80);
    if (!s) return -2;
    (*env)->GetByteArrayRegion(env, arena, 0, ram_size, (jbyte *)s->bytes);
    (*env)->GetByteArrayRegion(env, prior, 0, 68, (jbyte *)s->r);
    (*env)->GetByteArrayRegion(env, prior, 68 + 0x3000, 256, (jbyte *)s->bytes + 0x2b9c);
    (*env)->GetByteArrayRegion(env, prior, 68 + 0x4000, 64, (jbyte *)s->bytes+ram_size);
    // Initial file-backed data and vtables, before the original methods mutate them.
    size_t off = 0;
    while (off < 0xf000) {
        ssize_t n = pread(executable,s->bytes+0x5000+off,0xf000-off,0x1c6000+off);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { free(s); return -22; }
        off += (size_t)n;
    }
    // game_start installed this instance before the captured PiSystemManager::Init entry.
#ifdef NK2_INTERACTIVE
    static const uint32_t local[][2]={
#include "local_bindings.inc"
    };
    for (size_t i=0;i<sizeof local/sizeof *local;i++)
        nk3_put_word(s->bytes+0x5000+(local[i][0]-0x1c7000),local[i][1]);
#endif
    nk3_put_word(s->bytes+0x5000+(0x1d39c4-0x1c7000),manager);
    int result = -3;
    Nk3Runtime *runtime = NULL;
    uint32_t head = 0;
    if (!(*env)->ExceptionCheck(env) && s->r[15] == 0x4a30 && !(s->cpsr & 32)) {
        Nk2GuestMemory memory = {s->bytes, ram_size, ram_base};
        runtime = nk3_create(memory, app_start - ram_base, NULL, NULL, NULL);
        if (runtime) {
            result = advance(s, runtime, &head, archive);
        }
    }
    if (!result) {
        uint8_t record[record_bytes];
        uint32_t vfs = nk2_read_le32(s->bytes + 0x4780);
        uint8_t *object = guest_buffer(s, vfs, 16);
        uint8_t *app = guest_buffer(s, s->r[0], 60);
        uint8_t *table = object ? guest_buffer(s, nk2_read_le32(object + 8), table_bytes) : NULL;
        if (!app || !object || !table || nk2_read_le32(object + 4) != 787) result = -10;
        else {
            memcpy(record, s->r + 15, 4);
            memcpy(record + 4, &vfs, 4);
            memcpy(record + 8, object, 16);
            memcpy(record + 24, app, 60);
            memcpy(record + 84, table, table_bytes);
            (*env)->SetByteArrayRegion(env, observed, 0, record_bytes, (jbyte *)record);
        }
    }
    if (!result) {
        uint32_t clear_mask = 0;
        const char *directory = (*env)->GetStringUTFChars(env,saves,NULL);
        result = directory ? nk2_create_display(env,activity,surface,s,runtime,cells,&clear_mask,executable,directory,NULL,head,archive,pixels) : -21;
        if (directory) (*env)->ReleaseStringUTFChars(env,saves,directory);
        if (!result && clear_mask != 0x4000) result = -20;
    }
    nk3_destroy(runtime);
    free(s);
    return result;
}
