#include "fuse_audio.h"

Nk2Status nk2_audio_open(Nk2PcmOutput *output, const Nk2AudioFormat *format) {
    if (!output || output->stream || !nk2_is_pcm16(format) ||
        !(format->sample_rate >= 1 && format->sample_rate <= INT32_MAX)) return NK2_UNSUPPORTED;
    const int32_t rate = (int32_t)format->sample_rate;
    if (rate != format->sample_rate) return NK2_UNSUPPORTED;
    AAudioStreamBuilder *builder = NULL;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return NK2_HOST_FAILURE;
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setChannelCount(builder, (int32_t)format->channels);
    AAudioStreamBuilder_setSampleRate(builder, rate);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStream *stream = NULL;
    const aaudio_result_t status = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (status != AAUDIO_OK) return NK2_HOST_FAILURE;
    if (AAudioStream_getSharingMode(stream) != AAUDIO_SHARING_MODE_SHARED ||
        AAudioStream_getFormat(stream) != AAUDIO_FORMAT_PCM_I16 ||
        AAudioStream_getChannelCount(stream) != (int32_t)format->channels ||
        AAudioStream_getSampleRate(stream) != rate) {
        AAudioStream_close(stream);
        return NK2_UNSUPPORTED;
    }
    *output = (Nk2PcmOutput){stream, *format};
    return NK2_OK;
}

aaudio_result_t nk2_audio_start(Nk2PcmOutput *output) {
    if (!output || !output->stream) return AAUDIO_ERROR_INVALID_STATE;
    return AAudioStream_requestStart(output->stream);
}

Nk2Status nk2_audio_write(Nk2PcmOutput *output, const Nk2GuestMemory *memory, uint32_t guest_buffer,
                         int64_t timeout_ns, aaudio_result_t *written) {
    if (!output || !output->stream || !written || timeout_ns < 0) return NK2_UNSUPPORTED;
    Nk2AudioBuffer buffer;
    const Nk2Status status = nk2_read_pcm_buffer(memory, guest_buffer, &output->format, &buffer);
    if (status != NK2_OK) return status;
    const void *data = nk2_guest_span(memory, buffer.data, buffer.size);
    if (!data || buffer.data % 2 || (uintptr_t)data % 2) return NK2_GUEST_RANGE;
    *written = buffer.frames ? AAudioStream_write(output->stream, data, (int32_t)buffer.frames, timeout_ns) : 0;
    return *written < 0 ? NK2_HOST_FAILURE : NK2_OK;
}

aaudio_result_t nk2_audio_close(Nk2PcmOutput *output) {
    if (!output || !output->stream) return AAUDIO_ERROR_INVALID_STATE;
    AAudioStream_requestStop(output->stream);
    const aaudio_result_t status = AAudioStream_close(output->stream);
    output->stream = NULL;
    return status;
}
