#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wayland-util.h>

struct Output;
struct wlr_scene_buffer;
struct wallpaper_buffer;

struct WallpaperConfig {
    char* path;
    int32_t blur_radius, blur_passes;
    bool blur_enabled;
};

struct WallpaperOutput {
    struct Output* output;
    struct wlr_scene_buffer* scene_buffer;
    struct wl_list link;

    struct wlr_scene_buffer* fade_buffer;
    struct wl_event_source* fade_timer;

    struct wallpaper_buffer* cached_sharp;
    struct wallpaper_buffer* cached_blurred;

    int32_t fade_step, fade_steps, width, height, //
        drawn_w, drawn_h, drawn_blur_radius, drawn_blur_passes;

    bool drawn_loaded, drawn_valid, drawn_blur_active, drawn_blur_enabled;
};

bool wallpaper_load_image(const char* path);
void wallpaper_invalidate_all(void);
bool wallpaper_blur_wanted(void);

void wallpaper_worker_init(void);
void wallpaper_worker_finish(void);

void wallpaper_finish(void);

struct WallpaperOutput* wallpaper_output_create(struct Output* output);
void wallpaper_output_destroy(struct WallpaperOutput* wpo);

void wallpaper_update_output(struct Output* output);
void wallpaper_update_all(void);
