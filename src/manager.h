#pragma once

#include "animation.h"
#include "input.h"
#include "layout/param.h"
#include "output.h"
#include "seat.h"
#include "wallpaper.h"
#include "window.h"

#include <nullspace/layouts.h>
#include <stdbool.h>
#include <stdint.h>
#include <wayland-util.h>

#define HIDDEN_POS_X (-1000000)
#define HIDDEN_POS_Y (-1000000)

struct wl_display;
struct wlr_scene_tree;
struct wlr_output_layout;

struct WindowManager {
    struct Window* overview_focused;
    struct wl_list windows, // Window, creation order
        focus_stack,        // Window, most recently focused last
        layer_surfaces,     // LayerSurface
        minimized_windows;  // Window, newest at .prev

    struct AnimationsConfig animations;
    struct WallpaperConfig wallpaper;
    struct LibinputConfig libinput;

    char* kb_layout;

    uint64_t next_window_id;

    int32_t tiled_gap_outer_h, tiled_gap_outer_v, tiled_gap_inner_h,
        tiled_gap_inner_v, nmasters;

    enum Layout layout, space_layouts[SPACE_COUNT];

    int rounded_corners_radius, border_width;

    float deco_color_active[4], deco_color_font_active[4],
        deco_color_font_inactive[4], deco_color_inactive[4],
        deco_color_button_active[4], deco_color_button_inactive[4], mfact;

    bool anim_resync, layout_dirty, resizing, smart_gaps, center_overspread,
        center_when_single_stack, space_layout_locked[SPACE_COUNT];
};

extern struct WindowManager wm;

void wm_init(void);
void wm_finish(void);
void wm_set_layout(enum Layout layout);

void wm_switch_space(int space);
void wm_switch_space_on(struct Output* out, int space);
void wm_move_window_to_space(struct Window* window, int space);
void wm_minimize_window(struct Window* window);
void wm_restore_window(struct Window* window);
void wm_assign_new_window_space(struct Window* window, int space);
void wm_set_kb_layout(const char* layout);
void wm_mark_layout_dirty(void);
void wm_mark_space_urgent(int space);
void wm_mark_space_urgent_on(struct Output* out, int space);

void wm_schedule_frames(void);
bool wm_animation_active(void);
void wm_animation_tick_all(void);

struct Window* wm_focus_stack_top(void);
struct Window* wm_next_window(struct Window* window);
struct Window* wm_focus_stack_top_except(struct Window* skip);

bool wm_tiles_collide(
    const struct AnimationBox* from, const struct AnimationBox* to,
    const struct Window* self
);

bool wm_set_wallpaper_path(const char* path);
void wm_invalidate_wallpaper(void);

bool wm_bell_init(void);
void wm_bell_ring(void);

struct Window* wm_restore_last_minimized(void);
