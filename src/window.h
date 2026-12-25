#pragma once

#include "animation.h"
#include "border.h"
#include "decoration.h"
#include "icon.h"
#include "server.h"

#include <nullspace/layouts.h>
#include <scenefx/types/wlr_scene.h>
#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/box.h>

#define WINDOW_SPACE_UNSET (-1)

struct wlr_xwayland_surface;

struct BorderFade {
    int64_t start_ms, dur_ms;
    float from, to, cur;
    bool active, fading;
};

struct Window {
    struct Animation anim;

    struct wl_listener map, unmap, commit, destroy, request_move,
        wlr_request_activate, wlr_request_close, request_resize,
        request_maximize, request_fullscreen, request_minimize, set_title,
        set_app_id, ov_scale_commit, dialog_set_modal, dialog_destroy,
        set_parent, capture_source_destroy;

#ifdef XWAYLAND
    struct wl_listener xw_map, xw_unmap, xw_destroy, xw_request_configure,
        xw_request_move, xw_request_resize, xw_request_maximize,
        xw_request_fullscreen, xw_request_minimize, xw_request_activate,
        xw_request_close, xw_set_title, xw_set_parent, xw_set_class,
        xw_associate, xw_dissociate, xw_tree_destroy;
#endif

    struct AnimationBox target_box;

    struct wl_list link, // WindowManager.windows
        focus_link,      // WindowManager.focus_stack
        minimized_link;  // WindowManager.minimized_windows

    struct Output* output;
    struct Zoom* zoom;             // ?NULL, running open animation
    struct Decoration* decoration; // ?NULL (stacking only, no tiles/fullscreen)
    struct Border border,          // surface
        border_tab;                // tab (stacking)

    struct BorderFade border_fade;
    struct Icon* icon;         // current, applied on commit
    struct Icon* pending_icon; // ?NULL

    struct wlr_ext_foreign_toplevel_handle_v1* foreign_handle;
    struct wlr_foreign_toplevel_handle_v1* wlr_handle;
    struct wlr_foreign_toplevel_handle_v1* last_foreign_parent;
    struct wlr_xdg_toplevel* xdg_toplevel;
    struct wlr_xdg_dialog_v1* xdg_dialog;

#ifdef XWAYLAND
    struct wlr_xwayland_surface* xwayland_surface;
    struct wlr_scene_tree* xw_surface_tree;
#endif
    struct wlr_scene_tree* saved_parent_tree;
    struct wlr_scene_tree* frame_tree;
    struct wlr_scene_tree* scene_tree;
    struct wlr_scene_tree* popup_tree;
    struct wlr_scene* capture_scene;
    struct wlr_ext_image_capture_source_v1* capture_source;

    uint64_t id;
    char *title, *app_id;

    struct NodeTag node_tag;

    int32_t max_saved_x, max_saved_y,   // maximized saved
        max_saved_w, max_saved_h,       //
        saved_x, saved_y,               // regular saved
        snap_x, snap_y, snap_w, snap_h, // overview snapshot
        fs_x, fs_y, fs_w, fs_h,         // floating
        x, y, width, height,            // regular
        prop_w, prop_h,                 //
        reveal_dir, hide_dir,           //
        last_tl, last_tr, last_bl,      //
        last_br,                        //
        overview_x, overview_y,         // control
        overview_w, overview_h,         //
        ov_target_x, ov_target_y, ov_from_x, ov_from_y;

    int32_t clip_w, clip_h;
    float size_per, // tiled size weight
        ov_scale,   // 0.0-1 hover progress
        ov_scale_from, ov_scale_to;

    int space;

    enum Layout decoration_state;

    bool initial_configure_sent, maximized, rules_applied, pending_icon_cleared,
        decoration_state_set, prop_valid, pos_valid, has_target, closed, mapped,
        fullscreen, space_hidden, minimized, blur_enabled, ov_scale_hooked,
        skip_next_anim, snap_valid, border_disabled, border_rule_set,
        max_saved_valid;

#ifdef XWAYLAND
    bool is_xwayland,
        xw_bound; // `xw_map`/`xw_unmap` registered
#endif
};

void window_create(struct wlr_xdg_toplevel* xdg_toplevel);
void window_destroy(struct Window* window);
void window_close(struct Window* window);
void window_raise(struct Window* window);
void window_activate(struct Window* window);
void window_reparent(struct Window* window, bool to_float);
void window_update_corners(struct Window* window);
void window_icon_set_pending(struct Window* w, struct Icon* icon);
void window_set_borders_enabled(bool enabled);
void window_refresh_borders(void);
void window_refresh_border_colors(void);
void window_refresh_border(struct Window* window);
void window_set_fullscreen(struct Window* window, bool fullscreen);
void window_set_position(struct Window* window, int32_t x, int32_t y);
void window_set_size(struct Window* window, int32_t w, int32_t h);
void window_set_tiled(struct Window* window, bool tiled);
void window_set_clip(struct Window* window, int32_t w, int32_t h);
void window_set_activated(struct Window* window, bool activated);
void window_set_maximized(struct Window* window, bool maximized);
void window_toggle_maximized(struct Window* window);
void window_clear_clip(struct Window* window);
void window_resync_clip(struct Window* window);
void window_border_fade_step(struct Window* w, int64_t now);
bool window_border_fading(const struct Window* w);
void window_save_geometry(struct Window* window);
void window_restore_geometry(struct Window* window);
void window_apply_target(
    struct Window* w, int32_t nx, int32_t ny, int32_t nw, int32_t nh
);

void window_get_size_hints(
    const struct Window* w, int32_t* min_w, int32_t* min_h, int32_t* max_w,
    int32_t* max_h
);
void window_clamp_to_size_hints(
    const struct Window* w, int32_t* width, int32_t* height
);

bool window_usable_area(const struct Window* w, struct wlr_box* out);
int32_t window_visual_top_offset(const struct Window* w);
void window_clamp_to_usable(
    struct Window* w, int32_t* x, int32_t* y, int32_t* width, int32_t* height
);

#ifdef XWAYLAND
void window_create_xwayland(struct wlr_xwayland_surface* xw);
#endif

struct Window* window_from_id(uint64_t id);
struct Window* window_from_scene_node(const struct wlr_scene_node* node);
struct Window* window_focused(void);
struct Window* window_parent(const struct Window* window);
struct Window* window_at(
    double lx, double ly, struct wlr_surface** surface, double* sx, double* sy
);

struct Window*
window_from_ext_handle(const struct wlr_ext_foreign_toplevel_handle_v1* h);

int32_t window_border_width(const struct Window* w);
bool window_is_transient(const struct Window* window);

struct wlr_surface* window_wlr_surface(const struct Window* window);
const char* window_title(const struct Window* window);
const char* window_app_id(const struct Window* window);

void window_dialog_init(struct wl_display* display);
void window_dialog_finish(void);
bool window_is_modal(const struct Window* w);
bool window_is_tile(const struct Window* w);

struct Window* window_modal_target(struct Window* w);
struct wlr_ext_image_capture_source_v1* window_capture_source(struct Window* w);
