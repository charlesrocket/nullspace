#include "window.h"

#include "animation.h"
#include "border.h"
#include "config.h"
#include "controller.h"
#include "cursor.h"
#include "decoration.h"
#include "icon.h"
#include "layout/param.h"
#include "log.h"
#include "manager.h"
#include "output.h"
#include "overview.h"
#include "rules.h"
#include "seat.h"
#include "security.h"
#include "server.h"
#include "zoom.h"

#include <math.h>
#include <nullspace/layouts.h>
#include <scenefx/types/fx/clipped_region.h>
#include <scenefx/types/wlr_scene.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_dialog_v1.h>
#include <wlr/util/box.h>
#include <wlr/util/edges.h>
#include <wlr/util/log.h>
#ifdef XWAYLAND
#include <wlr/xwayland.h>
#include <xcb/xcb_icccm.h>
#endif

#define LOG_TOPIC "window"

#ifdef XWAYLAND
static void xw_unbind(struct Window* window);
#endif

static struct wl_listener new_dialog_listener;
static bool dialog_initialized;

static int imin(int a, int b) { return a < b ? a : b; }

static struct wlr_scene_tree* layer_for_layout(enum Layout layout) {
    return layouts_is_tiled(layout) ? server.tile_tree : server.float_tree;
}

bool window_usable_area(const struct Window* w, struct wlr_box* out) {
    if (w == NULL || out == NULL) return false;

    const struct Output* o = w->output;
    if (o == NULL) o = output_primary();
    if (o == NULL) return false;

    if (o->area_set && o->area_width > 0 && o->area_height > 0) {
        *out = (struct wlr_box){
            .x = o->area_x,
            .y = o->area_y,
            .width = o->area_width,
            .height = o->area_height,
        };

        return true;
    }

    if (o->width <= 0 || o->height <= 0) return false;

    *out = (struct wlr_box){
        .x = o->pos_x,
        .y = o->pos_y,
        .width = o->width,
        .height = o->height,
    };

    return true;
}

int32_t window_visual_top_offset(const struct Window* w) {
    if (w == NULL) return 0;
    if (w->closed || w->decoration == NULL || w->decoration->tab == NULL) {
        return 0;
    }

    return config.slider_height + window_border_width(w);
}

void window_clamp_to_usable(
    struct Window* w, int32_t* x, int32_t* y, int32_t* width, int32_t* height
) {
    if (x == NULL || y == NULL || width == NULL || height == NULL) return;

    struct wlr_box ua;
    if (!window_usable_area(w, &ua)) return;
    if (ua.width <= 0 || ua.height <= 0) return;

    const int32_t deco_top = window_visual_top_offset(w);
    int32_t max_h = ua.height - deco_top;
    if (max_h < 1) max_h = 1;

    if (*width > ua.width) *width = ua.width;
    if (*height > max_h) *height = max_h;

    if (*x + *width > ua.x + ua.width) *x = ua.x + ua.width - *width;
    if (*y + *height > ua.y + ua.height) *y = ua.y + ua.height - *height;
    if (*x < ua.x) *x = ua.x;

    const int32_t min_y = ua.y + deco_top;
    if (*y < min_y) *y = min_y;
}

void window_get_size_hints(
    const struct Window* w, int32_t* min_w, int32_t* min_h, int32_t* max_w,
    int32_t* max_h
) {
    *min_w = *min_h = 0;
    *max_w = *max_h = 0;

    if (w == NULL || w->closed) return;

#ifdef XWAYLAND
    if (w->is_xwayland) {
        if (w->xwayland_surface == NULL) return;
        const xcb_size_hints_t* h = w->xwayland_surface->size_hints;
        if (h == NULL) return;

        if (h->min_width > 0) *min_w = h->min_width;
        if (h->min_height > 0) *min_h = h->min_height;
        if (h->max_width > 0) *max_w = h->max_width;
        if (h->max_height > 0) *max_h = h->max_height;

        return;
    }
#endif

    if (w->xdg_toplevel == NULL) return;

    const struct wlr_xdg_toplevel_state* s = &w->xdg_toplevel->current;
    *min_w = (int32_t)s->min_width;
    *min_h = (int32_t)s->min_height;
    *max_w = (int32_t)s->max_width;
    *max_h = (int32_t)s->max_height;
}

void window_clamp_to_size_hints(
    const struct Window* w, int32_t* width, int32_t* height
) {
    if (w == NULL || width == NULL || height == NULL) return;
    if (w->closed || w->maximized || w->fullscreen) return;

    int32_t min_w = 0, min_h = 0, max_w = 0, max_h = 0;
    window_get_size_hints(w, &min_w, &min_h, &max_w, &max_h);

    if (min_w <= 0 && min_h <= 0 && max_w <= 0 && max_h <= 0) return;

    if (max_w > 0 && *width > max_w) *width = max_w;
    if (max_h > 0 && *height > max_h) *height = max_h;
    if (min_w > 0 && *width < min_w) *width = min_w;
    if (min_h > 0 && *height < min_h) *height = min_h;

    if (*width < 1) *width = 1;
    if (*height < 1) *height = 1;
}

struct CornerApply {
    const struct wlr_surface* root;
    struct fx_corner_radii radii;
    int applied;
};

static bool surface_is_under(
    const struct wlr_surface* surface, const struct wlr_surface* root
) {
    while (surface != NULL) {
        if (surface == root) return true;

        struct wlr_subsurface* sub =
            wlr_subsurface_try_from_wlr_surface((struct wlr_surface*)surface);

        if (sub == NULL) break;

        surface = sub->parent;
    }

    return false;
}

static void
apply_radius(struct wlr_scene_buffer* buf, int sx, int sy, void* data) {
    (void)sx;
    (void)sy;

    struct CornerApply* ctx = data;
    struct wlr_scene_surface* sc_surf = wlr_scene_surface_try_from_buffer(buf);
    if (sc_surf == NULL) return;
    if (!surface_is_under(sc_surf->surface, ctx->root)) return;

    wlr_scene_buffer_set_corner_radii(buf, ctx->radii);
    ctx->applied++;
}

static int corner_radius_for(const struct Window* window) {
    if (wm.rounded_corners_radius < 2 || window->fullscreen) return 0;

    int r = wm.rounded_corners_radius;
    if (r < 0) r = 0;
    if (r > UINT16_MAX) r = UINT16_MAX;

    const int32_t bw = window_border_width(window);
    int32_t cw = window->width - 2 * bw;
    int32_t ch = window->height - 2 * bw;
    if (cw > 0 && ch > 0) r = imin(r, imin(cw, ch) / 2);

    return r;
}

int32_t window_border_width(const struct Window* w) {
    if (w == NULL || w->fullscreen || w->border_disabled) return 0;
    return border_width();
}

static uint16_t radius_u16(int32_t r) { return r > 0 ? (uint16_t)r : 0; }

static void window_sync_offsets(struct Window* w) {
    if (w->scene_tree == NULL) return;

    const int32_t bw = window_border_width(w);
    wlr_scene_node_set_position(&w->scene_tree->node, bw, bw);

    if (w->popup_tree != NULL && w->pos_valid) {
        wlr_scene_node_set_position(&w->popup_tree->node, w->x + bw, w->y + bw);
    }
}

static void window_update_border(struct Window* window) {
    window_sync_offsets(window);

    if (window->fullscreen || window_border_width(window) <= 0
        || window->border.rect == NULL) {
        border_hide(&window->border);
        return;
    }

    const int32_t bw = window_border_width(window);
    int32_t ow = window->width;
    int32_t oh = window->height;

    if (window->clip_w > 0) ow = imin(ow, window->clip_w);
    if (window->clip_h > 0) oh = imin(oh, window->clip_h);

    int32_t cw = ow - 2 * bw;
    int32_t ch = oh - 2 * bw;

    const struct wlr_box content = {bw, bw, cw, ch};
    const struct fx_corner_radii radii = {
        .top_left = radius_u16(window->last_tl),
        .top_right = radius_u16(window->last_tr),
        .bottom_left = radius_u16(window->last_bl),
        .bottom_right = radius_u16(window->last_br),
    };

    const struct Decoration* deco = window->decoration;
    if (deco != NULL && deco->tab != NULL && deco->tab_w > 0) {
        border_update_notched(
            &window->border, content, radii, deco->tab_x,
            deco->tab_x + deco->tab_w + 2 * bw
        );
    } else {
        border_update(&window->border, content, radii, false);
    }
}

void window_update_corners(struct Window* window) {
    if (window == NULL || window->closed || window->scene_tree == NULL) return;

    struct wlr_surface* root = window_wlr_surface(window);
    if (root == NULL) return;

    int r = corner_radius_for(window);
    int tl = r, tr = r, bl = r, br = r;

    const int32_t bw = window_border_width(window);
    const struct Decoration* deco = window->decoration;
    if (r > 0 && deco != NULL && deco->tab != NULL) {
        const int win_w = window->width > 0 ? window->width : 1;

        // An arc may use all the room beside the tab/slider border.
        tl = imin(tl, deco->tab_x - bw);
        tr = imin(tr, win_w - (deco->tab_x + deco->tab_w + 2 * bw) - bw);
        if (tl < 0) tl = 0;
        if (tr < 0) tr = 0;
    }

    if (window->last_tl == tl && window->last_tr == tr && window->last_bl == bl
        && window->last_br == br) {
        window_update_border(window);
        return;
    }

    struct CornerApply ctx = {
        .root = root,
        .radii =
            {
                    .top_left = (uint16_t)tl,
                    .top_right = (uint16_t)tr,
                    .bottom_left = (uint16_t)bl,
                    .bottom_right = (uint16_t)br,
                    },
        .applied = 0,
    };

    wlr_scene_node_for_each_buffer(
        &window->scene_tree->node, apply_radius, &ctx
    );

    if (ctx.applied == 0) return;

    window->last_tl = tl;
    window->last_tr = tr;
    window->last_bl = bl;
    window->last_br = br;

    deco_update_position(window);
    deco_update_blur(window);
    window_update_border(window);
}

// May return NULL for X11 windows whose wl_surface is not associated yet.
struct wlr_surface* window_wlr_surface(const struct Window* window) {
#ifdef XWAYLAND
    if (window->is_xwayland) { return window->xwayland_surface->surface; }
#endif
    return window->xdg_toplevel->base->surface;
}

const char* window_title(const struct Window* window) {
    return window->title ? window->title : "";
}

const char* window_app_id(const struct Window* window) {
    return window->app_id ? window->app_id : "";
}

struct Window*
window_from_ext_handle(const struct wlr_ext_foreign_toplevel_handle_v1* h) {
    if (h == NULL) return NULL;

    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (!w->closed && w->foreign_handle == h) return w;
    }

    return NULL;
}

// Look up the window that owns a given toplevel (NULL when the toplevel has no
// scene tree yet).
static struct Window*
window_from_xdg_toplevel(const struct wlr_xdg_toplevel* toplevel) {
    if (toplevel == NULL || toplevel->base == NULL) return NULL;
    if (toplevel->base->data == NULL) return NULL;

    struct wlr_scene_tree* tree = toplevel->base->data;
    return window_from_scene_node(&tree->node);
}

// Parent (transient-for) of `window`, if any.
struct Window* window_parent(const struct Window* window) {
    if (window == NULL || window->closed) return NULL;

#ifdef XWAYLAND
    if (window->is_xwayland) {
        struct wlr_xwayland_surface* px = window->xwayland_surface != NULL
                                            ? window->xwayland_surface->parent
                                            : NULL;

        if (px == NULL || px->data == NULL) return NULL;

        struct Window* pw =
            window_from_scene_node(&((struct wlr_scene_tree*)px->data)->node);

        return (pw != NULL && !pw->closed) ? pw : NULL;
    }
#endif

    if (window->xdg_toplevel == NULL) return NULL;

    struct Window* pw = window_from_xdg_toplevel(window->xdg_toplevel->parent);

    return (pw != NULL && !pw->closed) ? pw : NULL;
}

bool window_is_transient(const struct Window* window) {
    return window_parent(window) != NULL;
}

bool window_is_modal(const struct Window* w) {
    if (w == NULL || w->closed) return false;
#ifdef XWAYLAND
    if (w->is_xwayland) {
        return w->xwayland_surface != NULL && w->xwayland_surface->modal;
    }
#endif
    return w->xdg_dialog != NULL && w->xdg_dialog->modal;
}

struct Window* window_modal_target(struct Window* w) {
    for (int depth = 0; w != NULL && depth < 16; depth++) {
        struct Window* next = NULL;
        struct Window* c = NULL;
        wl_list_for_each_reverse(c, &wm.windows, link) {
            if (c == w || c->closed || !c->mapped || c->minimized) continue;
            if (!window_is_modal(c) || window_parent(c) != w) continue;
            next = c;
            break;
        }

        if (next == NULL) break;
        w = next;
    }

    return w;
}

static bool window_logical_box(
    const struct Window* w, int32_t* x, int32_t* y, int32_t* ww, int32_t* hh
) {
    if (w->has_target) {
        *x = w->target_box.x;
        *y = w->target_box.y;
        *ww = w->target_box.width;
        *hh = w->target_box.height;
        return true;
    }

    if (w->pos_valid && w->width > 0 && w->height > 0) {
        *x = w->x;
        *y = w->y;
        *ww = w->width;
        *hh = w->height;
        return true;
    }

    return false;
}

static void dialog_detach(struct Window* w) {
    if (w->xdg_dialog == NULL) return;
    wl_list_remove(&w->dialog_set_modal.link);
    wl_list_remove(&w->dialog_destroy.link);
    w->xdg_dialog = NULL;
}

static void dialog_handle_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* w = wl_container_of(l, w, dialog_destroy);
    dialog_detach(w);
}

static void dialog_handle_set_modal(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* w = wl_container_of(l, w, dialog_set_modal);
    if (w->closed || !w->mapped || !window_is_modal(w)) return;

    struct Window* parent = window_parent(w);
    if (parent != NULL && window_focused() == parent) {
        seat_focus(w);
        window_raise(w);
    }
}

static void handle_new_dialog(struct wl_listener* l, void* data) {
    (void)l;

    struct wlr_xdg_dialog_v1* d = data;
    struct Window* w = window_from_xdg_toplevel(d->xdg_toplevel);

    if (w == NULL || w->closed || w->xdg_dialog != NULL) return;

    w->xdg_dialog = d;
    w->dialog_set_modal.notify = dialog_handle_set_modal;
    wl_signal_add(&d->events.set_modal, &w->dialog_set_modal);
    w->dialog_destroy.notify = dialog_handle_destroy;
    wl_signal_add(&d->events.destroy, &w->dialog_destroy);
}

void window_dialog_init(struct wl_display* display) {
    if (dialog_initialized) return;

    struct wlr_xdg_wm_dialog_v1* mgr = wlr_xdg_wm_dialog_v1_create(display, 1);
    if (mgr == NULL) {
        log_warn("xdg-dialog unavailable");
        return;
    }

    security_sandbox_add(mgr->global);

    new_dialog_listener.notify = handle_new_dialog;
    wl_signal_add(&mgr->events.new_dialog, &new_dialog_listener);
    dialog_initialized = true;
}

void window_dialog_finish(void) {
    if (!dialog_initialized) return;
    wl_list_remove(&new_dialog_listener.link);
    dialog_initialized = false;
}

void window_resync_clip(struct Window* window) {
    if (window == NULL || window->closed || window->scene_tree == NULL) return;

#ifdef XWAYLAND
    if (window->is_xwayland) {
        window_clear_clip(window);
        return;
    }
#endif

    if (window->anim.running && window->anim.type == ANIM_MOVE) {
        window_set_clip(
            window, window->anim.current.width, window->anim.current.height
        );
    } else if (window->width == window->anim.to.width
               && window->height == window->anim.to.height) {
        window_clear_clip(window);
    }
}

void window_save_geometry(struct Window* w) {
    if (w == NULL || w->closed || w->fullscreen || w->space_hidden) return;
    if (layouts_is_tiled(wm.layout)) return;

    int32_t x = 0, y = 0, ww = 0, hh = 0;
    if (!window_logical_box(w, &x, &y, &ww, &hh)) return;

    w->snap_x = x;
    w->snap_y = y;
    w->snap_w = ww;
    w->snap_h = hh;
    w->snap_valid = true;
}

void window_restore_geometry(struct Window* w) {
    if (w == NULL || !w->snap_valid) return;
    w->snap_valid = false;

    if (w->closed || w->space_hidden) return;
    if (layouts_is_tiled(wm.layout) || window_is_transient(w)) return;

    w->has_target = false;
    w->anim.running = false;
    window_apply_target(w, w->snap_x, w->snap_y, w->snap_w, w->snap_h);
}

void window_apply_target(
    struct Window* w, int32_t nx, int32_t ny, int32_t nw, int32_t nh
) {
    if (w->space_hidden) return;
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;

    const bool tile = window_is_tile(w);
    const int32_t bw = window_border_width(w);
    struct Window* parent = window_parent(w);
    bool transient = (parent != NULL) && !w->fullscreen;

    if (!w->fullscreen) {
        if (!layouts_is_tiled(wm.layout) || transient) {
            int32_t cw = nw - 2 * bw;
            int32_t ch = nh - 2 * bw;
            window_clamp_to_size_hints(w, &cw, &ch);
            nw = cw + 2 * bw;
            nh = ch + 2 * bw;
        }
    }

    if (transient) {
        int32_t px = parent->has_target ? parent->target_box.x : parent->x;
        int32_t py = parent->has_target ? parent->target_box.y : parent->y;
        int32_t pw = parent->has_target
                       ? parent->target_box.width
                       : (parent->width > 0 ? parent->width : 1);

        int32_t ph = parent->has_target
                       ? parent->target_box.height
                       : (parent->height > 0 ? parent->height : 1);

        nx = px + (pw - nw) / 2;
        ny = py + (ph - nh) / 2;
    }

    if (!w->fullscreen) window_clamp_to_usable(w, &nx, &ny, &nw, &nh);

    // Consume the reveal flag unconditionally.
    const int32_t reveal_dir = w->reveal_dir;
    w->reveal_dir = 0;

    const struct AnimationBox target = animation_box(nx, ny, nw, nh);
    if (w->has_target && animation_box_eq(&w->target_box, &target)) return;

    const bool first = !w->has_target;
    w->target_box = target;
    w->has_target = true;

    const bool snap =
        !wm.animations.enabled || wm.resizing || w->skip_next_anim;

    const bool arriving = first && reveal_dir == 0 && !w->pos_valid;

    if (snap || arriving) {
        w->skip_next_anim = false;
        w->anim.running = false;
        w->anim.from = target;
        w->anim.to = target;
        w->anim.current = target;
        window_set_position(w, nx, ny);
        window_set_size(w, nw, nh);
        window_clear_clip(w);

        if (!snap) zoom_open(w);
        return;
    }

    struct AnimationBox from;
    enum AnimationType type = ANIM_MOVE;
    int32_t duration = wm.animations.duration_move;

    if (first && reveal_dir != 0) {
        // Horizontal space slide across the whole output.
        const struct Output* out = w->output;
        if (out == NULL) out = output_primary();

        const int32_t offset =
            (out != NULL && out->width > 0) ? out->width : nw;

        from = target;
        from.x += reveal_dir * offset;
        type = ANIM_SPACE;
        duration = wm.animations.duration_space;
    } else {
        if (w->anim.running || (tile && !first)) {
            from = w->anim.current;
        } else if (w->pos_valid && w->width > 0 && w->height > 0) {
            // If a shrink-hold is active, the surface is still at the old size.
            const bool held =
                w->width != w->anim.to.width || w->height != w->anim.to.height;

            from = animation_box(
                w->x, w->y, held ? w->anim.to.width : w->width,
                held ? w->anim.to.height : w->height
            );

#ifdef XWAYLAND
        } else if (w->is_xwayland && w->xwayland_surface
                   && w->xwayland_surface->width > 0) {
            from = animation_box(
                w->x, w->y, w->xwayland_surface->width + 2 * bw,
                w->xwayland_surface->height + 2 * bw
            );
#endif
        } else if (w->pos_valid && w->prop_valid) {
            from = animation_box(w->x, w->y, w->prop_w, w->prop_h);
        } else {
            from = target;
        }

        // Close-fill
        if (!tile
            && ((w->width > 0 && w->width != from.width)
                || (w->height > 0 && w->height != from.height))) {
            from.width = target.width;
            from.height = target.height;
        }
    }

    animation_start(&w->anim, type, &from, &target, duration);
    if (tile && type == ANIM_MOVE) wm.anim_resync = true;

    window_set_position(w, w->anim.current.x, w->anim.current.y);

    if (w->anim.running && type == ANIM_MOVE) {
        const int32_t anim_w =
            from.width > target.width ? from.width : target.width;

        const int32_t anim_h =
            from.height > target.height ? from.height : target.height;

        window_set_size(w, anim_w, anim_h);
        window_set_clip(w, w->anim.current.width, w->anim.current.height);
    } else {
        window_set_size(w, target.width, target.height);
        window_clear_clip(w);
    }
}

static void window_apply_border_mix(struct Window* w) {
    border_set_color(&w->border, w->border_fade.cur);
    border_set_color(&w->border_tab, w->border_fade.cur);
}

void window_refresh_border_colors(void) {
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (!w->closed) window_apply_border_mix(w);
    }
}

bool window_is_tile(const struct Window* w) {
    return layouts_is_tiled(wm.layout) && !w->fullscreen
        && w->decoration == NULL;
}

static void window_border_fade_to(struct Window* w, bool active) {
    struct BorderFade* f = &w->border_fade;
    if (f->active == active) return;

    f->active = active;
    f->to = active ? 1.0f : 0.0f;

    const int64_t dur =
        (int64_t)((float)wm.animations.duration_window * fabsf(f->to - f->cur));

    if (!wm.animations.enabled || dur <= 0 || !w->mapped) {
        f->cur = f->to;
        f->fading = false;
        window_apply_border_mix(w);
        return;
    }

    f->from = f->cur;
    f->start_ms = animation_now_ms();
    f->dur_ms = dur;
    f->fading = true;

    wm_schedule_frames();
}

void window_border_fade_step(struct Window* w, int64_t now) {
    struct BorderFade* f = &w->border_fade;
    if (!f->fading) return;

    const int64_t elapsed = now > f->start_ms ? now - f->start_ms : 0;
    if (elapsed >= f->dur_ms) {
        f->cur = f->to;
        f->fading = false;
    } else {
        const float u = 1.0f - (float)elapsed / (float)f->dur_ms;
        f->cur = f->from + (f->to - f->from) * (1.0f - u * u * u);
    }

    window_apply_border_mix(w);
}

bool window_border_fading(const struct Window* w) {
    return w->border_fade.fading;
}

void window_set_activated(struct Window* window, bool activated) {
#ifdef XWAYLAND
    if (window->is_xwayland) {
        wlr_xwayland_surface_activate(window->xwayland_surface, activated);
    } else
#endif
    {
        if (window->xdg_toplevel->base->initialized) {
            wlr_xdg_toplevel_set_activated(window->xdg_toplevel, activated);
        }
    }

    window_border_fade_to(window, activated);

    if (window->wlr_handle != NULL) {
        wlr_foreign_toplevel_handle_v1_set_activated(
            window->wlr_handle, activated
        );
    }
}

void window_set_maximized(struct Window* window, bool maximized) {
    if (window == NULL || window->closed) return;
    if (window->fullscreen) return;
    if (window->maximized == maximized) return;

    if (maximized) {
        window->max_saved_valid = window_logical_box(
            window, &window->max_saved_x, &window->max_saved_y,
            &window->max_saved_w, &window->max_saved_h
        );
    }

    window->maximized = maximized;

    if (maximized) {
        struct wlr_box ua;
        if (window_usable_area(window, &ua)) {
            window_apply_target(window, ua.x, ua.y, ua.width, ua.height);
        }
    } else if (window->max_saved_valid) {
        window_apply_target(
            window, window->max_saved_x, window->max_saved_y,
            window->max_saved_w, window->max_saved_h
        );

        window->max_saved_valid = false;
    }

    if (window->wlr_handle != NULL) {
        wlr_foreign_toplevel_handle_v1_set_maximized(
            window->wlr_handle, maximized
        );
    }

    if (window->xdg_toplevel && window->xdg_toplevel->base->initialized) {
        wlr_xdg_toplevel_set_maximized(window->xdg_toplevel, maximized);
    }
#ifdef XWAYLAND
    if (window->is_xwayland && window->xwayland_surface) {
        wlr_xwayland_surface_set_maximized(
            window->xwayland_surface, maximized, maximized
        );
    }
#endif

    wm_mark_layout_dirty();
}
static bool window_request_maximize(struct Window* w, bool maximized) {
    if (w == NULL || w->closed || w->space_hidden
        || layouts_is_tiled(wm.layout)) {
        return false;
    }

    window_set_maximized(w, maximized);
    return true;
}

void window_toggle_maximized(struct Window* window) {
    if (window == NULL) return;
    window_request_maximize(window, !window->maximized);
}

void window_set_fullscreen(struct Window* window, bool fullscreen) {
    if (window->closed || window->fullscreen == fullscreen) return;

#ifdef XWAYLAND
    if (!window->is_xwayland && !window->xdg_toplevel->base->initialized)
        return;
#else
    if (!window->xdg_toplevel->base->initialized) return;
#endif

    if (fullscreen) {
        window->fs_x = window->x;
        window->fs_y = window->y;
        window->fs_w = window->width;
        window->fs_h = window->height;
    }

    window->fullscreen = fullscreen;

    if (window->wlr_handle != NULL) {
        wlr_foreign_toplevel_handle_v1_set_fullscreen(
            window->wlr_handle, fullscreen
        );
    }

#ifdef XWAYLAND
    if (window->is_xwayland) {
        wlr_xwayland_surface_set_fullscreen(
            window->xwayland_surface, fullscreen
        );
    } else
#endif
    {
        wlr_xdg_toplevel_set_fullscreen(window->xdg_toplevel, fullscreen);
    }

    window_update_corners(window);
    window_update_border(window);
    deco_update_for_layout(window);

    window->has_target = false;
    window_reparent(window, !layouts_is_tiled(wm.layout));

    struct Window* child = NULL;
    wl_list_for_each(child, &wm.windows, link) {
        if (child->closed || !child->mapped || child == window) continue;
        if (window_parent(child) != window) continue;
        window_reparent(child, !layouts_is_tiled(wm.layout));
    }

    if (!fullscreen && !layouts_is_tiled(wm.layout)) { // floating
        window_apply_target(                           // restore from saved
            window, window->fs_x, window->fs_y, window->fs_w, window->fs_h
        );
    }

    if (fullscreen) {
        struct Output* o = window->output;
        if (o == NULL) o = output_primary();
        if (o != NULL) {
            window_apply_target(
                window, o->pos_x, o->pos_y, o->width, o->height
            );
        }

        window_raise(window);
    }

    idle_update_inhibit();
    wm_mark_layout_dirty();
}

void window_activate(struct Window* window) {
    if (window == NULL || window->closed || !window->mapped) return;
    if (server.locked) return;

    if (window->minimized) {
        wm_restore_window(window);
        return;
    }

    if (window->space_hidden) {
        struct Output* out = window->output ? window->output : output_focused();
        if (out != NULL) wm_switch_space_on(out, window->space);
    }

    seat_focus(window);
    window_raise(window);
}

static void wlr_handle_request_activate(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, wlr_request_activate);
    window_activate(window);
}

static void wlr_handle_request_close(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, wlr_request_close);
    window_close(window);
}

static void wlr_handle_create(struct Window* window) {
    if (window->wlr_handle != NULL || server.foreign_toplevel_manager == NULL)
        return;

    window->wlr_handle =
        wlr_foreign_toplevel_handle_v1_create(server.foreign_toplevel_manager);

    if (window->wlr_handle == NULL) return;

    wlr_foreign_toplevel_handle_v1_set_title(
        window->wlr_handle, window_title(window)
    );

    wlr_foreign_toplevel_handle_v1_set_app_id(
        window->wlr_handle, window_app_id(window)
    );

    wlr_foreign_toplevel_handle_v1_set_fullscreen(
        window->wlr_handle, window->fullscreen
    );

    wlr_foreign_toplevel_handle_v1_set_maximized(
        window->wlr_handle, window->maximized
    );

    struct Output* o = window->output;
    if (o != NULL && o->wlr_output != NULL) {
        wlr_foreign_toplevel_handle_v1_output_enter(
            window->wlr_handle, o->wlr_output
        );
    }

    window->wlr_request_activate.notify = wlr_handle_request_activate;
    wl_signal_add(
        &window->wlr_handle->events.request_activate,
        &window->wlr_request_activate
    );

    window->wlr_request_close.notify = wlr_handle_request_close;
    wl_signal_add(
        &window->wlr_handle->events.request_close, &window->wlr_request_close
    );

    struct wlr_surface* surf = window_wlr_surface(window);
    bool is_focused = surf != NULL && server.seat != NULL
                   && server.seat->keyboard_state.focused_surface == surf;

    wlr_foreign_toplevel_handle_v1_set_activated(
        window->wlr_handle, is_focused
    );
}

static void wlr_handle_destroy(struct Window* window) {
    if (window->wlr_handle == NULL) return;

    struct wlr_foreign_toplevel_handle_v1* handle = window->wlr_handle;

    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || w->wlr_handle == NULL) continue;
        if (w->last_foreign_parent != handle) continue;

        w->last_foreign_parent = NULL;
        wlr_foreign_toplevel_handle_v1_set_parent(w->wlr_handle, NULL);
    }

    window->last_foreign_parent = NULL;
    window->wlr_handle = NULL;

    wl_list_remove(&window->wlr_request_activate.link);
    wl_list_remove(&window->wlr_request_close.link);
    wlr_foreign_toplevel_handle_v1_destroy(handle);
}

static void foreign_handle_create(struct Window* window) {
    if (window->foreign_handle != NULL || server.foreign_toplevel_list == NULL)
        return;

    const struct wlr_ext_foreign_toplevel_handle_v1_state state = {
        .title = window_title(window),
        .app_id = window_app_id(window),
    };

    window->foreign_handle = wlr_ext_foreign_toplevel_handle_v1_create(
        server.foreign_toplevel_list, &state
    );
}

static void foreign_handle_destroy(struct Window* window) {
    if (window->foreign_handle == NULL) return;
    wlr_ext_foreign_toplevel_handle_v1_destroy(window->foreign_handle);
    window->foreign_handle = NULL;
}

static void foreign_handle_update(struct Window* window) {
    if (window->foreign_handle == NULL) return;

    const struct wlr_ext_foreign_toplevel_handle_v1_state state = {
        .title = window_title(window),
        .app_id = window_app_id(window),
    };

    wlr_ext_foreign_toplevel_handle_v1_update_state(
        window->foreign_handle, &state
    );
}

static void capture_source_handle_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* w = wl_container_of(l, w, capture_source_destroy);
    wl_list_remove(&w->capture_source_destroy.link);
    w->capture_source = NULL;
}

static void window_capture_release(struct Window* w) {
    if (w->capture_scene == NULL) return;

    wlr_scene_node_destroy(&w->capture_scene->tree.node);
    w->capture_scene = NULL;

    if (w->capture_source != NULL) {
        wl_list_remove(&w->capture_source_destroy.link);
        w->capture_source = NULL;
    }
}

struct wlr_ext_image_capture_source_v1* window_capture_source(struct Window* w
) {
    if (w == NULL || w->closed || !w->mapped) return NULL;
    if (w->capture_source != NULL) return w->capture_source;

    struct wlr_scene* scene = wlr_scene_create();
    if (scene == NULL) return NULL;

    struct wlr_scene_tree* tree = NULL;
#ifdef XWAYLAND
    if (w->is_xwayland) {
        struct wlr_surface* surface = window_wlr_surface(w);
        if (surface != NULL) {
            tree = wlr_scene_subsurface_tree_create(&scene->tree, surface);
        }
    } else
#endif
    {
        tree =
            wlr_scene_xdg_surface_create(&scene->tree, w->xdg_toplevel->base);
    }

    struct wlr_ext_image_capture_source_v1* src = NULL;
    if (tree != NULL) {
        src = wlr_ext_image_capture_source_v1_create_with_scene_node(
            &tree->node, server.event_loop, server.allocator, server.renderer
        );
    }

    if (src == NULL) {
        wlr_scene_node_destroy(&scene->tree.node);
        return NULL;
    }

    w->capture_scene = scene;
    w->capture_source = src;
    w->capture_source_destroy.notify = capture_source_handle_destroy;
    wl_signal_add(&src->events.destroy, &w->capture_source_destroy);

    return src; // cached per window, released on unmap
}

static void window_apply_rules(struct Window* window) {
    if (window == NULL || window->closed || window->rules_applied) return;
    window->rules_applied = true;

    struct WindowRuleActions act;
    if (!rules_window_match(window_app_id(window), window_title(window), &act))
        return;

    // Transients live in their parent's space (only blur and other
    // non-positional rules make sense).
    if (act.has_space && !window_is_transient(window)) {
        wm_assign_new_window_space(window, act.space);
    }

    if (act.has_blur) window->blur_enabled = act.blur;

    if (act.has_border) {
        window->border_disabled = !act.border;
        window->border_rule_set = true;
    }
}

static void window_sync_foreign_parent(struct Window* window) {
    if (window == NULL || window->closed) return;
    if (window->wlr_handle == NULL) return;

    struct wlr_foreign_toplevel_handle_v1* parent_handle = NULL;

#ifdef XWAYLAND
    if (window->is_xwayland) {
        struct wlr_xwayland_surface* parent_xw =
            window->xwayland_surface != NULL ? window->xwayland_surface->parent
                                             : NULL;

        if (parent_xw != NULL && parent_xw->data != NULL) {
            struct wlr_scene_tree* tree = parent_xw->data;
            struct Window* pw = window_from_scene_node(&tree->node);

            if (pw != NULL && !pw->closed && pw->wlr_handle != NULL) {
                parent_handle = pw->wlr_handle;
            }
        }
    } else
#endif
    {
        if (window->xdg_toplevel == NULL) return;

        struct wlr_xdg_toplevel* parent = window->xdg_toplevel->parent;
        if (parent != NULL) {
            struct Window* pw = window_from_xdg_toplevel(parent);
            if (pw != NULL && !pw->closed && pw->wlr_handle != NULL) {
                parent_handle = pw->wlr_handle;
            }
        }
    }

    if (window->last_foreign_parent == parent_handle) return;

    window->last_foreign_parent = parent_handle;
    wlr_foreign_toplevel_handle_v1_set_parent(
        window->wlr_handle, parent_handle
    );
}

static void window_eval_space_border(struct Window* w) {
    if (w == NULL || w->closed || w->border_rule_set) return;

    bool on = false;
    w->border_disabled = rules_space_border(w->space, &on) ? !on : false;
}

static void window_border_toggle_one(struct Window* w) {
    if (w->closed) return;

    window_eval_space_border(w);

    const int32_t bw = window_border_width(w);
    wlr_scene_node_set_position(&w->scene_tree->node, bw, bw);
    if (w->popup_tree != NULL && w->pos_valid)
        wlr_scene_node_set_position(&w->popup_tree->node, w->x + bw, w->y + bw);

    const bool want_border = !w->fullscreen && bw > 0;
    const bool want_tab =
        want_border && w->decoration != NULL && w->decoration->tree != NULL;

    if (want_border && w->border.rect == NULL) {
        border_create(&w->border, w->frame_tree);
        if (w->border.rect != NULL) {
            border_set_color(&w->border, w->border_fade.cur);
            window_update_border(w);
            if (w->decoration != NULL && w->decoration->shadow != NULL) {
                wlr_scene_node_place_above(
                    &w->border.rect->node, &w->decoration->shadow->node
                );
            }
        }
    } else if (!want_border && w->border.rect != NULL) {
        border_destroy(&w->border);
    }

    if (want_tab && w->border_tab.rect == NULL) {
        border_create(&w->border_tab, w->decoration->tree);
        border_set_color(&w->border_tab, w->border_fade.cur);
        deco_update_position(w);
    } else if (!want_tab && w->border_tab.rect != NULL) {
        border_destroy(&w->border_tab);
    }

    if (w->border.rect != NULL) window_update_border(w);

    deco_update_position(w);
}

static void window_do_map(struct Window* window) {
    if (window->mapped) return;
    window->mapped = true;

    if (window->output == NULL) window->output = output_primary();
    if (window->output != NULL && window->space == WINDOW_SPACE_UNSET) {
        window->space = window->output->current_space;
    }

    window_apply_rules(window);

    // Transients live on their parent's output and space.
    struct Window* parent = window_parent(window);
    if (parent != NULL) {
        if (parent->output != NULL) window->output = parent->output;
        window->space = parent->space;
        window->space_hidden = parent->space_hidden;
    }

    // Stale cases
    if (window->output != NULL && !window->space_hidden
        && window->space != window->output->current_space) {
        window->space = window->output->current_space;
    }

    window_eval_space_border(window);
    wlr_handle_create(window);
    window_sync_foreign_parent(window);
    foreign_handle_create(window);
    wm_mark_layout_dirty();

    wlr_scene_node_set_enabled(&window->frame_tree->node, true);
    if (window->popup_tree)
        wlr_scene_node_set_enabled(&window->popup_tree->node, true);

    window_update_corners(window);
    window_set_tiled(window, layouts_is_tiled(wm.layout) && parent == NULL);
    window_reparent(window, !layouts_is_tiled(wm.layout));
    deco_update_for_layout(window);
    window_border_toggle_one(window);

    if (window->space_hidden) {
        wl_list_remove(&window->focus_link);
        wl_list_insert(&wm.focus_stack, &window->focus_link);
    } else if (!server.overview_active) {
        seat_focus(window);
        window_raise(window);
    }

    controller_notify_window_opened(window);
    idle_update_inhibit();
}

static void window_do_unmap(struct Window* window) {
    if (!window->mapped) return;

    const bool shown = !window->minimized && !window->space_hidden;
    window->mapped = false;

    overview_window_destroy(window);

    if (window->minimized) {
        window->minimized = false;
        wl_list_remove(&window->minimized_link);
        wl_list_init(&window->minimized_link);

        struct Output* out = window->output;
        if (out == NULL) out = output_focused();
        window->space_hidden =
            (out != NULL && window->space != out->current_space);
    }

    struct wlr_surface* surface = window_wlr_surface(window);
    bool had_focus = surface != NULL && server.seat != NULL
                  && server.seat->keyboard_state.focused_surface == surface;

    wlr_handle_destroy(window);
    foreign_handle_destroy(window);
    window_capture_release(window);
    zoom_close(window, shown);

    wlr_scene_node_set_enabled(&window->frame_tree->node, false);
    if (window->popup_tree)
        wlr_scene_node_set_enabled(&window->popup_tree->node, false);

    deco_set_visible(window, false);

    if (window->focus_link.next != NULL
        && window->focus_link.next != &window->focus_link) {
        wl_list_remove(&window->focus_link);
    }

    wl_list_init(&window->focus_link);
    controller_notify_window_closed(window);

    if (had_focus) {
        struct Window* p = window_parent(window);
        bool ok = p != NULL && p->mapped && !p->minimized && !p->space_hidden;
        seat_focus(ok ? p : NULL);
    }

    wm_mark_layout_dirty();
    idle_update_inhibit();
}

static void window_handle_map(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, map);
    window_do_map(window);
}

static void window_handle_unmap(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, unmap);
    window_do_unmap(window);
}

static void window_apply_pending_icon(struct Window* window) {
    if (window->pending_icon == NULL && !window->pending_icon_cleared) return;

    bool changed = window->icon != NULL || window->pending_icon != NULL;

    icon_free(window->icon);
    free(window->icon);

    window->icon = window->pending_icon;
    window->pending_icon = NULL;
    window->pending_icon_cleared = false;

    if (changed) controller_notify_window_meta(window);
}

static void window_handle_commit(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, commit);
    struct wlr_xdg_surface* surf = window->xdg_toplevel->base;

    if (!window->initial_configure_sent) {
        window->initial_configure_sent = true;

        int32_t min_w = 0, min_h = 0, max_w = 0, max_h = 0;
        window_get_size_hints(window, &min_w, &min_h, &max_w, &max_h);
        if (min_w > 0 && min_h > 0)
            wlr_xdg_toplevel_set_size(window->xdg_toplevel, min_w, min_h);
        else
            wlr_xdg_toplevel_set_size(window->xdg_toplevel, 0, 0);
        return;
    }

    if (!surf->initialized) return;

    int32_t cw = surf->geometry.width;
    int32_t ch = surf->geometry.height;

    const int32_t MAX_DIM = 16384;
    if (cw > MAX_DIM) cw = MAX_DIM;
    if (ch > MAX_DIM) ch = MAX_DIM;

    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;

    if (cw > 0 && ch > 0) {
        const int32_t bw = window_border_width(window);
        const int32_t ow = cw + 2 * bw;
        const int32_t oh = ch + 2 * bw;

        bool resized = window->width != ow || window->height != oh;
        window->width = ow;
        window->height = oh;

        // Release a pinned shrink-hold clip only once the client has committed
        // the animation's target size.
        if (window_is_tile(window)
            || (!window->anim.running && ow == window->anim.to.width
                && oh == window->anim.to.height)) {
            window_clear_clip(window);
        }

        if (resized) {
            deco_update_position(window);
            window_update_border(window);
        }
    }

    window_apply_pending_icon(window);
    if (!window->mapped && surf->surface->mapped) window_do_map(window);

    window_sync_foreign_parent(window);
    if (surf->surface->mapped) window_update_corners(window);

    if (!wl_list_empty(&surf->surface->current.frame_callback_list)) {
        struct Output* out = window->output;
        if (out == NULL) out = output_primary();
        if (out != NULL && out->wlr_output != NULL)
            wlr_output_schedule_frame(out->wlr_output);
    }
}

static void window_handle_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, destroy);
    window_destroy(window);
}

static void window_handle_request_move(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, request_move);
    if (!layouts_is_tiled(wm.layout)) {
        cursor_begin_interactive(window, SEAT_OP_MOVE, 0);
    }
}

static void window_handle_request_resize(struct wl_listener* l, void* data) {
    struct wlr_xdg_toplevel_resize_event* ev = data;
    struct Window* window = wl_container_of(l, window, request_resize);

    if (!layouts_is_tiled(wm.layout)) {
        cursor_begin_interactive(window, SEAT_OP_RESIZE, ev->edges);
    }
}

static void window_handle_request_maximize(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, request_maximize);
    struct wlr_xdg_surface* surf = window->xdg_toplevel->base;
    if (!surf->initialized) return;

    window_request_maximize(window, window->xdg_toplevel->requested.maximized);
    wlr_xdg_surface_schedule_configure(surf); // protocol requires an ack
}

static void window_handle_request_minimize(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, request_minimize);
    wm_minimize_window(window);
}

static void
window_handle_request_fullscreen(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, request_fullscreen);
    if (!window->xdg_toplevel->base->initialized) return;
    window_set_fullscreen(window, window->xdg_toplevel->requested.fullscreen);
}

static void window_handle_set_title(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, set_title);
    const char* new_title =
        window->xdg_toplevel->title ? window->xdg_toplevel->title : "";

    const char* old_title = window->title ? window->title : "";
    if (strcmp(new_title, old_title) == 0) return;

    char* title_copy = strdup(new_title);
    if (title_copy == NULL) {
        log_err("unable to cache window title: OOM");
        return;
    }

    free(window->title);
    window->title = title_copy;

    if (window->wlr_handle)
        wlr_foreign_toplevel_handle_v1_set_title(window->wlr_handle, new_title);

    deco_update_title(window);
    foreign_handle_update(window);
    controller_notify_window_meta(window);
}

static void window_handle_set_app_id(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, set_app_id);
    const char* new_id =
        window->xdg_toplevel->app_id ? window->xdg_toplevel->app_id : "";

    const char* old_id = window->app_id ? window->app_id : "";
    if (strcmp(new_id, old_id) == 0) return;

    char* app_id_copy = strdup(new_id);
    if (app_id_copy == NULL) {
        log_err("unable to cache window app_id: OOM");
        return;
    }

    free(window->app_id);
    window->app_id = app_id_copy;

    if (window->wlr_handle)
        wlr_foreign_toplevel_handle_v1_set_app_id(window->wlr_handle, new_id);

    foreign_handle_update(window);
    controller_notify_window_meta(window);
}

struct Window* window_from_id(uint64_t id) {
    if (id == 0) return NULL;
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) {
        if (w->id == id && !w->closed) return w;
    }

    return NULL;
}

struct Window* window_from_scene_node(const struct wlr_scene_node* node) {
    struct NodeTag* tag = node_tag_find(node);
    if (tag == NULL || tag->type != NODE_WINDOW) return NULL;

    struct Window* w = wl_container_of(tag, w, node_tag);
    return w;
}

static void window_handle_set_parent(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, set_parent);
    if (window->closed) return;

    window_sync_foreign_parent(window);
    if (!window->mapped) return;

    struct Window* parent = window_parent(window);
    if (parent != NULL) {
        if (parent->output != NULL) window->output = parent->output;
        window->space = parent->space;
        window->space_hidden = parent->space_hidden;
    }

    window->has_target = false;
    window_reparent(window, !layouts_is_tiled(wm.layout));
    window_set_tiled(window, layouts_is_tiled(wm.layout) && parent == NULL);

    deco_update_for_layout(window);
    window_border_toggle_one(window);
    wm_mark_layout_dirty();
}

void window_refresh_border(struct Window* w) {
    if (w == NULL || w->closed || !w->mapped || w->space_hidden) return;

    const int32_t old_bw = window_border_width(w);
    window_border_toggle_one(w);

    const int32_t new_bw = window_border_width(w);
    if (old_bw == new_bw) return;

    w->prop_valid = false;
    w->has_target = false;
    window_apply_target(w, w->x, w->y, w->width, w->height);
}

void window_refresh_borders(void) {
    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) window_border_toggle_one(w);

    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || !w->mapped || w->space_hidden) continue;
        w->prop_valid = false;
        w->has_target = false;
        window_apply_target(w, w->x, w->y, w->width, w->height);
    }

    wm_mark_layout_dirty();
}

void window_set_borders_enabled(bool enabled) {
    const uint8_t target = enabled ? CFG_BORDER_WINDOW_WIDTH : 0;
    if (border_width() == target) return;

    border_set_width(target);

    struct Window* w = NULL;
    wl_list_for_each(w, &wm.windows, link) window_border_toggle_one(w);

    wl_list_for_each(w, &wm.windows, link) {
        if (w->closed || !w->mapped || w->space_hidden) continue;
        w->prop_valid = false;
        w->has_target = false;
        window_apply_target(w, w->x, w->y, w->width, w->height);
    }

    wm_mark_layout_dirty();
}

void window_icon_set_pending(struct Window* w, struct Icon* icon) {
    if (w == NULL || w->closed) {
        icon_free(icon);
        free(icon);
        return;
    }

    icon_free(w->pending_icon);
    free(w->pending_icon);

    w->pending_icon = icon;
    w->pending_icon_cleared = (icon == NULL);
}

void window_create(struct wlr_xdg_toplevel* xdg_toplevel) {
    struct Window* window = calloc(1, sizeof(*window));
    if (window == NULL) return;

    window->last_tl = -1;
    window->last_tr = -1;
    window->last_bl = -1;
    window->last_br = -1;
    window->size_per = 1.0f;
    window->maximized = false;
    window->id = ++wm.next_window_id;
    window->node_tag.type = NODE_WINDOW;
    window->xdg_toplevel = xdg_toplevel;
    window->output = output_focused();
    window->set_parent.notify = window_handle_set_parent;
    window->space =
        window->output ? window->output->current_space : WINDOW_SPACE_UNSET;

    struct wlr_scene_tree* parent = layer_for_layout(wm.layout);
    const int32_t bw = border_width();

    window->frame_tree = wlr_scene_tree_create(parent);
    if (window->frame_tree == NULL) {
        free(window);
        return;
    }

    window->frame_tree->node.data = &window->node_tag;

    window->scene_tree =
        wlr_scene_xdg_surface_create(window->frame_tree, xdg_toplevel->base);
    if (window->scene_tree == NULL) {
        wlr_scene_node_destroy(&window->frame_tree->node);
        free(window);
        return;
    }

    wlr_scene_node_set_position(&window->scene_tree->node, bw, bw);
    xdg_toplevel->base->data = window->scene_tree;
    window->scene_tree->node.data = &window->node_tag;

    window->popup_tree = wlr_scene_tree_create(server.popup_tree);
    if (window->popup_tree == NULL) {
        xdg_toplevel->base->data = NULL;
        wlr_scene_node_destroy(&window->frame_tree->node);
        free(window);
        return;
    }

    window->popup_tree->node.data = &window->node_tag;

    border_create(&window->border, window->frame_tree);

    window_update_corners(window);
    wlr_scene_node_set_enabled(&window->frame_tree->node, false);
    wlr_scene_node_set_enabled(&window->popup_tree->node, false);

    window->title = strdup(xdg_toplevel->title ? xdg_toplevel->title : "");
    window->app_id = strdup(xdg_toplevel->app_id ? xdg_toplevel->app_id : "");

    if (window->title == NULL || window->app_id == NULL) {
        xdg_toplevel->base->data = NULL;
        wlr_scene_node_destroy(&window->frame_tree->node);
        wlr_scene_node_destroy(&window->popup_tree->node);
        free(window->title);
        free(window->app_id);
        free(window);
        return;
    }

    window->map.notify = window_handle_map;
    wl_signal_add(&xdg_toplevel->base->surface->events.map, &window->map);

    window->unmap.notify = window_handle_unmap;
    wl_signal_add(&xdg_toplevel->base->surface->events.unmap, &window->unmap);

    window->commit.notify = window_handle_commit;
    wl_signal_add(&xdg_toplevel->base->surface->events.commit, &window->commit);

    window->destroy.notify = window_handle_destroy;
    wl_signal_add(&xdg_toplevel->events.destroy, &window->destroy);

    window->request_move.notify = window_handle_request_move;
    wl_signal_add(&xdg_toplevel->events.request_move, &window->request_move);

    window->request_resize.notify = window_handle_request_resize;
    wl_signal_add(
        &xdg_toplevel->events.request_resize, &window->request_resize
    );

    window->request_maximize.notify = window_handle_request_maximize;
    wl_signal_add(
        &xdg_toplevel->events.request_maximize, &window->request_maximize
    );

    window->request_fullscreen.notify = window_handle_request_fullscreen;
    wl_signal_add(
        &xdg_toplevel->events.request_fullscreen, &window->request_fullscreen
    );

    window->request_minimize.notify = window_handle_request_minimize;
    wl_signal_add(
        &xdg_toplevel->events.request_minimize, &window->request_minimize
    );

    window->set_title.notify = window_handle_set_title;
    wl_signal_add(&xdg_toplevel->events.set_title, &window->set_title);

    window->set_app_id.notify = window_handle_set_app_id;
    wl_signal_add(&xdg_toplevel->events.set_app_id, &window->set_app_id);
    wl_signal_add(&xdg_toplevel->events.set_parent, &window->set_parent);

    wl_list_init(&window->focus_link);
    wl_list_init(&window->minimized_link);
    wl_list_insert(wm.windows.prev, &window->link);
}

void window_destroy(struct Window* window) {
    if (wm.overview_focused == window) wm.overview_focused = NULL;
    if (window->closed) return;

    window->closed = true;

    dialog_detach(window);

    if (window->mapped) window_do_unmap(window);
#ifdef XWAYLAND
    if (window->xwayland_surface != NULL) window->xwayland_surface->data = NULL;
#endif

    struct Window* child = NULL;
    wl_list_for_each(child, &wm.windows, link) {
        if (child == window || child->closed || !child->mapped) continue;

        bool is_child = false;
#ifdef XWAYLAND
        if (child->is_xwayland) {
            is_child =
                child->xwayland_surface != NULL
                && child->xwayland_surface->parent != NULL
                && window->is_xwayland
                && child->xwayland_surface->parent == window->xwayland_surface;
        } else
#endif
        {
            is_child = child->xdg_toplevel != NULL
                    && child->xdg_toplevel->parent != NULL
                    && child->xdg_toplevel->parent == window->xdg_toplevel;
        }

        if (!is_child) continue;

        child->has_target = false;
        window_reparent(child, !layouts_is_tiled(wm.layout));
        window_set_tiled(child, layouts_is_tiled(wm.layout));
        deco_update_for_layout(child);
    }

    icon_free(window->icon);
    free(window->icon);

    icon_free(window->pending_icon);
    free(window->pending_icon);

    cursor_window_destroyed(window);
    seat_resize_mode_window_destroyed(window);

    if (window->focus_link.next != NULL
        && window->focus_link.next != &window->focus_link) {
        wl_list_remove(&window->focus_link);
    }

    wl_list_init(&window->focus_link);

#ifdef XWAYLAND
    if (window->is_xwayland) {
        xw_unbind(window);
        wl_list_remove(&window->xw_associate.link);
        wl_list_remove(&window->xw_dissociate.link);
        wl_list_remove(&window->xw_destroy.link);
        wl_list_remove(&window->xw_request_configure.link);
        wl_list_remove(&window->xw_request_move.link);
        wl_list_remove(&window->xw_request_resize.link);
        wl_list_remove(&window->xw_request_maximize.link);
        wl_list_remove(&window->xw_request_fullscreen.link);
        wl_list_remove(&window->xw_request_minimize.link);
        wl_list_remove(&window->xw_request_activate.link);
        wl_list_remove(&window->xw_request_close.link);
        wl_list_remove(&window->xw_set_title.link);
        wl_list_remove(&window->xw_set_parent.link);
        wl_list_remove(&window->xw_set_class.link);
    } else
#endif
    {
        wl_list_remove(&window->map.link);
        wl_list_remove(&window->unmap.link);
        wl_list_remove(&window->commit.link);
        wl_list_remove(&window->destroy.link);
        wl_list_remove(&window->request_move.link);
        wl_list_remove(&window->request_resize.link);
        wl_list_remove(&window->request_maximize.link);
        wl_list_remove(&window->request_fullscreen.link);
        wl_list_remove(&window->request_minimize.link);
        wl_list_remove(&window->set_title.link);
        wl_list_remove(&window->set_app_id.link);
        wl_list_remove(&window->set_parent.link);
    }

    window->border = (struct Border){0};
    window->border_tab = (struct Border){0};

    deco_destroy(window);

    if (window->frame_tree != NULL) {
        wlr_scene_node_destroy(&window->frame_tree->node);
        window->frame_tree = NULL;
        window->scene_tree = NULL;
    }

    if (window->popup_tree != NULL) {
        wlr_scene_node_destroy(&window->popup_tree->node);
        window->popup_tree = NULL;
    }

    wlr_handle_destroy(window);

    if (window->link.next == NULL || window->link.prev == NULL) {
        log_warn("window_destroy: window->link already unlinked");
    } else {
        wl_list_remove(&window->link);
        wl_list_init(&window->link);
    }

    wm_mark_layout_dirty();
    foreign_handle_destroy(window);
    idle_update_inhibit();

    free(window->title);
    free(window->app_id);
    free(window);
}

struct Window* window_focused(void) {
    struct Window* w = NULL;
    wl_list_for_each_reverse(w, &wm.focus_stack, focus_link) {
        if (w->closed || !w->mapped || w->space_hidden) continue;
        return w;
    }

    return NULL;
}

struct Window* window_at(
    double lx, double ly, struct wlr_surface** surface, double* sx, double* sy
) {
    double nx = lx, ny = ly;
    struct wlr_scene_node* node =
        wlr_scene_node_at(&server.scene->tree.node, nx, ny, &nx, &ny);

    if (node == NULL || node->type != WLR_SCENE_NODE_BUFFER) return NULL;

    struct wlr_scene_buffer* buf = wlr_scene_buffer_from_node(node);
    struct wlr_scene_surface* ssurf = wlr_scene_surface_try_from_buffer(buf);
    if (ssurf == NULL) return NULL;

    *surface = ssurf->surface;
    *sx = nx;
    *sy = ny;

    return window_from_scene_node(node);
}

void window_set_position(struct Window* window, int32_t x, int32_t y) {
    if (window->pos_valid && window->x == x && window->y == y) return;

    const int32_t bw = window_border_width(window);
    wlr_scene_node_set_position(&window->frame_tree->node, x, y);
    if (window->popup_tree != NULL) {
        wlr_scene_node_set_position(&window->popup_tree->node, x + bw, y + bw);
    }

    window->x = x;
    window->y = y;
    window->pos_valid = true;

    deco_update_position(window);

#ifdef XWAYLAND
    if (window->is_xwayland && window->xwayland_surface != NULL
        && window->width > 0 && window->height > 0) {
        wlr_xwayland_surface_configure(
            window->xwayland_surface, (int16_t)(x + bw), (int16_t)(y + bw),
            (uint16_t)(window->width - 2 * bw),
            (uint16_t)(window->height - 2 * bw)
        );
    }
#endif
}

void window_set_size(struct Window* window, int32_t w, int32_t h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (window->prop_valid && window->prop_w == w && window->prop_h == h)
        return;

    window->prop_w = w; // both outer
    window->prop_h = h;
    window->prop_valid = true;

    const int32_t bw = window_border_width(window);
    int32_t cw = w - 2 * bw;
    int32_t ch = h - 2 * bw;
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;

#ifdef XWAYLAND
    if (window->is_xwayland) {
        int32_t tx = (window->pos_valid
                          ? window->x
                          : (window->has_target ? window->target_box.x : 0))
                   + bw;
        int32_t ty = (window->pos_valid
                          ? window->y
                          : (window->has_target ? window->target_box.y : 0))
                   + bw;
        wlr_xwayland_surface_configure(
            window->xwayland_surface, (int16_t)tx, (int16_t)ty, (uint16_t)cw,
            (uint16_t)ch
        );
        window->width = w;
        window->height = h;
        deco_update_position(window);
        window_update_border(window);
        return;
    }
#endif

    struct wlr_xdg_surface* surf = window->xdg_toplevel->base;
    if (!surf->initialized) return;
    wlr_xdg_toplevel_set_size(window->xdg_toplevel, cw, ch);
    deco_update_position(window);
}

void window_set_tiled(struct Window* window, bool tiled) {
#ifdef XWAYLAND
    if (window->is_xwayland) {
        (void)tiled;
        return;
    }
#endif
    struct wlr_xdg_surface* surf = window->xdg_toplevel->base;
    if (!surf->initialized) return;

    if (tiled) {
        wlr_xdg_toplevel_set_tiled(
            window->xdg_toplevel,
            WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT
        );
    } else {
        wlr_xdg_toplevel_set_tiled(window->xdg_toplevel, WLR_EDGE_NONE);
    }
}

void window_set_clip(struct Window* window, int32_t w, int32_t h) {
    window->clip_w = w;
    window->clip_h = h;

    const int32_t bw = window_border_width(window);
    struct wlr_box clip = {.width = w - 2 * bw, .height = h - 2 * bw};
    if (clip.width < 1) clip.width = 1;
    if (clip.height < 1) clip.height = 1;

    struct wlr_scene_tree* tree = window->scene_tree;
#ifdef XWAYLAND
    if (window->is_xwayland) {
        tree = window->xw_surface_tree;
    } else
#endif
    {
        clip.x = window->xdg_toplevel->base->geometry.x;
        clip.y = window->xdg_toplevel->base->geometry.y;
    }

    if (tree != NULL) wlr_scene_subsurface_tree_set_clip(&tree->node, &clip);
    deco_update_position(window);
    window_update_border(window);
}

void window_clear_clip(struct Window* window) {
    if (window_is_tile(window) && window->has_target) {
        window_set_clip(
            window, window->anim.current.width, window->anim.current.height
        );

        return;
    }

    window->clip_w = window->clip_h = 0;
    deco_update_position(window);
    window_update_border(window);

#ifdef XWAYLAND
    if (window->is_xwayland) {
        if (window->xw_surface_tree == NULL) return;
        wlr_scene_subsurface_tree_set_clip(
            &window->xw_surface_tree->node, NULL
        );

        return;
    }
#endif
    struct wlr_box geo = window->xdg_toplevel->base->geometry;
    if (geo.width <= 0 || geo.height <= 0) {
        wlr_scene_subsurface_tree_set_clip(&window->scene_tree->node, NULL);
        return;
    }

    wlr_scene_subsurface_tree_set_clip(&window->scene_tree->node, &geo);
}

void window_close(struct Window* window) {
#ifdef XWAYLAND
    if (window->is_xwayland) {
        wlr_xwayland_surface_close(window->xwayland_surface);
        return;
    }
#endif
    wlr_xdg_toplevel_send_close(window->xdg_toplevel);
}

static void window_raise_self(struct Window* window) {
    wlr_scene_node_raise_to_top(&window->frame_tree->node);
    deco_raise(window);

    if (window->popup_tree != NULL) {
        wlr_scene_node_raise_to_top(&window->popup_tree->node);
    }
}

void window_raise(struct Window* window) {
    if (window == NULL || window->closed) return;

    struct Window* parent = window_parent(window);

    if (parent == NULL && !window->fullscreen && layouts_is_tiled(wm.layout)) {
        return;
    }

    if (parent != NULL) window_raise_self(parent);
    window_raise_self(window);

    struct Window* m = window_modal_target(window);
    if (m != window) window_raise_self(m);
}

void window_reparent(struct Window* window, bool to_float) {
    if (window->closed) return;

    struct wlr_scene_tree* target = NULL;

    if (window->fullscreen) {
        target = server.fullscreen_tree;
    } else if (window_is_transient(window)) {
        struct Window* parent = window_parent(window);

        // A dialog of a fullscreen parent must sit above the fullscreen tree.
        target = (parent != NULL && parent->fullscreen) ? server.fullscreen_tree
                                                        : server.float_tree;
    } else {
        target = to_float ? server.float_tree : server.tile_tree;
    }

    if (window->frame_tree->node.parent == target) return;
    wlr_scene_node_reparent(&window->frame_tree->node, target);
    deco_raise(window);
}

#ifdef XWAYLAND
static void xw_handle_map(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_map);
    window_do_map(window);
}

static void xw_handle_unmap(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_unmap);
    window_do_unmap(window);
}

static void xw_handle_tree_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_tree_destroy);
    wl_list_remove(&window->xw_tree_destroy.link);
    window->xw_surface_tree = NULL;
}

static void xw_unbind(struct Window* window) {
    if (window->xw_bound) {
        wl_list_remove(&window->xw_map.link);
        wl_list_remove(&window->xw_unmap.link);
        window->xw_bound = false;
    }

    if (window->xw_surface_tree != NULL) {
        wl_list_remove(&window->xw_tree_destroy.link);
        wlr_scene_node_destroy(&window->xw_surface_tree->node);
        window->xw_surface_tree = NULL;
    }
}

static void xw_bind(struct Window* window) {
    struct wlr_surface* surface = window->xwayland_surface->surface;
    if (window->closed || window->xw_bound || surface == NULL) return;

    window->xw_surface_tree =
        wlr_scene_subsurface_tree_create(window->scene_tree, surface);
    if (window->xw_surface_tree == NULL) {
        log_err("unable to create scene tree for x11 window: OOM");
        wlr_xwayland_surface_close(window->xwayland_surface);
        return;
    }

    window->xw_tree_destroy.notify = xw_handle_tree_destroy;
    wl_signal_add(
        &window->xw_surface_tree->node.events.destroy, &window->xw_tree_destroy
    );

    window->xw_map.notify = xw_handle_map;
    wl_signal_add(&surface->events.map, &window->xw_map);
    window->xw_unmap.notify = xw_handle_unmap;
    wl_signal_add(&surface->events.unmap, &window->xw_unmap);

    window->xw_bound = true;
    window->last_tl = window->last_tr = -1;
    window->last_bl = window->last_br = -1;

    window_update_corners(window);

    if (surface->mapped) { window_do_map(window); }
}

static void xw_handle_associate(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_associate);
    xw_bind(window);
}

static void xw_handle_dissociate(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_dissociate);
    if (window->mapped) window_do_unmap(window);
    xw_unbind(window);
}

static void xw_handle_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_destroy);
    window_destroy(window);
}

static void xw_handle_request_configure(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_request_configure);
    if (window->closed || window->xwayland_surface == NULL) return;

    const int32_t bw = window_border_width(window);
    int32_t x = 0, y = 0, w = 0, h = 0;
    if (window->has_target) {
        x = window->target_box.x + bw;
        y = window->target_box.y + bw;
        w = window->target_box.width - 2 * bw;
        h = window->target_box.height - 2 * bw;
    } else {
        x = (window->pos_valid ? window->x : 0) + bw;
        y = (window->pos_valid ? window->y : 0) + bw;
        w = window->xwayland_surface->width;
        h = window->xwayland_surface->height;
    }

    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (!layouts_is_tiled(wm.layout))
        window_clamp_to_size_hints(window, &w, &h);

    wlr_xwayland_surface_configure(
        window->xwayland_surface, (int16_t)x, (int16_t)y, (uint16_t)w,
        (uint16_t)h
    );
}

static void xw_handle_request_move(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_request_move);
    if (!layouts_is_tiled(wm.layout)) {
        cursor_begin_interactive(window, SEAT_OP_MOVE, 0);
    }
}

static void xw_handle_request_resize(struct wl_listener* l, void* data) {
    struct wlr_xwayland_resize_event* ev = data;

    struct Window* window = wl_container_of(l, window, xw_request_resize);
    if (!layouts_is_tiled(wm.layout)) {
        cursor_begin_interactive(window, SEAT_OP_RESIZE, ev->edges);
    }
}

static void xw_handle_request_fullscreen(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_request_fullscreen);
    if (!window->xwayland_surface) return;
    window_set_fullscreen(window, window->xwayland_surface->fullscreen);
}

static void xw_handle_request_maximize(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_request_maximize);
    struct wlr_xwayland_surface* xs = window->xwayland_surface;
    if (window->closed || xs == NULL) return;

    bool want = xs->maximized_vert && xs->maximized_horz;
    if (!window_request_maximize(window, want)) {
        wlr_xwayland_surface_set_maximized(
            xs, window->maximized, window->maximized
        );
    }
}

static void xw_handle_request_minimize(struct wl_listener* l, void* data) {
    struct wlr_xwayland_minimize_event* ev = data;

    struct Window* window = wl_container_of(l, window, xw_request_minimize);
    if (ev->minimize) wm_minimize_window(window);
}

static void xw_handle_request_activate(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_request_activate);
    window_activate(window);
}

static void xw_handle_request_close(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_request_close);
    window_close(window);
}

static void xw_handle_set_parent(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_set_parent);
    window_sync_foreign_parent(window);
}

static void xw_handle_set_title(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_set_title);
    const char* new_title =
        window->xwayland_surface->title ? window->xwayland_surface->title : "";

    const char* old_title = window->title ? window->title : "";
    if (strcmp(new_title, old_title) == 0) return;

    char* copy = strdup(new_title);
    if (copy == NULL) {
        log_err("unable to cache x11 window title: OOM");
        return;
    }

    free(window->title);
    window->title = copy;

    if (window->wlr_handle) {
        wlr_foreign_toplevel_handle_v1_set_title(window->wlr_handle, new_title);
    }

    deco_update_title(window);
    foreign_handle_update(window);
    controller_notify_window_meta(window);
}

static void xw_handle_set_class(struct wl_listener* l, void* data) {
    (void)data;

    struct Window* window = wl_container_of(l, window, xw_set_class);
    const char* new_id =
        window->xwayland_surface->class ? window->xwayland_surface->class : "";

    const char* old_id = window->app_id ? window->app_id : "";
    if (strcmp(new_id, old_id) == 0) return;

    char* copy = strdup(new_id);
    if (copy == NULL) {
        log_err("Unable to cache x11 window class: OOM");
        return;
    }

    free(window->app_id);
    window->app_id = copy;

    if (window->wlr_handle) {
        wlr_foreign_toplevel_handle_v1_set_app_id(window->wlr_handle, new_id);
    }

    foreign_handle_update(window);
    controller_notify_window_meta(window);
}

void window_create_xwayland(struct wlr_xwayland_surface* xw) {
    struct Window* window = calloc(1, sizeof(*window));
    if (window == NULL) {
        wlr_xwayland_surface_close(xw);
        return;
    }

    window->last_tl = -1;
    window->last_tr = -1;
    window->last_bl = -1;
    window->last_br = -1;
    window->size_per = 1.0f;
    window->maximized = false;
    window->id = ++wm.next_window_id;
    window->is_xwayland = true;
    window->xwayland_surface = xw;
    window->node_tag.type = NODE_WINDOW;
    window->output = output_focused();
    window->space =
        window->output ? window->output->current_space : WINDOW_SPACE_UNSET;

    struct wlr_scene_tree* parent = layer_for_layout(wm.layout);
    const int32_t bw = border_width();

    window->frame_tree = wlr_scene_tree_create(parent);
    if (window->frame_tree == NULL) {
        free(window);
        wlr_xwayland_surface_close(xw);
        return;
    }

    window->frame_tree->node.data = &window->node_tag;

    window->scene_tree = wlr_scene_tree_create(window->frame_tree);
    if (window->scene_tree == NULL) {
        wlr_scene_node_destroy(&window->frame_tree->node);
        free(window);
        wlr_xwayland_surface_close(xw);
        return;
    }

    wlr_scene_node_set_position(&window->scene_tree->node, bw, bw);
    xw->data = window->scene_tree;
    window->scene_tree->node.data = &window->node_tag;

    window->popup_tree = wlr_scene_tree_create(server.popup_tree);
    if (window->popup_tree == NULL) {
        xw->data = NULL;
        wlr_scene_node_destroy(&window->frame_tree->node);
        free(window);
        wlr_xwayland_surface_close(xw);
        return;
    }

    window->popup_tree->node.data = &window->node_tag;

    border_create(&window->border, window->frame_tree);

    wlr_scene_node_set_enabled(&window->frame_tree->node, false);
    wlr_scene_node_set_enabled(&window->popup_tree->node, false);

    window->title = strdup(xw->title ? xw->title : "");
    window->app_id = strdup(xw->class ? xw->class : "");
    if (window->title == NULL || window->app_id == NULL) {
        xw->data = NULL;
        wlr_scene_node_destroy(&window->frame_tree->node);
        wlr_scene_node_destroy(&window->popup_tree->node);
        free(window->title);
        free(window->app_id);
        free(window);
        wlr_xwayland_surface_close(xw);
        return;
    }

    wl_list_init(&window->focus_link);
    wl_list_init(&window->minimized_link);

    window->xw_associate.notify = xw_handle_associate;
    wl_signal_add(&xw->events.associate, &window->xw_associate);

    window->xw_dissociate.notify = xw_handle_dissociate;
    wl_signal_add(&xw->events.dissociate, &window->xw_dissociate);

    window->xw_destroy.notify = xw_handle_destroy;
    wl_signal_add(&xw->events.destroy, &window->xw_destroy);

    window->xw_request_configure.notify = xw_handle_request_configure;
    wl_signal_add(&xw->events.request_configure, &window->xw_request_configure);

    window->xw_request_move.notify = xw_handle_request_move;
    wl_signal_add(&xw->events.request_move, &window->xw_request_move);

    window->xw_request_resize.notify = xw_handle_request_resize;
    wl_signal_add(&xw->events.request_resize, &window->xw_request_resize);

    window->xw_request_maximize.notify = xw_handle_request_maximize;
    wl_signal_add(&xw->events.request_maximize, &window->xw_request_maximize);

    window->xw_request_fullscreen.notify = xw_handle_request_fullscreen;
    wl_signal_add(
        &xw->events.request_fullscreen, &window->xw_request_fullscreen
    );

    window->xw_request_minimize.notify = xw_handle_request_minimize;
    wl_signal_add(&xw->events.request_minimize, &window->xw_request_minimize);

    window->xw_request_activate.notify = xw_handle_request_activate;
    wl_signal_add(&xw->events.request_activate, &window->xw_request_activate);

    window->xw_request_close.notify = xw_handle_request_close;
    wl_signal_add(&xw->events.request_close, &window->xw_request_close);

    window->xw_set_title.notify = xw_handle_set_title;
    wl_signal_add(&xw->events.set_title, &window->xw_set_title);

    window->xw_set_parent.notify = xw_handle_set_parent;
    wl_signal_add(&xw->events.set_parent, &window->xw_set_parent);

    window->xw_set_class.notify = xw_handle_set_class;
    wl_signal_add(&xw->events.set_class, &window->xw_set_class);

    wl_list_insert(wm.windows.prev, &window->link);
    xw_bind(window);
}

#endif
