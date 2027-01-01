#include "manager.h"

#include "animation.h"
#include "border.h"
#include "config.h"
#include "controller.h"
#include "decoration.h"
#include "layout/param.h"
#include "log.h"
#include "output.h"
#include "rules.h"
#include "seat.h"
#include "server.h"
#include "space.h"
#include "wallpaper.h"
#include "window.h"
#include "zoom.h"

#include <ns-util.h>
#include <nullspace/layouts.h>
#include <scenefx/types/wlr_scene.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_system_bell_v1.h>
#include <wlr/util/box.h>

#define LOG_TOPIC "wm"

struct WindowManager wm;

static void apply_space_rules(void) {
    for (int i = 0; i < SPACE_COUNT; i++) {
        enum Layout l = config.default_layout;
        if (rules_space_layout(i, &l)) {
            wm.space_layouts[i] = l;
            wm.space_layout_locked[i] = true;
        } else {
            wm.space_layouts[i] = config.default_layout;
            wm.space_layout_locked[i] = false;
        }
    }

    wm.layout = wm.space_layouts[1]; // DEFAULT
}

void wm_schedule_frames(void) {
    struct Output* o = NULL;
    wl_list_for_each(o, &server.outputs, link) {
        if (!o->removed) wlr_output_schedule_frame(o->wlr_output);
    }
}

static struct {
    struct wlr_scene_rect* rect;
    int64_t start_ms;
    bool active;
} bell;

static void bell_set_alpha(float a) {
    wlr_scene_rect_set_color(bell.rect, (float[4]){a, a, a, a});
}

static void bell_tick(int64_t now) {
    if (!bell.active) return;

    int64_t elapsed = now - bell.start_ms;
    if (elapsed >= CFG_BELL_DURATION_MS) {
        bell.active = false;
        wlr_scene_node_set_enabled(&bell.rect->node, false);
        return;
    }

    float t = 1.0f - (float)elapsed / CFG_BELL_DURATION_MS;
    bell_set_alpha(CFG_BELL_PEAK_ALPHA * t * t);
}

bool wm_bell_init(void) {
    bell.rect = wlr_scene_rect_create(
        &server.scene->tree, 0, 0, (float[4]){0, 0, 0, 0}
    );

    if (bell.rect == NULL) {
        log_warn("Failed to create system bell overlay");
        return false;
    }

    wlr_scene_node_set_enabled(&bell.rect->node, false);
    bell.start_ms = -CFG_BELL_COOLDOWN_MS;
    return true;
}

void wm_bell_ring(void) {
    if (bell.rect == NULL) return;

    int64_t now = animation_now_ms();
    if (now - bell.start_ms < CFG_BELL_COOLDOWN_MS) return;

    struct wlr_box box;
    wlr_output_layout_get_box(server.output_layout, NULL, &box);
    if (wlr_box_empty(&box)) return;

    wlr_scene_rect_set_size(bell.rect, box.width, box.height);
    wlr_scene_node_set_position(&bell.rect->node, box.x, box.y);
    wlr_scene_node_raise_to_top(&bell.rect->node);
    wlr_scene_node_set_enabled(&bell.rect->node, true);
    bell_set_alpha(CFG_BELL_PEAK_ALPHA);

    bell.start_ms = now;
    bell.active = true;

    wm_schedule_frames();
}

void wm_mark_layout_dirty(void) {
    wm.layout_dirty = true;
    wm_schedule_frames();
}

void wm_mark_space_urgent_on(struct Output* out, int space) {
    if (out == NULL || out->removed) return;
    if (space < 0 || space >= SPACE_COUNT) return;
    if (space == out->current_space) return;
    if (out->space_urgent[space]) return;

    out->space_urgent[space] = true;
    ext_workspace_update_states();
    controller_notify_spaces();
}

void wm_mark_space_urgent(int space) {
    wm_mark_space_urgent_on(output_focused(), space);
}

static bool is_peer(const struct Window* w) {
    return !w->closed && w->mapped && !w->space_hidden && w->has_target
        && window_is_tile(w);
}

// Narrows `lo`/`hi` to where the gap (`g0` start, `g1` end) is negative.
static void narrow(int32_t g0, int32_t g1, double* lo, double* hi) {
    if (g0 >= 0 && g1 >= 0) {
        *hi = *lo;
        return;
    }

    if (g0 < 0 && g1 < 0) return;

    const double t = (double)g0 / ((double)g0 - (double)g1);
    if (g0 >= 0 && t > *lo) *lo = t;
    if (g1 >= 0 && t < *hi) *hi = t;
}

// True if two linearly moving window boxes overlap at any point.
static bool collide(
    const struct AnimationBox* a0, const struct AnimationBox* a1,
    const struct AnimationBox* b0, const struct AnimationBox* b1
) {
    double lo = 0.0, hi = 1.0;
    narrow(b0->x - a0->x - a0->width, b1->x - a1->x - a1->width, &lo, &hi);
    narrow(a0->x - b0->x - b0->width, a1->x - b1->x - b1->width, &lo, &hi);
    narrow(b0->y - a0->y - a0->height, b1->y - a1->y - a1->height, &lo, &hi);
    narrow(a0->y - b0->y - b0->height, a1->y - b1->y - b1->height, &lo, &hi);

    return hi - lo > 1e-6;
}

static struct AnimationBox visible_box(const struct Window* w) {
    return w->zoom != NULL ? zoom_box(w->zoom) : w->anim.from;
}

bool wm_tiles_collide(
    const struct AnimationBox* from, const struct AnimationBox* to,
    const struct Window* self
) {
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w == self || !is_peer(w)) continue;

        const struct AnimationBox now = visible_box(w);
        if (collide(from, to, &now, &w->anim.to)) return true;
    }

    return false;
}

// Total edge movement (0 for non-moving clients).
static int32_t travel(const struct Animation* a) {
    const struct AnimationBox *f = &a->from, *t = &a->to;
    return abs(t->x - f->x) + abs(t->y - f->y)
         + abs(t->x + t->width - f->x - f->width)
         + abs(t->y + t->height - f->y - f->height);
}

static void jump(struct Window* w) {
    struct Animation* a = &w->anim;
    a->from = a->current = a->to;
    a->running = false;

    window_set_position(w, a->to.x, a->to.y);
    window_set_size(w, a->to.width, a->to.height);
    window_clear_clip(w);
    zoom_open(w);
}

static void resync_tiles(void) {
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (!is_peer(w)) continue;
        w->anim.from = w->anim.current;
        w->anim.start_ms = 0;
    }

    // Pop the farthest-moving window that collides until none do.
    for (;;) {
        struct Window* worst = NULL;
        int32_t far = 0;

        wl_list_for_each(w, &wm.windows, link) {
            if (!is_peer(w) || travel(&w->anim) <= far) continue;

            const struct AnimationBox now = visible_box(w);
            if (!wm_tiles_collide(&now, &w->anim.to, w)) continue;

            worst = w;
            far = travel(&w->anim);
        }

        if (worst == NULL) break;
        jump(worst);
    }

    zoom_resync();
}

bool wm_animation_active(void) {
    if (bell.active || zoom_active()) return true;
    if (!wm.animations.enabled) return false;
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || !w->mapped) continue;
        if (w->anim.running || window_border_fading(w)) return true;
        if (w->hide_dir != 0) return true;
    }

    return false;
}

void wm_animation_tick_all(void) {
    int64_t now = animation_now_ms();
    bell_tick(now);

    if (wm.anim_resync) {
        wm.anim_resync = false;
        resync_tiles();
    }

    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || !w->mapped) continue;
        window_border_fade_step(w, now);

        if (!w->anim.running && w->hide_dir == 0) continue;

        if (w->anim.running) {
            animation_step(&w->anim, now);
            window_set_position(w, w->anim.current.x, w->anim.current.y);

            if (!w->anim.running) {
                const bool move = w->anim.type == ANIM_MOVE;
                const bool shrinking = w->anim.to.width < w->anim.from.width
                                    || w->anim.to.height < w->anim.from.height;

                if (move) {
                    window_set_size(w, w->anim.to.width, w->anim.to.height);
                }

                if (move && shrinking) {
                    window_set_clip(w, w->anim.to.width, w->anim.to.height);
                } else {
                    window_clear_clip(w);
                }
            } else if (w->anim.type == ANIM_MOVE) {
                window_set_clip(
                    w, w->anim.current.width, w->anim.current.height
                );
            } else {
                window_clear_clip(w);
            }
        }

        if (w->hide_dir != 0 && !w->anim.running) {
            window_set_position(w, HIDDEN_POS_X, w->y);
            w->hide_dir = 0;
        }
    }

    const bool active = wm_animation_active();
    zoom_tick_all(now);

    if (active) {
        struct Window* it = NULL;
        wl_list_for_each(it, &wm.windows, link) {
            if (it->closed || !it->mapped) continue;
            struct Decoration* d = it->decoration;
            if (d == NULL || d->blur_win == NULL) continue;
            if (!d->blur_win->node.enabled) continue;

            wlr_scene_node_set_enabled(&d->blur_win->node, false);
            wlr_scene_node_set_enabled(&d->blur_win->node, true);
        }
    }
}

struct Window* wm_focus_stack_top(void) {
    if (wl_list_empty(&wm.focus_stack)) return NULL;
    struct wl_list* cur = wm.focus_stack.prev;
    while (cur != &wm.focus_stack) {
        struct Window* w = wl_container_of(cur, w, focus_link);
        if (!w->closed && w->mapped && !w->space_hidden) return w;
        cur = cur->prev;
    }

    return NULL;
}

struct Window* wm_focus_stack_top_except(struct Window* skip) {
    struct Window* w = NULL;
    wl_list_for_each_reverse(w, &wm.focus_stack, focus_link) {
        if (w == skip || w->closed || !w->mapped || w->space_hidden) continue;
        return w;
    }

    return NULL;
}

struct Window* wm_next_window(struct Window* window) {
    struct wl_list* sentinel = &wm.windows;
    struct wl_list* stop = window ? &window->link : sentinel;
    struct wl_list* cur = stop->next;

    while (cur != stop) {
        if (cur == sentinel) {
            cur = cur->next;
            continue;
        }

        struct Window* w = wl_container_of(cur, w, link);
        if (!w->closed && w->mapped && !w->space_hidden) return w;
        cur = cur->next;
    }

    return NULL;
}

void wm_set_kb_layout(const char* layout) {
    if (layout == NULL) return;
    if (wm.kb_layout != NULL && strcmp(wm.kb_layout, layout) == 0) return;

    free(wm.kb_layout);
    wm.kb_layout = strdup(layout);
    controller_notify_kb_layout();
}

static void set_layout_impl(enum Layout layout) {
    const bool changed = (wm.layout != layout);
    wm.layout = layout;

    // Reparent windows to the correct scene tree.
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || w->space_hidden) continue;

        bool tiled = layouts_is_tiled(layout) && !window_is_transient(w);
        window_reparent(w, !layouts_is_tiled(layout));

        if (!changed) continue;

        window_set_tiled(w, tiled);
        deco_update_for_layout(w);
        w->prop_valid = false;
        w->has_target = false;
    }

    if (changed) controller_notify_layout();
    wm_mark_layout_dirty();
}

void wm_set_layout(enum Layout layout) {
    struct Output* out = output_focused();
    if (out != NULL && wm.space_layout_locked[out->current_space]) return;
    if (wm.layout == layout) return;

    set_layout_impl(layout);
    if (out != NULL) wm.space_layouts[out->current_space] = layout;
}

static void window_hide_offscreen(struct Window* window, int32_t dir) {
    if (window->space_hidden) return;

    if (window->pos_valid) {
        window->saved_x = window->x;
        window->saved_y = window->y;
    } else {
        window->saved_x = 0;
        window->saved_y = 0;
    }

    window->reveal_dir = 0;
    window->has_target = false;
    window->space_hidden = true;

    struct Output* out = window->output;
    if (out == NULL) out = output_primary();

    if (!wm.animations.enabled || dir == 0 || out == NULL || out->width <= 0) {
        window->anim.running = false;
        window->hide_dir = 0;
        window_set_position(window, HIDDEN_POS_X, window->y);
        return;
    }

    int32_t offset = out->width;

    int32_t nw = (window->prop_valid && window->prop_w > 0)
                   ? window->prop_w
                   : (window->width > 0 ? window->width : 1);

    int32_t nh = (window->prop_valid && window->prop_h > 0)
                   ? window->prop_h
                   : (window->height > 0 ? window->height : 1);

    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;

    int32_t nx = window->x + dir * offset;
    int32_t ny = window->y;

    struct AnimationBox from =
        window->anim.running
            ? window->anim.current
            : (window->pos_valid && window->width > 0 && window->height > 0
                   ? animation_box(
                         window->x, window->y, window->width, window->height
                     )
                   : animation_box(nx, ny, nw, nh));

    struct AnimationBox target = animation_box(nx, ny, nw, nh);

    window->hide_dir = dir;
    animation_start(
        &window->anim, ANIM_SPACE, &from, &target, wm.animations.duration_space
    );
}

void wm_switch_space_on(struct Output* out, int space) {
    if (out == NULL || out->removed) return;
    if (space < 0 || space >= SPACE_COUNT) return;
    if (space == out->current_space) return;

    const int32_t dir = (space > out->current_space) ? +1 : -1;

    struct Window* window = NULL;
    wl_list_for_each(window, &wm.windows, link) {
        if (window->closed || !window->mapped) continue;
        if (window->output != out) continue;

        if (window->space == space) { // reveal
            if (!window->space_hidden) continue;
            if (window->minimized) continue;

            window->space_hidden = false;

            // Re-enable post-zoom client.
            wlr_scene_node_set_enabled(&window->frame_tree->node, true);
            if (window->popup_tree != NULL)
                wlr_scene_node_set_enabled(&window->popup_tree->node, true);

            deco_set_visible(window, true);

            if (window->hide_dir != 0 && window->anim.running) {
                window->hide_dir = 0;
                window->reveal_dir = 0;
            } else {
                window->hide_dir = 0;
                window->anim.running = false;
                window->has_target = false;
                window->reveal_dir = dir;
                window_set_position(window, window->saved_x, window->saved_y);
            }
        } else { // hide
            window_hide_offscreen(window, -dir);
        }
    }

    out->current_space = space;
    out->space_urgent[space] = false;

    set_layout_impl(wm.space_layouts[space]);
    ext_workspace_update_states();

    struct Window* top = NULL;
    struct Window* w = NULL;
    wl_list_for_each_reverse(w, &wm.focus_stack, focus_link) {
        if (w->closed || !w->mapped || w->space_hidden) continue;
        if (w->output != out) continue;
        top = w;
        break;
    }

    if (top != NULL) {
        seat_focus(top);
    } else {
        seat_clear_focus();
        seat_update_decorations(NULL);
    }

    controller_notify_spaces();
    controller_notify_focus();
    wm_mark_layout_dirty();
    idle_update_inhibit();
}

void wm_minimize_window(struct Window* window) {
    if (window == NULL || window->closed) return;
    if (!window->mapped) return;
    if (window->minimized) return;

    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || !w->mapped || w->minimized || w->space_hidden)
            continue;

        if (window_parent(w) == window) return;
    }

    window_hide_offscreen(window, 0);
    window->minimized = true;

    if (window->wlr_handle != NULL) {
        wlr_foreign_toplevel_handle_v1_set_minimized(window->wlr_handle, true);
    }

    // Hand off the focus.
    struct wlr_surface* surface = window_wlr_surface(window);
    bool had_kbd_focus = surface != NULL && server.seat != NULL
                      && server.seat->keyboard_state.focused_surface == surface;

    wl_list_remove(&window->focus_link);
    wl_list_init(&window->focus_link);

    wl_list_insert(wm.minimized_windows.prev, &window->minimized_link);

    if (had_kbd_focus) seat_focus(NULL);

    controller_notify_window_meta(window);
    wm_mark_layout_dirty();
    idle_update_inhibit();
}

void wm_restore_window(struct Window* window) {
    if (window == NULL || window->closed) return;
    if (!window->minimized) return;

    struct Output* out = window->output;
    if (out == NULL) out = output_focused();
    if (out == NULL) return;

    if (window->space != out->current_space) {
        wm_switch_space_on(out, window->space);
    }

    window->minimized = false;

    if (window->wlr_handle != NULL) {
        wlr_foreign_toplevel_handle_v1_set_minimized(window->wlr_handle, false);
    }

    wl_list_remove(&window->minimized_link);
    wl_list_init(&window->minimized_link);

    if (window->space == out->current_space && window->space_hidden) {
        window->space_hidden = false;
        window->anim.running = false;
        window->hide_dir = 0;
        window->reveal_dir = 0;
        window->has_target = false;
        window_set_position(window, window->saved_x, window->saved_y);

        wlr_scene_node_set_enabled(&window->frame_tree->node, true);
        if (window->popup_tree != NULL)
            wlr_scene_node_set_enabled(&window->popup_tree->node, true);

        deco_set_visible(window, true);
    }

    seat_focus(window);
    if (!layouts_is_tiled(wm.layout)) window_raise(window);

    controller_notify_window_meta(window);
    wm_mark_layout_dirty();
    idle_update_inhibit();
}

struct Window* wm_restore_last_minimized(void) {
    if (wl_list_empty(&wm.minimized_windows)) return NULL;

    struct Window* w =
        wl_container_of(wm.minimized_windows.prev, w, minimized_link);

    wm_restore_window(w);
    return w;
}

void wm_switch_space(int space) { wm_switch_space_on(output_focused(), space); }

void wm_move_window_to_space(struct Window* window, int space) {
    if (space < 0 || space >= SPACE_COUNT) return;
    if (window == NULL || window->closed || window->space_hidden) return;
    if (window->space == space) return;
    if (window->output == NULL) return;

    window->space = space;
    wm_switch_space_on(window->output, space);
    window_refresh_border(window);
    controller_notify_window_meta(window);
}

void wm_assign_new_window_space(struct Window* window, int space) {
    if (window == NULL || window->closed) return;
    if (space < 0 || space >= SPACE_COUNT) return;

    struct Output* out = window->output;
    if (out == NULL) {
        out = output_focused();
        if (out == NULL) out = output_primary();
        if (out == NULL) return;

        window->output = out;
    }

    if (window->space == WINDOW_SPACE_UNSET) {
        window->space = out->current_space;
    }

    window->space = space;

    if (server.locked) {
        window->space_hidden = (space != out->current_space);
        return;
    }

    if (space != out->current_space) {
        wm_switch_space_on(out, space);
        return;
    }

    if (window->space_hidden) {
        window->anim.running = false;
        window->hide_dir = 0;
        window->reveal_dir = 0;
        window->has_target = false;
        window->space_hidden = false;

        window_set_position(window, window->saved_x, window->saved_y);
        wm_mark_layout_dirty();
        idle_update_inhibit();
    }
}

bool wm_set_wallpaper_path(const char* path) {
    if (path == NULL || path[0] == '\0') return false;

    char resolved[4096];
    const char* full = path;

    if (path[0] != '/') {
        const char* home = getenv("HOME");
        if (home != NULL) {
            (void)snprintf(resolved, sizeof(resolved), "%s/%s", home, path);
            full = resolved;
        }
    }

    char* new_path = strdup(full);
    if (new_path == NULL) return false;

    if (!wallpaper_load_image(full)) {
        free(new_path);
        return false;
    }

    free(wm.wallpaper.path);
    wm.wallpaper.path = new_path;
    wallpaper_invalidate_all();
    wm_mark_layout_dirty();
    return true;
}

void wm_invalidate_wallpaper(void) { wallpaper_invalidate_all(); }

void wm_init(void) {
    wl_list_init(&wm.windows);
    wl_list_init(&wm.focus_stack);
    wl_list_init(&wm.minimized_windows);
    wl_list_init(&wm.layer_surfaces);

    wm.layout = config.default_layout;

    wm.tiled_gap_outer_h = config.gaps;
    wm.tiled_gap_outer_v = config.gaps;
    wm.tiled_gap_inner_h = config.gaps;
    wm.tiled_gap_inner_v = config.gaps;
    wm.smart_gaps = config.smart_gaps;

    wm.nmasters = config.nmasters;
    wm.mfact = config.mfact;
    wm.center_overspread = config.center_overspread;
    wm.center_when_single_stack = config.center_when_single_stack;
    wm.rounded_corners_radius = config.corner_radius;
    wm.border_width = config.border_width;
    if (!ns_parse_hex_color(config.deco_color_active, wm.deco_color_active))
        log_warn("Bad deco_color_active");
    if (!ns_parse_hex_color(config.deco_color_inactive, wm.deco_color_inactive))
        log_warn("Bad deco_color_inactive");
    if (!ns_parse_hex_color(
            config.deco_color_button_inactive, wm.deco_color_button_inactive
        ))
        log_warn("Bad deco_color_button_inactive");

    if (!ns_parse_hex_color(
            config.deco_color_button_active, wm.deco_color_button_active
        ))
        log_warn("Bad deco_color_button_active");

    if (!ns_parse_hex_color(
            config.deco_color_font_active, wm.deco_color_font_active
        ))
        log_warn("Bad deco_color_font_active");

    if (!ns_parse_hex_color(
            config.deco_color_font_inactive, wm.deco_color_font_inactive
        ))
        log_warn("Bad deco_color_font_inactive");

    wm.animations.enabled = config.animations.enabled;
    wm.animations.open_from_top = CFG_ANIM_OPEN_FROM_TOP;
    wm.animations.duration_window = config.animations.window;
    wm.animations.duration_move = config.animations.move;
    wm.animations.duration_open = config.animations.open;
    wm.animations.duration_close = config.animations.close;
    wm.animations.duration_space = config.animations.space;

    wm.wallpaper.path = strdup(
        config.wallpaper_path ? config.wallpaper_path : CFG_WALLPAPER_PATH
    );

    wm.wallpaper.blur_enabled = CFG_BLUR_WALLPAPER;
    wm.wallpaper.blur_radius = CFG_WALLPAPER_BLUR_RADIUS;
    wm.wallpaper.blur_passes = CFG_WALLPAPER_BLUR_PASSES;

    wm.libinput.tap_state = config.input_tap_state;
    wm.libinput.natural_scroll = config.input_natural_scroll;
    wm.libinput.left_handed = config.input_left_handed;
    wm.libinput.middle_emulation = config.input_middle_emulation;
    wm.libinput.dwt = config.input_dwt;
    wm.libinput.drag = config.input_drag;
    wm.libinput.drag_lock = config.input_drag_lock;
    wm.libinput.three_finger_drag = config.input_three_finger_drag;
    wm.libinput.accel_profile = config.input_accel_profile;
    wm.libinput.accel_speed = config.input_accel_speed;
    wm.libinput.click_method = config.input_click_method;
    wm.libinput.scroll_method = config.input_scroll_method;

    wm.kb_layout = NULL;

    {
        char cursor_size_fmt[16];
        (void)snprintf(
            cursor_size_fmt, sizeof(cursor_size_fmt), "%u", config.cursor_size
        );

        setenv("XCURSOR_SIZE", cursor_size_fmt, 1);
        if (config.cursor_theme != NULL) {
            setenv("XCURSOR_THEME", config.cursor_theme, 1);
        }
    }

    border_init();
    animation_init();
    rules_init();

    apply_space_rules();
}

void wm_finish(void) {
    rules_free();
    free(wm.kb_layout);
    wm.kb_layout = NULL;

    free(wm.wallpaper.path);
    wm.wallpaper.path = NULL;
}
