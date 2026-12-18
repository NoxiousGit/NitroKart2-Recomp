#define _POSIX_C_SOURCE 200809L
#include "fuse_phase3_internal.h"

#include <EGL/egl.h>
#include <GLES/gl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

void nk3_put_word(uint8_t *bytes, uint32_t word) {
    for (unsigned i = 0; i < 4; ++i) bytes[i] = (uint8_t)(word >> (8 * i));
}

Nk3Runtime *nk3_create(Nk2GuestMemory memory, uint32_t heap_offset, const char *directory,
                       Nk3Invoke invoke, void *opaque) {
    if (!memory.bytes || !memory.base || memory.size > (UINT64_C(1) << 32) - memory.base ||
        heap_offset >= memory.size || heap_offset < GUEST_HEAP_UPPER_START ||
        (memory.base + heap_offset) % 8) return NULL;
    Nk3Runtime *runtime = calloc(1, sizeof *runtime);
    if (!runtime) return NULL;
    runtime->memory = memory;
    runtime->heap_top = heap_offset;
    runtime->invoke = invoke;
    runtime->opaque = opaque;
    runtime->root_fd = directory ? open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW) : -1;
    for (unsigned i = 0; i < NK3_FD_COUNT; ++i) runtime->files[i] = -1;
    if (directory && runtime->root_fd < 0) {
        free(runtime);
        return NULL;
    }
    return runtime;
}

void nk3_destroy(Nk3Runtime *runtime) {
    if (!runtime) return;
    nk3_audio_dispose(runtime);
    for (unsigned i = 0; i < NK3_FD_COUNT; ++i) {
        if (runtime->files[i] >= 0) close(runtime->files[i]);
    }
    if (runtime->root_fd >= 0) close(runtime->root_fd);
    free(runtime);
}

uint32_t nk3_alloc(Nk3Runtime *runtime, uint32_t size) {
    if (size > UINT32_MAX - 7) return 0;
    size = ((size ? size : 1) + 7u) & ~7u;
    unsigned slot = 0;
    while (slot < GUEST_HEAP_ALLOCATION_SLOTS && runtime->allocations[slot].size) ++slot;
    if (slot == GUEST_HEAP_ALLOCATION_SLOTS) return 0;
    uint32_t begin;
    if (!guest_heap_reuse(&runtime->free_spans, size, &begin)) {
        begin = runtime->heap_top;
        if (size > runtime->memory.size - begin || size > UINT32_MAX - begin) return 0;
        runtime->heap_top += size;
    }
    runtime->allocations[slot] = (Nk3Allocation){begin, size};
    return runtime->memory.base + begin;
}

bool nk3_free(Nk3Runtime *runtime, uint32_t address) {
    if (!address) return true;
    if (address < runtime->memory.base) return false;
    const uint32_t offset = address - runtime->memory.base;
    for (unsigned i = 0; i < GUEST_HEAP_ALLOCATION_SLOTS; ++i) {
        Nk3Allocation *allocation = &runtime->allocations[i];
        if (allocation->size && allocation->offset == offset) {
            if (!guest_heap_release(&runtime->free_spans, &runtime->heap_top, offset, allocation->size))
                return false;
            *allocation = (Nk3Allocation){0};
            return true;
        }
    }
    return false;
}

static int open_relative(int root, char *path) {
    if (root < 0) return -1;
    int parent = root;
    for (char *part = path;;) {
        char *slash = strchr(part, '/');
        if (slash) *slash = '\0';
        int fd = -1;
        if (*part && strcmp(part, ".") && strcmp(part, "..") && !strchr(part, '\\')) {
            fd = openat(parent, part, O_RDONLY | O_CLOEXEC | O_NOFOLLOW |
                       (slash ? O_DIRECTORY : O_NONBLOCK));
        }
        if (parent != root) close(parent);
        if (fd < 0) return -1;
        if (!slash) {
            struct stat info;
            if (!fstat(fd, &info) && S_ISREG(info.st_mode)) return fd;
            close(fd);
            return -1;
        }
        parent = fd;
        part = slash + 1;
    }
}

static int open_guest_file(Nk3Runtime *runtime, uint32_t address) {
    char path[512];
    unsigned length = 0;
    for (; length < sizeof path; ++length) {
        if (length > UINT32_MAX - address) return -1;
        const char *byte = nk2_guest_span(&runtime->memory, address + length, 1);
        if (!byte) return -1;
        path[length] = *byte;
        if (!*byte) break;
    }
    if (length == sizeof path) return -1;
    unsigned slot = 0;
    while (slot < NK3_FD_COUNT && runtime->files[slot] >= 0) ++slot;
    if (slot == NK3_FD_COUNT) return -1;
    int descriptor = open_relative(runtime->root_fd, path);
    if (descriptor < 0) return -1;
    runtime->files[slot] = descriptor;
    return (int)slot + 3;
}

static Nk2Status file_call(Nk3Runtime *runtime, Nk2GuestCall *call, Nk3Service service) {
    uint32_t *r = call->r;
    if (service == NK3_OPEN) {
        if (r[1] != 0) return NK2_UNSUPPORTED;
        r[0] = (uint32_t)open_guest_file(runtime, r[0]);
        return NK2_OK;
    }
    const unsigned slot = r[0] - 3;
    int fd = slot < NK3_FD_COUNT ? runtime->files[slot] : -1;
    switch (service) {
    case NK3_CLOSE:
        if (fd >= 0) runtime->files[slot] = -1;
        r[0] = fd < 0 ? UINT32_MAX : (uint32_t)close(fd);
        return NK2_OK;
    case NK3_READ: {
        void *target = nk2_guest_span(&runtime->memory, r[1], r[2]);
        if (!target || r[2] > INT32_MAX) return NK2_GUEST_RANGE;
        ssize_t length = -1;
        if (fd >= 0) {
            do { length = read(fd, target, r[2]); } while (length < 0 && errno == EINTR);
        }
        r[0] = (uint32_t)length;
        return NK2_OK;
    }
    case NK3_LSEEK: {
        const int64_t offset = (int64_t)(int32_t)r[2] * INT64_C(4294967296) + r[1];
        const uint64_t result = fd >= 0 && r[3] <= SEEK_END
            ? (uint64_t)lseek(fd, offset, (int)r[3]) : UINT64_MAX;
        r[0] = (uint32_t)result;
        r[1] = (uint32_t)(result >> 32);
        return NK2_OK;
    }
    default: return NK2_UNKNOWN_IMPORT;
    }
}

static Nk2Status system_call(Nk3Runtime *runtime, Nk2GuestCall *call, Nk3Service service) {
    if (service == NK3_MALLOC) {
        call->r[0] = nk3_alloc(runtime, call->r[0]);
        return NK2_OK;
    }
    if (service == NK3_FREE) return nk3_free(runtime, call->r[0]) ? NK2_OK : NK2_GUEST_RANGE;
    return file_call(runtime, call, service);
}

static const char *guest_string(const Nk2GuestMemory *memory, uint32_t address) {
    const char *string = nk2_guest_span(memory, address, 1);
    if (!string) return NULL;
    return memchr(string, 0, memory->size - (address - memory->base)) ? string : NULL;
}

static Nk2Status string_call(Nk3Runtime *runtime, Nk2GuestCall *call, Nk3Service service) {
    const char *first = guest_string(&runtime->memory, call->r[0]);
    if (!first) return NK2_GUEST_RANGE;
    const char *match = NULL;
    if (service == NK3_STRCHR) {
        match = strchr(first, (int)(uint8_t)call->r[1]);
    } else if (service == NK3_STRRCHR) {
        match = strrchr(first, (int)(uint8_t)call->r[1]);
    } else {
        const char *second = guest_string(&runtime->memory, call->r[1]);
        if (!second) return NK2_GUEST_RANGE;
        switch (service) {
        case NK3_STRCMP: call->r[0] = (uint32_t)strcmp(first, second); return NK2_OK;
        case NK3_STRCSPN: call->r[0] = (uint32_t)strcspn(first, second); return NK2_OK;
        case NK3_STRSPN: call->r[0] = (uint32_t)strspn(first, second); return NK2_OK;
        case NK3_STRSTR: match = strstr(first, second); break;
        default: return NK2_UNKNOWN_IMPORT;
        }
    }
    call->r[0] = match ? call->r[0] + (uint32_t)(match - first) : 0;
    return NK2_OK;
}

void nk3_set_objc_classes(Nk3Runtime *runtime, const Nk3Class *classes, size_t count) {
    runtime->classes = classes;
    runtime->class_count = classes ? count : 0;
}

static const Nk3Class *find_class(const Nk3Runtime *runtime, uint32_t address) {
    if (address) {
        for (size_t i = 0; i < runtime->class_count; ++i) {
            if (runtime->classes[i].address == address) return &runtime->classes[i];
        }
    }
    return NULL;
}

static const Nk3Method *find_method(const Nk3Runtime *runtime, const Nk3Class *type, uint32_t selector) {
    for (size_t depth = 0; type && depth < runtime->class_count; ++depth) {
        for (size_t i = 0; i < type->method_count; ++i) {
            if (type->methods[i].selector == selector) return &type->methods[i];
        }
        type = find_class(runtime, type->superclass);
    }
    return NULL;
}

static Nk2Status objc_call(Nk3Runtime *runtime, Nk2GuestCall *call, Nk3Service service) {
    const Nk2MessageKind kind = service == NK3_SUPER2 ? NK2_OBJC_SUPER2 :
                                service == NK3_STRET ? NK2_OBJC_STRET : NK2_OBJC_SEND;
    Nk2Message message;
    Nk2Status status = nk2_decode_objc(&runtime->memory, call, kind, 1, &message);
    if (status != NK2_OK) return status;
    if (!message.receiver && kind == NK2_OBJC_SEND) {
        call->r[0] = call->r[1] = 0;
        return NK2_OK;
    }
    const uint8_t *object = nk2_guest_span(&runtime->memory, message.receiver, 4);
    if (!object) return message.receiver ? NK2_GUEST_RANGE : NK2_UNSUPPORTED;
    const Nk3Class *type = find_class(runtime, nk2_read_le32(object));
    if (kind == NK2_OBJC_SUPER2) {
        const Nk3Class *ancestor = type;
        for (size_t depth = 0; ancestor && depth < runtime->class_count; ++depth) {
            if (ancestor->address == message.current_class) break;
            ancestor = find_class(runtime, ancestor->superclass);
        }
        if (!ancestor || ancestor->address != message.current_class) return NK2_UNSUPPORTED;
        type = find_class(runtime, ancestor->superclass);
    }
    const Nk3Method *method = find_method(runtime, type, message.selector);
    if (!runtime->invoke || !method || !method->entry || (kind == NK2_OBJC_STRET) != (method->structure_size != 0))
        return NK2_UNSUPPORTED;
    if (kind == NK2_OBJC_STRET &&
        !nk2_guest_span(&runtime->memory, message.result_address, method->structure_size)) return NK2_GUEST_RANGE;
    if (kind == NK2_OBJC_SUPER2) call->r[0] = message.receiver;
    return runtime->invoke(runtime->opaque, method->entry, call);
}

static Nk2Status graphics_call(Nk2GuestCall *call, Nk3Service service) {
    if (eglGetCurrentContext() == EGL_NO_CONTEXT) return NK2_UNSUPPORTED;
    const uint32_t *r = call->r;
    switch (service) {
#define NK3_GL(id, name, args) case NK3_##id: name args; break;
#include "fuse_gl_scalar.def"
#undef NK3_GL
    default: return NK2_UNKNOWN_IMPORT;
    }
    return NK2_OK;
}

Nk2Status nk3_dispatch(Nk3Runtime *runtime, Nk2GuestCall *call, const char *library, const char *symbol) {
    if (!runtime || !call || !library || !symbol) return NK2_UNSUPPORTED;
    const Nk2Service known = nk2_import_lookup(library, symbol);
    if (known != NK2_NO_SERVICE) return nk2_call_import(&runtime->memory, call, known);
    if (!strcmp(library, "OpenGLES")) {
#define NK3_GL(id, name, args) if (!strcmp(symbol, "_" #name)) return graphics_call(call, NK3_##id);
#include "fuse_gl_scalar.def"
#undef NK3_GL
        return NK2_UNKNOWN_IMPORT;
    }
#define DISPATCH_SYSTEM(id) system_call(runtime, call, NK3_##id)
#define DISPATCH_STRING(id) string_call(runtime, call, NK3_##id)
#define DISPATCH_OBJC(id) objc_call(runtime, call, NK3_##id)
#define DISPATCH_AUDIO(id) nk3_audio_call(runtime, call, NK3_##id)
#define NK3_IMPORT(domain, id, provider, name) \
    if (!strcmp(library, provider) && !strcmp(symbol, name)) return DISPATCH_##domain(id);
#include "fuse_phase3.def"
#undef NK3_IMPORT
    return NK2_UNKNOWN_IMPORT;
}
