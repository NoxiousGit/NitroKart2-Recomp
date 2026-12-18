#ifndef NK2_APPLICATION_STATE_H
#define NK2_APPLICATION_STATE_H
#include <jni.h>
#include "fuse_phase3_internal.h"
#include "pvrtc_atc_cache.h"
enum { ram_size = 0x28000, config_ram = 0x100000, boot_ram = 0x800000, ram_base = 0x2fff0000 };
typedef struct {
    uint32_t r[16], cpsr;
    uint8_t bytes[];
} ApplicationState;
static inline uint32_t nk2_image_word(const ApplicationState *state, uint32_t address) {
    return nk2_read_le32(state->bytes + 0x5000 + (address - 0x1c7000));
}

static inline uint32_t nk2_bound_object(const ApplicationState *state, Nk3Runtime *runtime, uint32_t slot) {
    const uint8_t *object = nk2_guest_span(&runtime->memory, nk2_image_word(state, slot), 4);
    return object ? nk2_read_le32(object) : 0;
}

#ifdef NK2_COLD_START
enum { nk2_cold_inputs = 1 };
#else
enum { nk2_cold_inputs = 0 };
#endif
typedef struct Nk2Display Nk2Display;
#ifdef NK2_INTERACTIVE
extern const uint32_t nk2_play_memory_size;
#endif
bool nk2_frame_message(Nk2Display *display, ApplicationState *state, Nk3Runtime *runtime);
bool nk2_present_game_buffer(Nk2Display *display, uint32_t *variation, unsigned frame, unsigned race_start);
bool nk2_frame_diagnostics(Nk2Display *display);
bool nk2_presentation_profile(Nk2Display *display);
bool nk2_race_phase_profile(Nk2Display *display);
bool nk2_periodic_frame_evidence(Nk2Display *display);
bool nk2_texture_profile(Nk2Display *display);
int nk2_raster_scale(Nk2Display *display);
#ifdef NK2_RASTER_HD
bool nk2_display_submit_sprite(Nk2Display *display,uint32_t width,uint32_t height,uint32_t type,const void *pixels,
                               bool base_only);
#endif
#if defined(NK2_FAULT_TRACE) || defined(NK2_TUNNEL_WITNESS)
int nk2_fault_trace_option(Nk2Display *display,const char *name);
bool nk2_save_fault_draw(Nk2Display *display,const void *data,size_t length,unsigned frame,unsigned ordinal);
#endif
#ifdef NK2_FAULT_TRACE
bool nk2_save_fault_frame(Nk2Display *display,unsigned frame,unsigned skip);
#endif
Nk2AtcResult nk2_display_submit_atc(Nk2Display *display,const uint32_t words[8],const void *pixels,
                                   Nk2TextureFallback fallback,void *owner);
bool nk2_display_flush_atc(Nk2Display *display,Nk2TextureFallback fallback,void *owner);
unsigned nk2_presentation_hz(Nk2Display *display);
bool nk2_observe_race(Nk2Display *display);
bool nk2_race_pilot(Nk2Display *display);
#ifdef NK2_ACTIVITY_LIFECYCLE
bool nk2_wait_active_surface(Nk2Display *display,unsigned frame);
#endif
unsigned nk2_index_buffer_mode(Nk2Display *display);
int64_t nk2_poll_touch(Nk2Display *display);
bool nk2_touch_latency(Nk2Display *display);
bool nk2_multiplayer_status(Nk2Display *display);
#ifdef NK2_GRAPHICS_OPTIONS
unsigned nk2_graphics_settings(Nk2Display *display);
unsigned nk2_graphics_language(Nk2Display *display);
void nk2_change_graphics_setting(Nk2Display *display, bool rate, bool from_race);
void nk2_apply_graphics_extent(Nk2Display *display);
#endif
bool nk2_acceleration(Nk2Display *display,uint32_t axes[3]);
bool nk2_save_menu(Nk2Display *display, uint32_t entry);
#ifdef NK2_PLAY_AUDIO
bool nk2_audio_loading_trial(Nk2Display *display);
bool nk2_save_audio(Nk2Display *display, const uint8_t *wave, size_t size, bool race);
bool nk2_set_media_focus(Nk2Display *display, bool active);
#endif
int nk2_create_display(JNIEnv *env, jobject activity, jobject surface, ApplicationState *s, Nk3Runtime *runtime,
                       jbyteArray cells, uint32_t *clear_mask, int executable, const char *directory, const char *catalog,
                       uint32_t head, int archive, jbyteArray pixels);
int nk2_construct_context(ApplicationState *s, Nk3Runtime *rt, Nk2Display *display, int executable, const char *directory, const char *catalog,
                          uint32_t head, int archive);
int nk2_drawable_height(Nk2Display *display);
int nk2_hud_cutout_inset(Nk2Display *display);
#ifdef NK2_HUD_25
void nk2_hud_cutout_sides(Nk2Display *display,int *left,int *right);
void nk2_release_menu_texture_pages(Nk2Display *display);
#endif
#endif
