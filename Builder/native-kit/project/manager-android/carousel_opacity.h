#ifndef NK2_CAROUSEL_OPACITY_H
#define NK2_CAROUSEL_OPACITY_H

#include <stdint.h>

typedef struct {
    uint32_t shade, visibility;
} Nk2CardPaint;

static inline Nk2CardPaint nk2_card_paint(uint32_t distance, uint32_t fade_start,
                                        uint32_t divisor, uint32_t transparency) {
    const uint32_t one=0x10000;
    if (transparency>=one) return (Nk2CardPaint){one,0};
    uint32_t shade=one-(distance<fade_start ? distance : fade_start)/divisor;
    uint32_t opacity=one-transparency;
    uint32_t visibility=opacity>=shade ? one : (uint32_t)(((uint64_t)opacity<<16)/shade);
    return (Nk2CardPaint){shade,visibility};
}

static inline uint32_t nk2_card_scale(uint32_t normalized, uint32_t factor) {
    return (uint32_t)(((uint64_t)normalized*factor+0x8000)>>16);
}

#endif
