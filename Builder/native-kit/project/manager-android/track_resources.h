#ifndef NK2_TRACK_RESOURCES_H
#define NK2_TRACK_RESOURCES_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char *name;
    uint32_t key;
    uint32_t first_word;
    bool compact_vertices;
} Nk2TrackResource;

/* Ordinary .trk resources in the order of the original four cups.
 * check-course-identities.py checks each key and on-disk signature. */
static const Nk2TrackResource nk2_tracks[] = {
    {"BandicootBeach",      0x1d9685a8, 0x505a4c50, true},
    {"HauntedHovel",        0x3aecc788, 0x505a4c50, true},
    {"MayanMayhem",         0xffbe2e62, 0x505a4c50, true},
    {"WackyVolcano",        0x3cd37f19, 0xf00a9c78, true},
    {"AnarchyInAntarctica", 0x3ae5debe, 0x505a4c50, true},
    {"BayouBlowout",        0x85c775ac, 0x505a4c50, true},
    {"HellenicHijinx",      0x98967348, 0x505a4c50, true},
    {"LunaticLaboratory",   0x9c09246e, 0x505a4c50, true},
    {"CactusCapers",        0xf0fdd64d, 0x505a4c50, true},
    {"GoofyGalaxy",         0x1d4a9683, 0xf00a9c78, true},
    {"CrazyInKartMandu",    0x3557b1c1, 0x505a4c50, true},
    {"StinkySewers",        0xea0560ab, 0x505a4c50, true},
};
enum { NK2_TRACK_COUNT = sizeof nk2_tracks / sizeof nk2_tracks[0] };

static inline const Nk2TrackResource *nk2_track_for_key(uint32_t key) {
    for (unsigned i = 0; i < NK2_TRACK_COUNT; ++i)
        if (nk2_tracks[i].key == key) return &nk2_tracks[i];
    return 0;
}

#endif
