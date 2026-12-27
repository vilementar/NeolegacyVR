#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RuffleVrPlayer RuffleVrPlayer;

// Argument / return value kinds for AS3 method invocation
#define RUFFLE_VR_ARG_NULL   0
#define RUFFLE_VR_ARG_BOOL   1
#define RUFFLE_VR_ARG_NUMBER 2
#define RUFFLE_VR_ARG_STRING 3

typedef struct RuffleVrCustomDrawRegion {
    char name[64];
    float x0;
    float y0;
    float x1;
    float y1;
} RuffleVrCustomDrawRegion;

// ExternalInterface callback fired synchronously when AS3 calls ExternalInterface.call(name, args...)
// args_kinds[i] is RUFFLE_VR_ARG_*; numbers in args_nums[i], bools in args_nums[i] != 0, UTF-8 strings in args_strs[i]/args_str_lens[i]
typedef void (*RuffleVrExtInterfaceCb)(
    void* user_data,
    const char* method_name,
    size_t method_len,
    const int* args_kinds,
    const double* args_nums,
    const char* const* args_strs,
    const size_t* args_str_lens,
    size_t arg_count
);

typedef void (*RuffleVrLogCb)(int is_error, const char* msg);

int  ruffle_vr_init(void);
void ruffle_vr_set_log_cb(RuffleVrLogCb cb);

// Stage a TTF/OTF device font before player creation (e.g. Mojangles7, Mojangles11, Roboto fallback).
int  ruffle_vr_stage_device_font(const char* name, size_t name_len,
                                 const uint8_t* data, size_t data_len,
                                 int is_bold, int is_italic);

// Register a staged fallback font name list (comma-separated, e.g. "Mojangles7,RobotoFallback")
// applied to newly created players so missing glyphs (e.g. Polish diacritics) render cleanly.
void ruffle_vr_set_default_fonts(const char* sans_names_csv, size_t len);

// Cache an imported SWF library (e.g. "skinHD.swf", "platformskinHD.swf") for Loader resolution.
int  ruffle_vr_cache_import_global(const char* name, size_t name_len,
                                   const uint8_t* data, size_t data_len);
int  ruffle_vr_cache_import(RuffleVrPlayer* player,
                            const char* name, size_t name_len,
                            const uint8_t* data, size_t data_len);

// Headless player lifecycle (renders offscreen via Vulkan/wgpu TextureTarget)
RuffleVrPlayer* ruffle_vr_player_create(int width, int height,
                                        const uint8_t* data, size_t len,
                                        const char* movie_url,
                                        const char* base_path);
void ruffle_vr_player_destroy(RuffleVrPlayer* player);
void ruffle_vr_player_set_ext_interface_cb(RuffleVrPlayer* player,
                                           RuffleVrExtInterfaceCb cb,
                                           void* user_data);
void ruffle_vr_player_set_viewport(RuffleVrPlayer* player, int width, int height);

// Movie properties
int   ruffle_vr_player_movie_width(RuffleVrPlayer* player);
int   ruffle_vr_player_movie_height(RuffleVrPlayer* player);
int   ruffle_vr_player_current_frame(RuffleVrPlayer* player);
float ruffle_vr_player_frame_rate(RuffleVrPlayer* player);

// Simulation + offscreen render + RGBA8 readback.
// ruffle_vr_player_render returns 1 on success and writes (w * h * 4) RGBA8 bytes into out_rgba.
// Returns 0 on failure or if out_cap < w * h * 4.
void ruffle_vr_player_tick(RuffleVrPlayer* player, float dt_seconds);
int  ruffle_vr_player_render(RuffleVrPlayer* player,
                             uint8_t* out_rgba, size_t out_cap,
                             int* out_w, int* out_h);

// AS3 method invocation (dotted path from root, "" for root itself)
int ruffle_vr_player_call_method(RuffleVrPlayer* player,
                                 const char* path, size_t path_len,
                                 const char* method, size_t method_len,
                                 const int* kinds,
                                 const double* nums,
                                 const char* const* strs,
                                 const size_t* str_lens,
                                 size_t argc);

int ruffle_vr_player_call_method_string(RuffleVrPlayer* player,
                                        const char* path, size_t path_len,
                                        const char* method, size_t method_len,
                                        char* out_utf8, size_t out_cap);

// Display object visibility / geometry queries
int ruffle_vr_player_set_visible(RuffleVrPlayer* player,
                                 const char* path, size_t path_len,
                                 int visible);
int ruffle_vr_player_get_rect(RuffleVrPlayer* player,
                              const char* path, size_t path_len,
                              float* out_xywh);
int ruffle_vr_player_custom_draw_regions(RuffleVrPlayer* player,
                                         RuffleVrCustomDrawRegion* out_regions,
                                         size_t max_regions);

// Input events
void ruffle_vr_player_mouse_move(RuffleVrPlayer* player, double x, double y);
void ruffle_vr_player_mouse_button(RuffleVrPlayer* player, double x, double y,
                                   int button, int down);
void ruffle_vr_player_mouse_wheel(RuffleVrPlayer* player, int delta);
void ruffle_vr_player_key(RuffleVrPlayer* player, int flash_keycode, int down);
void ruffle_vr_player_char(RuffleVrPlayer* player, uint32_t codepoint);

#ifdef __cplusplus
}
#endif
