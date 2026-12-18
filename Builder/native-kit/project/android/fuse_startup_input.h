#ifndef NK2_FUSE_STARTUP_INPUT_H
#define NK2_FUSE_STARTUP_INPUT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { NK4_DOWN, NK4_MOVE, NK4_UP, NK4_CANCEL, NK4_ACCEL } Nk4EventType;

typedef struct {
    Nk4EventType type;
    unsigned pointer;
    int64_t nanos;
    float x, y, z;
} Nk4Event;

typedef void (*Nk4Receive)(void *opaque, const Nk4Event *event);

typedef struct {
    bool active;
    uint32_t pointers;
    int64_t touch_time, accel_time;
    Nk4Receive receive;
    void *opaque;
} Nk4Input;

void nk4_input_set_active(Nk4Input *input, bool active);
bool nk4_input_deliver(Nk4Input *input, Nk4Event event);
bool nk4_probe_input_route(void);

#endif
