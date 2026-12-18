#ifndef NK2_INDEX_BUFFER_TRIAL_H
#define NK2_INDEX_BUFFER_TRIAL_H

#include <GLES/gl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if defined(__aarch64__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#endif

typedef struct Nk2IndexTrial Nk2IndexTrial;
enum { NK2_INDEX_COMPARE = 1, NK2_INDEX_TIMED = 2, NK2_INDEX_QUALIFIED = 3 };
enum { NK2_TRACK_BANDICOOT_BEACH=0x1d9685a8, NK2_TRACK_HAUNTED_HOVEL=0x3aecc788 };
#define NK2_TRACK_MAYAN_MAYHEM UINT32_C(0xffbe2e62)
#define NK2_TRACK_WACKY_VOLCANO UINT32_C(0x3cd37f19)
#define NK2_TRACK_ANARCHY_IN_ANTARCTICA UINT32_C(0x3ae5debe)
#define NK2_TRACK_BAYOU_BLOWOUT UINT32_C(0x85c775ac)
typedef struct {
    uint32_t ptr, width, stride;
    GLenum type;
    GLint components;
    GLsizei input_stride;
    const uint8_t *source;
    bool enabled;
} Nk2ClientArray;

static inline unsigned nk2_max_guest_index(const uint8_t *indices, unsigned count, unsigned size) {
    unsigned last=0;
    if (size==1) {
#if defined(__aarch64__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        if (count>=16) {
            uint8x16_t maxima=vdupq_n_u8(0);
            do {
                maxima=vmaxq_u8(maxima,vld1q_u8(indices));
                indices+=16;
                count-=16;
            } while (count>=16);
            last=vmaxvq_u8(maxima);
        }
#endif
        for (unsigned i=0;i<count;++i) if (indices[i]>last) last=indices[i];
    } else {
#if defined(__aarch64__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        if (count>=8) {
            uint16x8_t maxima=vdupq_n_u16(0);
            do {
                maxima=vmaxq_u16(maxima,vreinterpretq_u16_u8(vld1q_u8(indices)));
                indices+=16;
                count-=8;
            } while (count>=8);
            last=vmaxvq_u16(maxima);
        }
#endif
        for (size_t i=0;i<count;++i) {
            unsigned index=(unsigned)indices[2*i] | (unsigned)indices[2*i+1]<<8;
            if (index>last) last=index;
        }
    }
    return last;
}

Nk2IndexTrial *nk2_index_trial_create(unsigned mode);
void nk2_index_trial_destroy(Nk2IndexTrial *trial);
bool nk2_index_trial_frame(Nk2IndexTrial *trial, unsigned race_frame);
void nk2_index_trial_begin_race(Nk2IndexTrial *trial, uint32_t track_key);
void nk2_index_trial_resume(Nk2IndexTrial *trial, uint32_t track_key);
void nk2_index_trial_menu(Nk2IndexTrial *trial);
void nk2_index_trial_end_race(Nk2IndexTrial *trial);
void nk2_index_trial_clear(Nk2IndexTrial *trial, GLbitfield mask);
void nk2_index_trial_arrays(Nk2IndexTrial *trial, GLenum mode, GLint first, GLsizei count);
bool nk2_index_trial_elements(Nk2IndexTrial *trial, GLenum mode, GLsizei count, GLenum type,
                              const uint8_t *bytes, unsigned last, uint32_t caller, const Nk2ClientArray arrays[11],
                              unsigned client_unit);
bool nk2_index_trial_present(Nk2IndexTrial *trial);

#endif
