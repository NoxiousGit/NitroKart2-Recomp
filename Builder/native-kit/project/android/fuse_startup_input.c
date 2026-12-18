#include "fuse_startup_input.h"
#include "display_geometry.h"

#include <jni.h>
#include <math.h>
#include <stdlib.h>

void nk4_input_set_active(Nk4Input *input, bool active) {
    if (input->active == active) return;
    input->active = active;
    for (unsigned i = 0; i < 32; ++i) {
        if (input->pointers & (UINT32_C(1) << i)) {
            const Nk4Event event = {.type = NK4_CANCEL, .pointer = i, .nanos = input->touch_time};
            input->receive(input->opaque, &event);
        }
    }
    input->pointers = 0;
    input->touch_time = input->accel_time = 0;
}

bool nk4_input_deliver(Nk4Input *input, Nk4Event event) {
    if (!input->active || !input->receive || event.nanos <= 0) return false;
    if (event.type == NK4_ACCEL) {
        if (event.nanos <= input->accel_time || !isfinite(event.x) ||
            !isfinite(event.y) || !isfinite(event.z)) return false;
        input->accel_time = event.nanos;
    } else {
        if (event.type > NK4_CANCEL || event.pointer >= 32 || event.nanos < input->touch_time ||
            !isfinite(event.x) || !isfinite(event.y)) return false;
        const uint32_t bit = UINT32_C(1) << event.pointer;
        if ((event.type == NK4_DOWN) == ((input->pointers & bit) != 0)) return false;
        if (event.type == NK4_DOWN) input->pointers |= bit;
        if (event.type == NK4_UP || event.type == NK4_CANCEL) input->pointers &= ~bit;
        input->touch_time = event.nanos;
    }
    input->receive(input->opaque, &event);
    return true;
}

typedef struct {
    Nk4Event events[6];
    unsigned count;
} RouteProbe;

static void capture_probe(void *opaque, const Nk4Event *event) {
    RouteProbe *probe = opaque;
    if (probe->count < 6) probe->events[probe->count] = *event;
    ++probe->count;
}

bool nk4_probe_input_route(void) {
    RouteProbe probe = {0};
    Nk4Input input = {.receive = capture_probe, .opaque = &probe};
    const Nk4Event down = {NK4_DOWN, 3, 10, .25f, .75f, 0};
    const Nk4Event move = {NK4_MOVE, 3, 11, .5f, .75f, 0};
    const Nk4Event up = {NK4_UP, 3, 12, .5f, .75f, 0};
    const Nk4Event accel = {NK4_ACCEL, 0, 7, 1, -2, 3};
    if (nk4_input_deliver(&input, down)) return false;
    nk4_input_set_active(&input, true);
    if (!nk4_input_deliver(&input, down) || !nk4_input_deliver(&input, move) ||
        !nk4_input_deliver(&input, up) || !nk4_input_deliver(&input, accel) ||
        nk4_input_deliver(&input, accel)) return false;
    Nk4Event second = down;
    second.nanos = 13;
    if (!nk4_input_deliver(&input, second)) return false;
    nk4_input_set_active(&input, false);
    if (nk4_input_deliver(&input, move) || probe.count != 6) return false;
    return probe.events[0].pointer == 3 && probe.events[1].x == .5f &&
           probe.events[2].type == NK4_UP && probe.events[3].z == 3 &&
           probe.events[5].type == NK4_CANCEL && probe.events[5].pointer == 3;
}

typedef struct {
    Nk4Input input;
    unsigned evidence;
} InputProof;

static void receive(void *opaque, const Nk4Event *event) {
    InputProof *proof = opaque;
    if (event->type == NK4_UP) proof->evidence |= 1;
    if (event->type == NK4_ACCEL) proof->evidence |= 2;
}

JNIEXPORT jlong JNICALL Java_org_nitrokart2_recomp_Phase4Input_create(JNIEnv *env, jclass owner) {
    (void)env;
    (void)owner;
    InputProof *proof = calloc(1, sizeof *proof);
    if (!proof) return 0;
    proof->input.receive = receive;
    proof->input.opaque = proof;
    return (jlong)(uintptr_t)proof;
}

JNIEXPORT void JNICALL Java_org_nitrokart2_recomp_Phase4Input_destroy(JNIEnv *env, jclass owner, jlong handle) {
    (void)env;
    (void)owner;
    InputProof *proof = (InputProof *)(uintptr_t)handle;
    if (proof) nk4_input_set_active(&proof->input, false);
    free(proof);
}

JNIEXPORT void JNICALL Java_org_nitrokart2_recomp_Phase4Input_active(
    JNIEnv *env, jclass owner, jlong handle, jboolean enabled) {
    (void)env;
    (void)owner;
    InputProof *proof = (InputProof *)(uintptr_t)handle;
    if (proof) nk4_input_set_active(&proof->input, enabled == JNI_TRUE);
}

JNIEXPORT jint JNICALL Java_org_nitrokart2_recomp_Phase4Input_touch(
    JNIEnv *env, jclass owner, jlong handle, jint action, jint pointer, jlong nanos,
    jint width, jint height, jfloat x, jfloat y) {
    (void)env;
    (void)owner;
    InputProof *proof = (InputProof *)(uintptr_t)handle;
    if (!proof || action < NK4_DOWN || action > NK4_CANCEL || width <= 0 || height <= 0 ||
        !isfinite(x) || !isfinite(y)) return 0;
    const DisplayRect content = display_content_rect(width, height, (DisplayInsets){0}, width, height, false);
    const PresentationViewport view = display_viewport(content, width, height, height, false);
    if (!view.width || !view.height) return 0;
    float point[2], position[2];
    display_touch_point(view, height, width, height, height, x, y, point, position);
    if (action == NK4_DOWN && (position[0] < 0 || position[0] > 1 || position[1] < 0 || position[1] > 1))
        return 0;
    const Nk4Event event = {(Nk4EventType)action, (unsigned)pointer, nanos, position[0], position[1], 0};
    const unsigned before = proof->evidence;
    nk4_input_deliver(&proof->input, event);
    return (jint)(proof->evidence & ~before);
}

JNIEXPORT jint JNICALL Java_org_nitrokart2_recomp_Phase4Input_accel(
    JNIEnv *env, jclass owner, jlong handle, jlong nanos, jint rotation, jfloat x, jfloat y, jfloat z) {
    (void)env;
    (void)owner;
    InputProof *proof = (InputProof *)(uintptr_t)handle;
    if (!proof || rotation < 0 || rotation > 3) return 0;
    float horizontal[] = {x, -y, -x, y};
    float vertical[] = {y, x, -y, -x};
    const Nk4Event event = {NK4_ACCEL, 0, nanos, horizontal[rotation], vertical[rotation], z};
    const unsigned before = proof->evidence;
    nk4_input_deliver(&proof->input, event);
    return (jint)(proof->evidence & ~before);
}
