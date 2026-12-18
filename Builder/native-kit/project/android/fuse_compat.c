#define _POSIX_C_SOURCE 200809L
#include "fuse_compat.h"

#include <string.h>
#include <time.h>

typedef enum { SYSTEM, GRAPHICS } Domain;

typedef struct {
    const char *library;
    const char *symbol;
    Domain domain;
} Import;

static const Import imports[NK2_SERVICE_COUNT] = {
#define NK2_IMPORT(domain, id, library, symbol) [NK2_##id] = {library, symbol, domain},
#include "fuse_imports.def"
#undef NK2_IMPORT
};

void *nk2_guest_span(const Nk2GuestMemory *memory, uint32_t address, size_t size) {
    if (!memory || !memory->bytes || !address || address < memory->base) return NULL;
    size_t offset = address - memory->base;
    if (offset > memory->size || size > memory->size - offset ||
        size > (UINT64_C(1) << 32) - address) return NULL;
    return memory->bytes + offset;
}

uint32_t nk2_read_le32(const void *data) {
    const uint8_t *p = data;
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t word) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(word >> (8 * i));
}

bool nk2_read_call_words(const Nk2GuestMemory *memory, const Nk2GuestCall *call,
                        uint32_t *words, unsigned count) {
    if (!call || (count && !words)) return false;
    const unsigned in_registers = count < 4 ? count : 4;
    if (count > 4) {
        if (call->sp % 4 || (uint64_t)(count - 4) * 4 > SIZE_MAX) return false;
        const uint8_t *stack = nk2_guest_span(memory, call->sp, (size_t)(count - 4) * 4);
        if (!stack) return false;
        for (unsigned i = 4; i < count; ++i) words[i] = nk2_read_le32(stack + (size_t)(i - 4) * 4);
    }
    for (unsigned i = 0; i < in_registers; ++i) words[i] = call->r[i];
    return true;
}

Nk2Status nk2_decode_objc(const Nk2GuestMemory *memory, const Nk2GuestCall *call,
                         Nk2MessageKind kind, size_t result_size, Nk2Message *result) {
    if (!call || !result) return NK2_UNSUPPORTED;
    Nk2Message message = {0};
    switch (kind) {
    case NK2_OBJC_SEND:
        message.receiver = call->r[0];
        message.selector = call->r[1];
        message.first_argument_word = 2;
        break;
    case NK2_OBJC_SUPER2: {
        const uint8_t *super = nk2_guest_span(memory, call->r[0], 8);
        if (!super) return NK2_GUEST_RANGE;
        message.receiver = nk2_read_le32(super);
        message.current_class = nk2_read_le32(super + 4);
        message.selector = call->r[1];
        message.first_argument_word = 2;
        break;
    }
    case NK2_OBJC_STRET:
        if (!result_size) return NK2_UNSUPPORTED;
        if (!nk2_guest_span(memory, call->r[0], result_size)) return NK2_GUEST_RANGE;
        message.result_address = call->r[0];
        message.receiver = call->r[1];
        message.selector = call->r[2];
        message.first_argument_word = 3;
        break;
    default:
        return NK2_UNSUPPORTED;
    }
    *result = message;
    return NK2_OK;
}

Nk2Service nk2_import_lookup(const char *library, const char *symbol) {
    if (!library || !symbol) return NK2_NO_SERVICE;
    for (Nk2Service id = NK2_NO_SERVICE + 1; id < NK2_SERVICE_COUNT; ++id) {
        if (!strcmp(library, imports[id].library) && !strcmp(symbol, imports[id].symbol)) return id;
    }
    return NK2_NO_SERVICE;
}

static Nk2Status call_clock(const Nk2GuestMemory *memory, Nk2GuestCall *call, Nk2Service service) {
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now)) return NK2_HOST_FAILURE;
    if (service == NK2_CF_TIME) {
        const double seconds = (double)now.tv_sec - 978307200.0 + (double)now.tv_nsec / 1e9;
        uint64_t bits;
        memcpy(&bits, &seconds, sizeof bits);
        call->r[0] = (uint32_t)bits;
        call->r[1] = (uint32_t)(bits >> 32);
        return NK2_OK;
    }

    // Darwin ARM32 timeval: signed seconds and microseconds, both 32 bits.
    if (call->r[1]) return NK2_UNSUPPORTED;
    uint8_t *timeval = nk2_guest_span(memory, call->r[0], 8);
    if (!timeval) return NK2_GUEST_RANGE;
    if (now.tv_sec < INT32_MIN || now.tv_sec > INT32_MAX) return NK2_UNSUPPORTED;
    write_le32(timeval, (uint32_t)now.tv_sec);
    write_le32(timeval + 4, (uint32_t)(now.tv_nsec / 1000));
    call->r[0] = 0;
    return NK2_OK;
}

static Nk2Status call_memory(const Nk2GuestMemory *memory, Nk2GuestCall *call, Nk2Service service) {
    const uint32_t address = call->r[0], argument = call->r[1], count = call->r[2];
    if (service == NK2_STRLEN) {
        const uint8_t *start = nk2_guest_span(memory, address, 1);
        if (!start) return NK2_GUEST_RANGE;
        size_t length = memory->size - (address - memory->base);
        const uint64_t until_end = (UINT64_C(1) << 32) - address;
        if (length > until_end) length = (size_t)until_end;
        const uint8_t *end = memchr(start, 0, length);
        if (!end) return NK2_GUEST_RANGE;
        call->r[0] = (uint32_t)(end - start);
        return NK2_OK;
    }

    uint8_t *data = nk2_guest_span(memory, address, count);
    if (!data) return NK2_GUEST_RANGE;
    if (service == NK2_MEMSET) {
        memset(data, (int)(uint8_t)argument, count);
        return NK2_OK;
    }
    if (service == NK2_MEMCHR) {
        const uint8_t *found = memchr(data, (int)(uint8_t)argument, count);
        call->r[0] = found ? address + (uint32_t)(found - data) : 0;
        return NK2_OK;
    }

    const uint8_t *other = nk2_guest_span(memory, argument, count);
    if (!other) return NK2_GUEST_RANGE;
    if (service == NK2_MEMCMP) {
        call->r[0] = (uint32_t)memcmp(data, other, count);
    } else if (service == NK2_MEMMOVE) {
        memmove(data, other, count);
    } else {
        if (count && (uint64_t)address + count > argument &&
            (uint64_t)argument + count > address) return NK2_UNSUPPORTED;
        memcpy(data, other, count);
    }
    return NK2_OK;
}

Nk2Status nk2_call_import(const Nk2GuestMemory *memory, Nk2GuestCall *call, Nk2Service service) {
    if (service <= NK2_NO_SERVICE || service >= NK2_SERVICE_COUNT) return NK2_UNKNOWN_IMPORT;
    if (!call) return NK2_UNSUPPORTED;
    if (imports[service].domain == GRAPHICS) return nk2_call_graphics(memory, call, service);
    if (service == NK2_CF_TIME || service == NK2_GETTIMEOFDAY) return call_clock(memory, call, service);
    return call_memory(memory, call, service);
}
