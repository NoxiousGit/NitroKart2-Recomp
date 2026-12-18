#ifndef NK2_FUSE_PHASE3_INTERNAL_H
#define NK2_FUSE_PHASE3_INTERNAL_H

#include "fuse_phase3.h"
#include "fuse_audio.h"
#include "ifuse_heap.h"

enum { NK3_FD_COUNT = 16, NK3_QUEUE_BUFFERS = 3 };

typedef enum {
#define NK3_IMPORT(domain, id, provider, name) NK3_##id,
#include "fuse_phase3.def"
#undef NK3_IMPORT
#define NK3_GL(id, name, args) NK3_##id,
#include "fuse_gl_scalar.def"
#undef NK3_GL
} Nk3Service;

typedef struct {
    uint32_t offset, size;
} Nk3Allocation;

typedef struct {
    uint32_t header, capacity, frames, written;
} Nk3Buffer;

typedef struct {
    Nk2PcmOutput pcm;
    uint32_t handle, callback, user;
    unsigned head, count;
    unsigned pending[NK3_QUEUE_BUFFERS];
    bool playing, pumping;
    Nk3Buffer buffers[NK3_QUEUE_BUFFERS];
} Nk3Queue;

struct Nk3Runtime {
    Nk2GuestMemory memory;
    GuestFreeList free_spans;
    Nk3Allocation allocations[GUEST_HEAP_ALLOCATION_SLOTS];
    uint32_t heap_top;
    int root_fd, files[NK3_FD_COUNT];
    Nk3Invoke invoke;
    uint32_t deferred_audio_callback, common_modes;
    void *opaque;
    const Nk3Class *classes;
    size_t class_count;
    Nk3Queue queue;
};

void nk3_put_word(uint8_t *bytes, uint32_t word);
uint32_t nk3_alloc(Nk3Runtime *runtime, uint32_t size);
bool nk3_free(Nk3Runtime *runtime, uint32_t address);
Nk2Status nk3_audio_call(Nk3Runtime *runtime, Nk2GuestCall *call, Nk3Service service);
void nk3_audio_dispose(Nk3Runtime *runtime);

#endif
