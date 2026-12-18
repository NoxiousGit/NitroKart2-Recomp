#ifndef NK2_FUSE_COMPAT_H
#define NK2_FUSE_COMPAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *bytes;
    size_t size;
    uint32_t base;
} Nk2GuestMemory;

typedef struct {
    uint32_t r[4];
    uint32_t sp;
} Nk2GuestCall;

typedef enum {
    NK2_OK,
    NK2_UNKNOWN_IMPORT,
    NK2_GUEST_RANGE,
    NK2_UNSUPPORTED,
    NK2_HOST_FAILURE,
} Nk2Status;

typedef enum {
    NK2_NO_SERVICE,
#define NK2_IMPORT(domain, id, library, symbol) NK2_##id,
#include "fuse_imports.def"
#undef NK2_IMPORT
    NK2_SERVICE_COUNT,
} Nk2Service;

typedef enum {
    NK2_OBJC_SEND,
    NK2_OBJC_SUPER2,
    NK2_OBJC_STRET,
} Nk2MessageKind;

typedef struct {
    uint32_t receiver, selector, current_class, result_address;
    unsigned first_argument_word;
} Nk2Message;

void *nk2_guest_span(const Nk2GuestMemory *memory, uint32_t address, size_t size);
uint32_t nk2_read_le32(const void *data);
bool nk2_read_call_words(const Nk2GuestMemory *memory, const Nk2GuestCall *call,
                        uint32_t *words, unsigned count);
Nk2Status nk2_decode_objc(const Nk2GuestMemory *memory, const Nk2GuestCall *call,
                         Nk2MessageKind kind, size_t result_size, Nk2Message *result);
Nk2Service nk2_import_lookup(const char *library, const char *symbol);
Nk2Status nk2_call_import(const Nk2GuestMemory *memory, Nk2GuestCall *call, Nk2Service service);
Nk2Status nk2_call_graphics(const Nk2GuestMemory *memory, Nk2GuestCall *call, Nk2Service service);
bool nk2_gles_has_pvrtc(void);
Nk2Status nk2_upload_pvrtc(const uint32_t words[8],const void *data);

#endif
