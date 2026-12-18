#include "fuse_startup.h"
#include "fuse_phase3_internal.h"
#include "ifuse_frame_timer.h"

#include <GLES/gl.h>
#include <GLES/glext.h>
#include <math.h>
#include <stdlib.h>

enum { MAX_OBJECTS = 32, MAX_PATH_BYTES = 512, RECT_WORDS = 4 };

typedef struct {
    uint32_t address, child;
    uint32_t rect[RECT_WORDS];
    uint32_t eagl_group;
    Nk4Class type;
    bool has_rect, visible;
} Object;

struct Nk4Startup {
    Nk3Runtime *runtime;
    uint32_t classes[NK4_CLASS_COUNT];
    uint32_t linked_classes[NK4_CLASS_COUNT];
    uint32_t screen, bundle, resource_path, application, delegate;
    uint32_t owned_delegate;
    uint32_t parent_path, documents_path;
    uint32_t timer;
    int64_t frame_period;
    uint32_t bounds[RECT_WORDS];
    char path[MAX_PATH_BYTES];
    Object objects[MAX_OBJECTS];
    Nk4EaglHost eagl;
    Nk4ApplicationBinding application_binding;
    bool boot_attempted;
};

static uint32_t float_word(float value) {
    uint32_t word;
    memcpy(&word, &value, sizeof word);
    return word;
}

static Object *find_object(Nk4Startup *startup, uint32_t handle) {
    if (handle) {
        for (unsigned i = 0; i < MAX_OBJECTS; ++i) {
            if (startup->objects[i].address == handle) return &startup->objects[i];
        }
    }
    return NULL;
}

static uint32_t new_object(Nk4Startup *startup, Nk4Class type) {
    unsigned slot = 0;
    while (slot < MAX_OBJECTS && startup->objects[slot].address) ++slot;
    if (slot == MAX_OBJECTS) return 0;
    const uint32_t handle = nk3_alloc(startup->runtime, 8);
    if (!handle) return 0;
    uint8_t *bytes = nk2_guest_span(&startup->runtime->memory, handle, 8);
    nk3_put_word(bytes, nk4_class(startup, type));
    nk3_put_word(bytes + 4, 0);
    startup->objects[slot] = (Object){.address = handle, .type = type};
    return handle;
}

Nk4Startup *nk4_startup_create(Nk3Runtime *runtime, const char *resource_root, unsigned width, unsigned height) {
    if (!runtime || !resource_root || !*resource_root || strlen(resource_root) >= MAX_PATH_BYTES ||
        !width || !height) return NULL;
    Nk4Startup *startup = calloc(1, sizeof *startup);
    if (!startup) return NULL;
    startup->runtime = runtime;
    memcpy(startup->path, resource_root, strlen(resource_root) + 1);
    startup->bounds[2] = float_word((float)width);
    startup->bounds[3] = float_word((float)height);
    for (unsigned i = 0; i < NK4_CLASS_COUNT; ++i) {
        startup->classes[i] = nk3_alloc(runtime, 8);
        if (!startup->classes[i]) goto fail;
    }
    startup->screen = new_object(startup, NK4_SCREEN);
    startup->bundle = new_object(startup, NK4_BUNDLE);
    startup->resource_path = new_object(startup, NK4_STRING);
    if (startup->screen && startup->bundle && startup->resource_path) return startup;
fail:
    nk4_startup_destroy(startup);
    return NULL;
}

void nk4_startup_destroy(Nk4Startup *startup) {
    if (!startup) return;
    for (unsigned i = MAX_OBJECTS; i > 0; --i) {
        Object *obj = &startup->objects[i - 1];
        if (obj->eagl_group) {
            startup->eagl.release(startup->eagl.opaque, obj->address);
            bool retained = false;
            for (unsigned j = 0; j < i - 1; ++j)
                retained |= startup->objects[j].eagl_group == obj->eagl_group;
            if (!retained) nk3_free(startup->runtime, obj->eagl_group);
        }
        nk3_free(startup->runtime, obj->address);
    }
    nk3_free(startup->runtime, startup->owned_delegate);
    for (unsigned i = NK4_CLASS_COUNT; i > 0; --i)
        nk3_free(startup->runtime, startup->classes[i - 1]);
    free(startup);
}

uint32_t nk4_class(const Nk4Startup *startup, Nk4Class type) {
    if (!startup || (unsigned)type >= NK4_CLASS_COUNT) return 0;
    return startup->linked_classes[type] ? startup->linked_classes[type] : startup->classes[type];
}

Nk2Status nk4_bind_class(Nk4Startup *s, Nk4Class type, uint32_t guest_class) {
    if (!s || (unsigned)type >= NK4_CLASS_COUNT || s->boot_attempted || s->linked_classes[type])
        return NK2_UNSUPPORTED;
    if (guest_class % 4 || !nk2_guest_span(&s->runtime->memory, guest_class, 4)) return NK2_GUEST_RANGE;
    for (unsigned i = 0; i < NK4_CLASS_COUNT; ++i)
        if (guest_class == s->linked_classes[i] || guest_class == s->classes[i]) return NK2_UNSUPPORTED;
    if (find_object(s, guest_class)) return NK2_UNSUPPORTED;
    s->linked_classes[type] = guest_class;
    for (unsigned i = 0; i < MAX_OBJECTS; ++i) {
        const Object *obj = &s->objects[i];
        if (obj->address && obj->type == type)
            nk3_put_word(nk2_guest_span(&s->runtime->memory, obj->address, 4), guest_class);
    }
    return NK2_OK;
}

Nk2Status nk4_bind_eagl(Nk4Startup *s, const Nk4EaglHost *host) {
    if (!s || !host || s->eagl.initialize || !host->initialize || !host->set_current ||
        !host->drawable_storage || !host->present || !host->release) return NK2_UNSUPPORTED;
    s->eagl = *host;
    return NK2_OK;
}

Nk2Status nk4_boot_application(Nk4Startup *startup, uint32_t delegate, uint32_t entry,
                               uint32_t selector, uint32_t stack) {
    if (!startup || !startup->runtime->invoke || startup->boot_attempted || !entry || !selector || stack % 4)
        return NK2_UNSUPPORTED;
    if (!nk2_guest_span(&startup->runtime->memory, delegate, 4)) return NK2_GUEST_RANGE;
    startup->boot_attempted = true;
    startup->application = new_object(startup, NK4_APPLICATION);
    if (!startup->application) return NK2_HOST_FAILURE;
    startup->delegate = delegate;
    Nk2GuestCall call = {{delegate, selector, startup->application, 0}, stack};
    return startup->runtime->invoke(startup->runtime->opaque, entry, &call);
}

Nk2Status nk4_ui_application_main(Nk4Startup *s, const Nk4ApplicationBinding *binding,
                                 Nk2GuestCall *frame) {
    if (!s || !binding || !frame || s->boot_attempted || !binding->run_loop || !s->runtime->invoke ||
        !binding->delegate_name || !binding->delegate_class || binding->delegate_size < 4 ||
        !binding->launch_entry || !binding->launch_selector ||
        ((binding->frame_entry == 0) != (binding->frame_selector == 0)) ||
        frame->r[2] || frame->r[3] != binding->delegate_name || frame->r[0] > INT32_MAX ||
        frame->sp % 4) return NK2_UNSUPPORTED;
    const Nk2GuestMemory *memory = &s->runtime->memory;
    if (!nk2_guest_span(memory, binding->delegate_name, 16) ||
        !nk2_guest_span(memory, binding->delegate_class, 4) ||
        !nk2_guest_span(memory, binding->launch_selector, 1) ||
        (binding->frame_selector && !nk2_guest_span(memory, binding->frame_selector, 1)) ||
        (binding->documents_component && !nk2_guest_span(memory, binding->documents_component, 16)))
        return NK2_GUEST_RANGE;
    const uint32_t argc = frame->r[0];
    if (argc >= memory->size / 4) return NK2_GUEST_RANGE;
    const size_t argv_size = ((size_t)argc + 1) * sizeof(uint32_t);
    const uint8_t *argv = nk2_guest_span(memory, frame->r[1], argv_size);
    if (!argv || nk2_read_le32(argv + argv_size - 4)) return NK2_GUEST_RANGE;
    for (uint32_t i = 0; i < argc; ++i) {
        const uint32_t address = nk2_read_le32(argv + (size_t)i * 4);
        const char *arg = nk2_guest_span(memory, address, 1);
        if (!arg || !memchr(arg, 0, memory->size - (address - memory->base))) return NK2_GUEST_RANGE;
    }
    s->owned_delegate = nk3_alloc(s->runtime, binding->delegate_size);
    if (!s->owned_delegate) return NK2_HOST_FAILURE;
    uint8_t *instance = nk2_guest_span(memory, s->owned_delegate, binding->delegate_size);
    memset(instance, 0, binding->delegate_size);
    nk3_put_word(instance, binding->delegate_class);
    s->application_binding = *binding;
    Nk2Status status = nk4_boot_application(s, s->owned_delegate, binding->launch_entry,
                                           binding->launch_selector, frame->sp);
    uint32_t exit_status = 0;
    if (status == NK2_OK) status = binding->run_loop(binding->opaque, s->application, s->delegate, &exit_status);
    if (status == NK2_OK) frame->r[0] = exit_status;
    return status;
}

bool nk4_has_visible_window(const Nk4Startup *startup) {
    if (!startup) return false;
    for (unsigned i = 0; i < MAX_OBJECTS; ++i) {
        if (startup->objects[i].address && startup->objects[i].type == NK4_WINDOW &&
            startup->objects[i].visible) return true;
    }
    return false;
}

int64_t nk4_requested_frame_period(const Nk4Startup *s) {
    return nk4_has_visible_window(s) ? s->frame_period : 0;
}

Nk2Status nk4_run_frame(Nk4Startup *s, uint32_t stack) {
    if (!nk4_requested_frame_period(s) || stack % 4) return NK2_UNSUPPORTED;
    if (stack < 4 || !nk2_guest_span(&s->runtime->memory, stack - 4, 4)) return NK2_GUEST_RANGE;
    const Nk4ApplicationBinding *binding = &s->application_binding;
    Nk2GuestCall call = {{s->delegate, binding->frame_selector, 0, 0}, stack};
    return s->runtime->invoke(s->runtime->opaque, binding->frame_entry, &call);
}

static Nk2Status schedule_frame_timer(Nk4Startup *s, Nk2GuestCall *call) {
    uint32_t args[8];
    if (!nk2_read_call_words(&s->runtime->memory, call, args, 8)) return NK2_GUEST_RANGE;
    const Nk4ApplicationBinding *binding = &s->application_binding;
    if (!binding->frame_entry || s->timer || args[4] != s->delegate ||
        args[5] != binding->frame_selector || args[6] || (args[7] & 0xff) != 1)
        return NK2_UNSUPPORTED;
    const uint64_t bits = ((uint64_t)args[3] << 32) | args[2];
    double interval;
    memcpy(&interval, &bits, sizeof interval);
    if (!isfinite(interval) || interval <= 0 || interval > INT32_MAX) return NK2_UNSUPPORTED;
    const int64_t period = frame_period_ns(interval, false);
    if (!period) return NK2_UNSUPPORTED;
    s->timer = new_object(s, NK4_TIMER);
    if (!s->timer) return NK2_HOST_FAILURE;
    s->frame_period = period;
    call->r[0] = s->timer;
    return NK2_OK;
}

static const char *selector_name(const Nk2GuestMemory *memory, uint32_t address) {
    const char *name = nk2_guest_span(memory, address, 1);
    if (!name) return NULL;
    size_t length = memory->size - (address - memory->base);
    if (length > 96) length = 96;
    return memchr(name, 0, length) ? name : NULL;
}

static Nk2Status class_method(Nk4Startup *s, Nk4Class type, const char *name, uint32_t *result) {
    if (type == NK4_SCREEN && !strcmp(name, "mainScreen")) *result = s->screen;
    else if (type == NK4_BUNDLE && !strcmp(name, "mainBundle")) *result = s->bundle;
    else if (type == NK4_APPLICATION && !strcmp(name, "sharedApplication") && s->application)
        *result = s->application;
    else if ((type == NK4_VIEW || type == NK4_WINDOW || type == NK4_POOL ||
              (type == NK4_EAGL_CONTEXT && s->eagl.initialize)) && !strcmp(name, "alloc")) {
        *result = new_object(s, type);
        if (!*result) return NK2_HOST_FAILURE;
    } else return NK2_UNSUPPORTED;
    return NK2_OK;
}

static Nk2Status eagl_method(Nk4Startup *s, Object *obj, const char *name, uint32_t *r) {
    const Nk4EaglHost *host = &s->eagl;
    if (!strcmp(name, "release")) {
        if (obj->eagl_group && !host->release(host->opaque, obj->address)) return NK2_HOST_FAILURE;
        const uint32_t group = obj->eagl_group;
        if (!nk3_free(s->runtime, obj->address)) return NK2_HOST_FAILURE;
        *obj = (Object){0};
        if (!group) return NK2_OK;
        for (unsigned i = 0; i < MAX_OBJECTS; ++i)
            if (s->objects[i].eagl_group == group) return NK2_OK;
        return nk3_free(s->runtime, group) ? NK2_OK : NK2_HOST_FAILURE;
    }
    if (!strcmp(name, "initWithAPI:") || !strcmp(name, "initWithAPI:sharegroup:")) {
        if (obj->eagl_group || (r[2] != 1 && r[2] != 2)) return NK2_UNSUPPORTED;
        const bool shares = !strcmp(name, "initWithAPI:sharegroup:") && r[3];
        uint32_t share_context = 0;
        uint32_t group = shares ? r[3] : nk3_alloc(s->runtime, 4);
        if (!group) return NK2_HOST_FAILURE;
        if (shares) {
            for (unsigned i = 0; i < MAX_OBJECTS; ++i) {
                if (s->objects[i].eagl_group == group) {
                    share_context = s->objects[i].address;
                    break;
                }
            }
            if (!share_context) return NK2_UNSUPPORTED;
        }
        if (host->initialize(host->opaque, obj->address, r[2], share_context)) {
            obj->eagl_group = group;
            r[0] = obj->address;
        } else {
            if (!shares && !nk3_free(s->runtime, group)) return NK2_HOST_FAILURE;
            if (!nk3_free(s->runtime, obj->address)) return NK2_HOST_FAILURE;
            *obj = (Object){0};
            r[0] = 0;
        }
        return NK2_OK;
    }
    if (!obj->eagl_group) return NK2_UNSUPPORTED;
    if (!strcmp(name, "sharegroup")) r[0] = obj->eagl_group;
    else if (!strcmp(name, "renderbufferStorage:fromDrawable:") && r[2] == GL_RENDERBUFFER_OES)
        r[0] = r[3] && host->drawable_storage(host->opaque, obj->address, r[2], r[3]);
    else if (!strcmp(name, "presentRenderbuffer:") && r[2] == GL_RENDERBUFFER_OES)
        r[0] = host->present(host->opaque, obj->address, r[2]);
    else return NK2_UNSUPPORTED;
    return NK2_OK;
}

static Nk2Status rect_return(Nk4Startup *s, const Object *obj, const char *name, uint32_t address) {
    const uint32_t *rect = NULL;
    if (obj->type == NK4_SCREEN && !strcmp(name, "bounds")) rect = s->bounds;
    if ((obj->type == NK4_WINDOW || obj->type == NK4_VIEW) && obj->has_rect && !strcmp(name, "frame"))
        rect = obj->rect;
    if (!rect) return NK2_UNSUPPORTED;
    uint8_t *dest = nk2_guest_span(&s->runtime->memory, address, RECT_WORDS * 4);
    if (!dest) return NK2_GUEST_RANGE;
    for (unsigned i = 0; i < RECT_WORDS; ++i) nk3_put_word(dest + i * 4, rect[i]);
    return NK2_OK;
}

static Nk2Status string_copy(Nk4Startup *s, uint32_t *r, uint32_t sp) {
    uint32_t args[5];
    Nk2GuestCall call = {{r[0], r[1], r[2], r[3]}, sp};
    if (!nk2_read_call_words(&s->runtime->memory, &call, args, 5)) return NK2_GUEST_RANGE;
    if (args[4] != 4) return NK2_UNSUPPORTED;
    const size_t bytes = strlen(s->path) + 1;
    if (args[3] < bytes) { r[0] = 0; return NK2_OK; }
    char *target = nk2_guest_span(&s->runtime->memory, args[2], bytes);
    if (!target) return NK2_GUEST_RANGE;
    memcpy(target, s->path, bytes);
    r[0] = 1;
    return NK2_OK;
}

static size_t bundle_parent_length(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? (size_t)(slash - path) : 0;
}

static Nk2Status legacy_string_method(Nk4Startup *s, const Object *obj, const char *name, Nk2GuestCall *call) {
    static const char documents[] = "/Documents/";
    uint32_t *r = call->r;
    const size_t parent_length = bundle_parent_length(s->path);
    if (obj->address == s->resource_path && parent_length && !strcmp(name, "stringByDeletingLastPathComponent")) {
        if (!s->parent_path) s->parent_path = new_object(s, NK4_STRING);
        if (!s->parent_path) return NK2_HOST_FAILURE;
        r[0] = s->parent_path;
        return NK2_OK;
    }
    if (obj->address == s->parent_path && !strcmp(name, "stringByAppendingString:") &&
        s->application_binding.documents_component && r[2] == s->application_binding.documents_component) {
        if (parent_length + sizeof documents > MAX_PATH_BYTES) return NK2_UNSUPPORTED;
        if (!s->documents_path) s->documents_path = new_object(s, NK4_STRING);
        if (!s->documents_path) return NK2_HOST_FAILURE;
        r[0] = s->documents_path;
        return NK2_OK;
    }
    if (strcmp(name, "getCString:") || !s->owned_delegate) return NK2_UNSUPPORTED;
    if (call->sp > UINT32_MAX - 8 || r[2] != call->sp + 8) return NK2_GUEST_RANGE;
    char *buffer = nk2_guest_span(&s->runtime->memory, r[2], MAX_PATH_BYTES);
    if (!buffer) return NK2_GUEST_RANGE;
    if (obj->address == s->resource_path) {
        const size_t length = strlen(s->path);
        if (length > MAX_PATH_BYTES - 2) return NK2_UNSUPPORTED;
        memcpy(buffer, s->path, length + 1);
    } else if (obj->address == s->documents_path) {
        memcpy(buffer, s->path, parent_length);
        memcpy(buffer + parent_length, documents, sizeof documents);
    } else return NK2_UNSUPPORTED;
    return NK2_OK;
}

static Nk2Status object_method(Nk4Startup *s, Object *obj, const char *name, Nk2GuestCall *frame) {
    uint32_t *r = frame->r;
    if (obj->type == NK4_BUNDLE && !strcmp(name, "resourcePath")) r[0] = s->resource_path;
    else if (obj->address == s->resource_path && !strcmp(name, "getCString:maxLength:encoding:"))
        return string_copy(s, r, frame->sp);
    else if (obj->type == NK4_STRING) return legacy_string_method(s, obj, name, frame);
    else if (obj->type == NK4_APPLICATION && !strcmp(name, "delegate")) r[0] = s->delegate;
    else if (obj->type == NK4_APPLICATION &&
             (!strcmp(name, "setStatusBarHidden:") || !strcmp(name, "setIdleTimerDisabled:"))) {
        const Nk4ApplicationBinding *binding = &s->application_binding;
        if (!binding->set_window_flag) return NK2_UNSUPPORTED;
        const Nk4WindowFlag flag = !strcmp(name, "setStatusBarHidden:") ? NK4_HIDE_STATUS_BAR : NK4_DISABLE_IDLE_TIMER;
        return binding->set_window_flag(binding->opaque, flag, (r[2] & 0xff) != 0) ? NK2_OK : NK2_HOST_FAILURE;
    }
    else if (obj->type == NK4_POOL && !strcmp(name, "init")) r[0] = obj->address;
    else if (obj->type == NK4_POOL && (!strcmp(name, "drain") || !strcmp(name, "release"))) {
        if (!nk3_free(s->runtime, obj->address)) return NK2_HOST_FAILURE;
        *obj = (Object){0};
    } else if ((obj->type == NK4_VIEW || obj->type == NK4_WINDOW) && !strcmp(name, "initWithFrame:")) {
        uint32_t args[6];
        if (!nk2_read_call_words(&s->runtime->memory, frame, args, 6)) return NK2_GUEST_RANGE;
        for (unsigned i = 0; i < RECT_WORDS; ++i) {
            float value;
            memcpy(&value, &args[i + 2], sizeof value);
            if (!isfinite(value) || (i >= 2 && value < 0)) return NK2_UNSUPPORTED;
        }
        memcpy(obj->rect, args + 2, sizeof obj->rect);
        obj->has_rect = true;
        r[0] = obj->address;
    } else if (obj->type == NK4_WINDOW && obj->has_rect && !strcmp(name, "addSubview:")) {
        const Object *view = find_object(s, r[2]);
        if (!view || view->type != NK4_VIEW || !view->has_rect) return NK2_UNSUPPORTED;
        obj->child = view->address;
    } else if (obj->type == NK4_WINDOW && obj->child && !strcmp(name, "makeKeyAndVisible")) {
        for (unsigned i = 0; i < MAX_OBJECTS; ++i) s->objects[i].visible = false;
        obj->visible = true;
    } else if (obj->type == NK4_TIMER && obj->address == s->timer && !strcmp(name, "invalidate")) {
        if (!nk3_free(s->runtime, obj->address)) return NK2_HOST_FAILURE;
        *obj = (Object){0};
        s->timer = 0;
        s->frame_period = 0;
    } else if (obj->type == NK4_EAGL_CONTEXT) return eagl_method(s, obj, name, r);
    else return NK2_UNSUPPORTED;
    return NK2_OK;
}

Nk2Status nk4_objc(Nk4Startup *startup, const char *symbol, Nk2GuestCall *frame) {
    if (!startup || !symbol || !frame) return NK2_UNSUPPORTED;
    Nk2MessageKind kind;
    if (!strcmp(symbol, "_objc_msgSend")) kind = NK2_OBJC_SEND;
    else if (!strcmp(symbol, "_objc_msgSend_stret")) kind = NK2_OBJC_STRET;
    else if (!strcmp(symbol, "_objc_msgSendSuper2"))
        return nk3_dispatch(startup->runtime, frame, "libobjc.A.dylib", symbol);
    else return NK2_UNKNOWN_IMPORT;
    Nk2Message message;
    Nk2Status status = nk2_decode_objc(&startup->runtime->memory, frame, kind, 1, &message);
    if (status != NK2_OK) return status;
    Object *obj = find_object(startup, message.receiver);
    if (!obj) {
        for (unsigned i = 0; i < NK4_CLASS_COUNT; ++i) {
            if (nk4_class(startup, (Nk4Class)i) == message.receiver && kind == NK2_OBJC_SEND) {
                const char *name = selector_name(&startup->runtime->memory, message.selector);
                if (name && i == NK4_EAGL_CONTEXT && !strcmp(name, "setCurrentContext:")) {
                    if (!startup->eagl.set_current) return NK2_UNSUPPORTED;
                    const Object *context = find_object(startup, frame->r[2]);
                    frame->r[0] = (!frame->r[2] || (context && context->eagl_group)) &&
                        startup->eagl.set_current(startup->eagl.opaque, frame->r[2]);
                    return NK2_OK;
                }
                if (name && i == NK4_TIMER && !strcmp(name, "scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:"))
                    return schedule_frame_timer(startup, frame);
                return name ? class_method(startup, (Nk4Class)i, name, &frame->r[0]) : NK2_GUEST_RANGE;
            }
        }
        return nk3_dispatch(startup->runtime, frame, "libobjc.A.dylib", symbol);
    }
    const char *name = selector_name(&startup->runtime->memory, message.selector);
    if (!name) return NK2_GUEST_RANGE;
    if (kind == NK2_OBJC_STRET) return rect_return(startup, obj, name, message.result_address);
    return object_method(startup, obj, name, frame);
}
