#ifndef NK2_FUSE_STARTUP_H
#define NK2_FUSE_STARTUP_H

#include "fuse_phase3.h"

typedef enum {
    NK4_APPLICATION, NK4_POOL, NK4_BUNDLE, NK4_STRING, NK4_SCREEN, NK4_WINDOW, NK4_VIEW,
    NK4_EAGL_CONTEXT, NK4_TIMER,
    NK4_CLASS_COUNT
} Nk4Class;

typedef struct Nk4Startup Nk4Startup;
typedef struct Nk4Fbo Nk4Fbo;

typedef enum { NK4_HIDE_STATUS_BAR, NK4_DISABLE_IDLE_TIMER } Nk4WindowFlag;

typedef struct {
    uint32_t delegate_name, delegate_class, delegate_size, launch_entry, launch_selector;
    uint32_t documents_component, frame_selector, frame_entry;
    bool (*set_window_flag)(void *opaque, Nk4WindowFlag flag, bool enabled);
    /* Called after launch returns. The host serializes lifecycle and frame delivery. */
    Nk2Status (*run_loop)(void *opaque, uint32_t application, uint32_t delegate, uint32_t *exit_status);
    void *opaque;
} Nk4ApplicationBinding;

typedef struct {
    /* Handles are guest identities. The backend owns EGL objects and per-thread current state. */
    bool (*initialize)(void *opaque, uint32_t context, uint32_t api, uint32_t share_context);
    bool (*set_current)(void *opaque, uint32_t context);
    bool (*drawable_storage)(void *opaque, uint32_t context, uint32_t target, uint32_t layer);
    bool (*present)(void *opaque, uint32_t context, uint32_t target);
    bool (*release)(void *opaque, uint32_t context);
    void *opaque;
} Nk4EaglHost;

Nk4Startup *nk4_startup_create(Nk3Runtime *runtime, const char *resource_root, unsigned width, unsigned height);
void nk4_startup_destroy(Nk4Startup *startup);
uint32_t nk4_class(const Nk4Startup *startup, Nk4Class type);
Nk2Status nk4_bind_class(Nk4Startup *startup, Nk4Class type, uint32_t guest_class);
Nk2Status nk4_bind_eagl(Nk4Startup *startup, const Nk4EaglHost *host);
Nk2Status nk4_ui_application_main(Nk4Startup *startup, const Nk4ApplicationBinding *binding,
                                 Nk2GuestCall *frame);
Nk2Status nk4_boot_application(Nk4Startup *startup, uint32_t delegate, uint32_t entry,
                               uint32_t selector, uint32_t stack);
Nk2Status nk4_objc(Nk4Startup *startup, const char *symbol, Nk2GuestCall *frame);
bool nk4_has_visible_window(const Nk4Startup *startup);
int64_t nk4_requested_frame_period(const Nk4Startup *startup);
Nk2Status nk4_run_frame(Nk4Startup *startup, uint32_t stack);

Nk4Fbo *nk4_fbo_create(void);
void nk4_fbo_destroy(Nk4Fbo *fbo);
Nk2Status nk4_fbo_dispatch(const Nk4Fbo *fbo, const Nk2GuestMemory *memory,
                          const char *symbol, Nk2GuestCall *frame);
bool nk4_fbo_drawable_storage(const Nk4Fbo *fbo, unsigned width, unsigned height);

#endif
