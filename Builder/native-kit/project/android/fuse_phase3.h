#ifndef NK2_FUSE_PHASE3_H
#define NK2_FUSE_PHASE3_H

#include "fuse_compat.h"

typedef struct Nk3Runtime Nk3Runtime;
typedef Nk2Status (*Nk3Invoke)(void *opaque, uint32_t entry, Nk2GuestCall *call);

typedef struct {
    uint32_t selector, entry;
    size_t structure_size;
} Nk3Method;

typedef struct {
    uint32_t address, superclass;
    const Nk3Method *methods;
    size_t method_count;
} Nk3Class;

Nk3Runtime *nk3_create(Nk2GuestMemory memory, uint32_t heap_offset, const char *directory,
                       Nk3Invoke invoke, void *opaque);
void nk3_destroy(Nk3Runtime *runtime);
void nk3_set_objc_classes(Nk3Runtime *runtime, const Nk3Class *classes, size_t count);
Nk2Status nk3_dispatch(Nk3Runtime *runtime, Nk2GuestCall *call, const char *library, const char *symbol);
Nk2Status nk3_pump_audio(Nk3Runtime *runtime);

#endif
