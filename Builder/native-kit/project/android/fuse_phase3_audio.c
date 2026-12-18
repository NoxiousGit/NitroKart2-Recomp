#include "fuse_phase3_internal.h"

enum { BUFFER_DATA = 32 };

void nk3_audio_dispose(Nk3Runtime *runtime) {
    Nk3Queue *queue = &runtime->queue;
    if (!queue->handle) return;
    nk2_audio_close(&queue->pcm);
    for (unsigned i = 0; i < NK3_QUEUE_BUFFERS; ++i) nk3_free(runtime, queue->buffers[i].header);
    nk3_free(runtime, queue->handle);
    *queue = (Nk3Queue){0};
}

static Nk2Status queue_open(Nk3Runtime *runtime, Nk2GuestCall *call) {
    uint32_t words[7];
    if (!nk2_read_call_words(&runtime->memory, call, words, 7)) return NK2_GUEST_RANGE;
    Nk3Queue *queue = &runtime->queue;
    if (queue->handle || (!runtime->invoke && words[1] != runtime->deferred_audio_callback) ||
        !words[1] || words[3] || (words[4] && words[4] != runtime->common_modes) || words[5])
        return NK2_UNSUPPORTED;
    uint8_t *target = nk2_guest_span(&runtime->memory, words[6], 4);
    if (!target) return NK2_GUEST_RANGE;
    Nk2AudioFormat format;
    Nk2Status status = nk2_read_audio_format(&runtime->memory, words[0], &format);
    if (status != NK2_OK) return status;
    uint32_t handle = nk3_alloc(runtime, 8);
    if (!handle) return NK2_GUEST_RANGE;
    status = nk2_audio_open(&queue->pcm, &format);
    if (status != NK2_OK) {
        nk3_free(runtime, handle);
        return status;
    }
    queue->handle = handle;
    queue->callback = words[1];
    queue->user = words[2];
    nk3_put_word(target, handle);
    call->r[0] = 0;
    return NK2_OK;
}

static Nk2Status queue_buffer(Nk3Runtime *runtime, Nk2GuestCall *call) {
    Nk3Queue *queue = &runtime->queue;
    uint8_t *target = nk2_guest_span(&runtime->memory, call->r[2], 4);
    if (!target) return NK2_GUEST_RANGE;
    const uint32_t capacity = call->r[1];
    if (!capacity || capacity > UINT32_MAX - BUFFER_DATA) return NK2_UNSUPPORTED;
    unsigned slot = 0;
    while (slot < NK3_QUEUE_BUFFERS && queue->buffers[slot].header) ++slot;
    if (slot == NK3_QUEUE_BUFFERS) return NK2_UNSUPPORTED;
    const uint32_t header = nk3_alloc(runtime, BUFFER_DATA + capacity);
    if (!header) return NK2_GUEST_RANGE;
    uint8_t *bytes = nk2_guest_span(&runtime->memory, header, BUFFER_DATA);
    memset(bytes, 0, BUFFER_DATA);
    nk3_put_word(bytes, capacity);
    nk3_put_word(bytes + 4, header + BUFFER_DATA);
    queue->buffers[slot] = (Nk3Buffer){.header = header, .capacity = capacity};
    nk3_put_word(target, header);
    call->r[0] = 0;
    return NK2_OK;
}

static Nk2Status queue_enqueue(Nk3Runtime *runtime, Nk2GuestCall *call) {
    Nk3Queue *queue = &runtime->queue;
    if (!call->r[1] || call->r[2] || call->r[3] || queue->count >= NK3_QUEUE_BUFFERS)
        return NK2_UNSUPPORTED;
    unsigned slot = 0;
    while (slot < NK3_QUEUE_BUFFERS && queue->buffers[slot].header != call->r[1]) ++slot;
    if (slot == NK3_QUEUE_BUFFERS) return NK2_UNSUPPORTED;
    for (unsigned i = 0; i < queue->count; ++i) {
        if (queue->pending[(queue->head + i) % NK3_QUEUE_BUFFERS] == slot) return NK2_UNSUPPORTED;
    }
    Nk3Buffer *sample = &queue->buffers[slot];
    Nk2AudioBuffer buffer;
    const Nk2Status status = nk2_read_waveout_buffer(&runtime->memory, sample->header, &queue->pcm.format, &buffer);
    if (status != NK2_OK) return status;
    if (buffer.capacity != sample->capacity || buffer.data != sample->header + BUFFER_DATA || !buffer.frames)
        return NK2_UNSUPPORTED;
    sample->frames = buffer.frames;
    sample->written = 0;
    queue->pending[(queue->head + queue->count++) % NK3_QUEUE_BUFFERS] = slot;
    call->r[0] = 0;
    return NK2_OK;
}

Nk2Status nk3_audio_call(Nk3Runtime *runtime, Nk2GuestCall *call, Nk3Service service) {
    if (service == NK3_QUEUE_NEW) return queue_open(runtime, call);
    Nk3Queue *queue = &runtime->queue;
    if (!queue->handle || call->r[0] != queue->handle) return NK2_UNSUPPORTED;
    switch (service) {
    case NK3_QUEUE_ALLOC: return queue_buffer(runtime, call);
    case NK3_QUEUE_ENQUEUE: return queue_enqueue(runtime, call);
    case NK3_QUEUE_START:
        if (!runtime->invoke || call->r[1] || queue->playing) return NK2_UNSUPPORTED;
        if (nk2_audio_start(&queue->pcm) != AAUDIO_OK) return NK2_HOST_FAILURE;
        queue->playing = true;
        break;
    case NK3_QUEUE_STOP:
        if (call->r[1] != 1 || queue->pumping) return NK2_UNSUPPORTED;
        if (AAudioStream_requestStop(queue->pcm.stream) != AAUDIO_OK) return NK2_HOST_FAILURE;
        queue->playing = false;
        queue->head = queue->count = 0;
        break;
    case NK3_QUEUE_DISPOSE:
        if (call->r[1] != 1 || queue->pumping) return NK2_UNSUPPORTED;
        nk3_audio_dispose(runtime);
        break;
    default: return NK2_UNKNOWN_IMPORT;
    }
    call->r[0] = 0;
    return NK2_OK;
}

Nk2Status nk3_pump_audio(Nk3Runtime *runtime) {
    if (!runtime) return NK2_UNSUPPORTED;
    Nk3Queue *queue = &runtime->queue;
    if (!queue->playing || !queue->count || queue->pumping) return NK2_OK;
    AAudioStream *stream = queue->pcm.stream;
    const aaudio_stream_state_t state = AAudioStream_getState(stream);
    if (state != AAUDIO_STREAM_STATE_STARTED && state != AAUDIO_STREAM_STATE_STARTING)
        return NK2_HOST_FAILURE;
    const uint32_t frame_bytes = queue->pcm.format.bytes_per_frame;
    for (unsigned i = 0; i < queue->count; ++i) {
        Nk3Buffer *buffer = &queue->buffers[queue->pending[(queue->head + i) % NK3_QUEUE_BUFFERS]];
        const uint32_t remaining = buffer->frames - buffer->written;
        if (!remaining) continue;
        const void *data = nk2_guest_span(&runtime->memory,
            buffer->header + BUFFER_DATA + buffer->written * frame_bytes, remaining * frame_bytes);
        if (!data) return NK2_GUEST_RANGE;
        const aaudio_result_t written = AAudioStream_write(stream, data, (int32_t)remaining, 0);
        if (written == AAUDIO_ERROR_WOULD_BLOCK || written == 0) break;
        if (written < 0 || (uint32_t)written > remaining) return NK2_HOST_FAILURE;
        buffer->written += (uint32_t)written;
        if (buffer->written != buffer->frames) break;
    }
    // AudioQueue returns a buffer once it has acquired its contents. AAudio owns
    // every copied frame after write() succeeds, even while the speaker is priming.
    const Nk3Buffer *first = &queue->buffers[queue->pending[queue->head]];
    if (first->written!=first->frames) return NK2_OK;
    Nk2GuestCall frame = {{queue->user, queue->handle, first->header, 0}, 0};
    queue->head = (queue->head + 1) % NK3_QUEUE_BUFFERS;
    --queue->count;
    queue->pumping = true;
    const Nk2Status result = runtime->invoke(runtime->opaque, queue->callback, &frame);
    queue->pumping = false;
    return result;
}
