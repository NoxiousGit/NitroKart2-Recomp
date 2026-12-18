#ifndef NK2_FUSE_AUDIO_H
#define NK2_FUSE_AUDIO_H

#include "fuse_formats.h"
#include <aaudio/AAudio.h>

typedef struct {
    // All operations belong to the host thread that opened the output.
    AAudioStream *stream;
    Nk2AudioFormat format;
} Nk2PcmOutput;

Nk2Status nk2_audio_open(Nk2PcmOutput *output, const Nk2AudioFormat *format);
aaudio_result_t nk2_audio_start(Nk2PcmOutput *output);
Nk2Status nk2_audio_write(Nk2PcmOutput *output, const Nk2GuestMemory *memory, uint32_t guest_buffer,
                         int64_t timeout_ns, aaudio_result_t *written);
aaudio_result_t nk2_audio_close(Nk2PcmOutput *output);

#endif
