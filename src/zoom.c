#include "zoom.h"

#include "animation.h"
#include "decoration.h"
#include "manager.h"
#include "output.h"
#include "server.h"
#include "window.h"

#include <math.h>
#include <scenefx/types/fx/clipped_region.h>
#include <scenefx/types/wlr_scene.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_output.h>

struct Zoom {
    struct wl_list link; // zooms
    struct wlr_output* output;
    struct wlr_scene_tree* tree;   // owns the nodes
    struct wlr_scene_tree* source; // unscaled nodes
    struct wlr_scene_tree* view;   // scaled copy (rebuilt every step)
    struct Window* window;         // NULL when closing (may be freed)

    struct wl_listener output_destroy, tree_destroy;

    struct Animation anim; // `anim.current` is the current rendered state
    int32_t src_w, src_h;  // natural outer size of unscaled nodes
    bool tile;
};

static struct wl_list zooms = {&zooms, &zooms};

static uint16_t radius_clamp(double r) {
    if (r <= 0.0) return 0;
    if (r >= UINT16_MAX) return UINT16_MAX;
    return (uint16_t)lround(r);
}

static struct fx_corner_radii radii_scale(struct fx_corner_radii r, double s) {
    return (struct fx_corner_radii){
        .top_left = radius_clamp(r.top_left * s),
        .top_right = radius_clamp(r.top_right * s),
        .bottom_right = radius_clamp(r.bottom_right * s),
        .bottom_left = radius_clamp(r.bottom_left * s),
    };
}

static bool no_input(struct wlr_scene_buffer* buf, double* sx, double* sy) {
    (void)buf;
    (void)sx;
    (void)sy;

    return false;
}

// Scales edges only so the adjacent nodes stay adjacent.
static bool scale_box(
    struct wlr_box* out, int x, int y, int w, int h, double sx, double sy
) {
    const int x0 = (int)lround(x * sx);
    const int y0 = (int)lround(y * sy);

    *out = (struct wlr_box){
        .x = x0,
        .y = y0,
        .width = (int)lround((x + w) * sx) - x0,
        .height = (int)lround((y + h) * sy) - y0,
    };

    return out->width > 0 && out->height > 0;
}

static void copy_nodes(
    struct wlr_scene_tree* src, struct wlr_scene_tree* dst, int x, int y,
    double sx, double sy
) {
    const double rs = sx < sy ? sx : sy;
    struct wlr_box b;

    struct wlr_scene_node* node = NULL;
    wl_list_for_each(node, &src->children, link) {
        const int nx = x + node->x;
        const int ny = y + node->y;

        if (node->type == WLR_SCENE_NODE_TREE) {
            copy_nodes(wlr_scene_tree_from_node(node), dst, nx, ny, sx, sy);
            continue;
        }

        if (node->type == WLR_SCENE_NODE_BLUR) {
            struct wlr_scene_blur* in = wlr_scene_blur_from_node(node);
            if (!scale_box(&b, nx, ny, in->width, in->height, sx, sy)) continue;

            struct wlr_scene_blur* out =
                wlr_scene_blur_create(dst, b.width, b.height);

            if (out == NULL) continue;

            wlr_scene_blur_set_strength(out, in->strength * (float)rs);
            wlr_scene_blur_set_alpha(out, in->alpha);
            wlr_scene_blur_set_corner_radii(out, radii_scale(in->corners, rs));
            wlr_scene_node_set_position(&out->node, b.x, b.y);
            wlr_scene_node_lower_to_bottom(&out->node);
            continue;
        }

        if (node->type == WLR_SCENE_NODE_RECT) {
            struct wlr_scene_rect* in = wlr_scene_rect_from_node(node);
            if (!scale_box(&b, nx, ny, in->width, in->height, sx, sy)) continue;

            struct wlr_scene_rect* out =
                wlr_scene_rect_create(dst, b.width, b.height, in->color);

            if (out == NULL) continue;

            wlr_scene_rect_set_corner_radii(out, radii_scale(in->corners, rs));

            if (in->clipped_region.area.width > 0
                && in->clipped_region.area.height > 0) {
                struct clipped_region cr = in->clipped_region;
                cr.area.x = (int)lround(cr.area.x * sx);
                cr.area.y = (int)lround(cr.area.y * sy);
                cr.area.width = (int)lround(cr.area.width * sx);
                cr.area.height = (int)lround(cr.area.height * sy);
                cr.corners = radii_scale(cr.corners, rs);
                out->clipped_region = cr;
            }

            wlr_scene_node_set_position(&out->node, b.x, b.y);
            out->accepts_input = false;
            continue;
        }

        if (node->type != WLR_SCENE_NODE_BUFFER) continue;

        struct wlr_scene_buffer* in = wlr_scene_buffer_from_node(node);
        if (in->buffer == NULL) continue;

        const int w = in->dst_width > 0 ? in->dst_width : in->buffer->width;
        const int h = in->dst_height > 0 ? in->dst_height : in->buffer->height;
        if (!scale_box(&b, nx, ny, w, h, sx, sy)) continue;

        struct wlr_scene_buffer* out = wlr_scene_buffer_create(dst, in->buffer);
        if (out == NULL) continue;

        wlr_scene_buffer_set_source_box(out, &in->src_box);
        wlr_scene_buffer_set_transform(out, in->transform);
        wlr_scene_buffer_set_dest_size(out, b.width, b.height);
        wlr_scene_buffer_set_opacity(out, in->opacity);
        wlr_scene_buffer_set_filter_mode(out, WLR_SCALE_FILTER_BILINEAR);
        wlr_scene_buffer_set_corner_radii(out, radii_scale(in->corners, rs));
        wlr_scene_node_set_position(&out->node, b.x, b.y);
        out->point_accepts_input = no_input;
    }
}

static double anchor(int32_t pos, int32_t len, int32_t start, int32_t span) {
    if (span <= len) return 0.5;
    const double a = (double)(pos - start) / (double)(span - len);
    return a < 0.0 ? 0.0 : (a > 1.0 ? 1.0 : a);
}

static struct AnimationBox
anchor_point(const struct Window* w, const struct AnimationBox* box) {
    double ax = 0.5, ay = 0.5;
    struct wlr_box ua;

    if (window_is_tile(w) && w->has_target && window_usable_area(w, &ua)) {
        const int32_t gh = wm.tiled_gap_outer_h;
        const int32_t gv = wm.tiled_gap_outer_v;

        ax = anchor(
            w->target_box.x, w->target_box.width, ua.x + gh, ua.width - 2 * gh
        );

        ay = anchor(
            w->target_box.y, w->target_box.height, ua.y + gv, ua.height - 2 * gv
        );
    }

    return (struct AnimationBox){
        .x = box->x + (int32_t)lround(box->width * ax),
        .y = box->y + (int32_t)lround(box->height * ay),
    };
}

static struct AnimationBox destination(const struct Window* w) {
    if (window_is_tile(w)) return w->target_box;

    // Floating windows may be moved while they are open.
    return (struct AnimationBox){
        .x = w->x,
        .y = w->y,
        .width = w->target_box.width,
        .height = w->target_box.height,
    };
}

static struct AnimationBox natural_box(const struct Window* w) {
    // Without a target, `anim.current` may be stale.
    if (window_is_tile(w) && w->has_target) return w->anim.current;

    return (struct AnimationBox){
        .x = w->x,
        .y = w->y,
        .width = w->width,
        .height = w->height,
    };
}

static void sync_source(struct Zoom* zm, const struct Window* w) {
    const struct AnimationBox box = natural_box(w);
    zm->src_w = box.width > 0 ? box.width : 1;
    zm->src_h = box.height > 0 ? box.height : 1;
}

static void retarget(
    struct Zoom* zm, struct AnimationBox from, struct AnimationBox to,
    int32_t duration
) {
    animation_start(&zm->anim, ANIM_MOVE, &from, &to, duration);
}

static void render(struct Zoom* zm) {
    if (zm->view != NULL) wlr_scene_node_destroy(&zm->view->node);
    zm->view = wlr_scene_tree_create(zm->tree);
    if (zm->view == NULL) return;

    // Never below 1px!
    // Every frame must cause damage to keep the frames coming.
    const struct AnimationBox* v = &zm->anim.current;
    const int sw = v->width > 0 ? v->width : 1;
    const int sh = v->height > 0 ? v->height : 1;
    wlr_scene_node_set_position(&zm->view->node, v->x, v->y);

    struct wlr_scene_tree* content = wlr_scene_tree_create(zm->view);
    if (content == NULL) return;

    copy_nodes(
        zm->source, content, 0, 0, (double)sw / (double)zm->src_w,
        (double)sh / (double)zm->src_h
    );
}

static void show_window(struct Window* w, bool shown) {
    wlr_scene_node_set_enabled(&w->frame_tree->node, shown);
    deco_set_visible(w, shown);
}

static void finish(struct Zoom* zm) {
    struct Window* w = zm->window;
    if (w != NULL) show_window(w, !w->space_hidden && !w->minimized);
    wlr_scene_node_destroy(&zm->tree->node);
}

static void
send_frame_done(struct wlr_surface* surface, int sx, int sy, void* data) {
    (void)sx;
    (void)sy;

    wlr_surface_send_frame_done(surface, data);
}

static void follow_window(struct Zoom* zm, struct Window* w) {
    sync_source(zm, w);

    wlr_scene_node_reparent(&zm->tree->node, w->frame_tree->node.parent);
    wlr_scene_node_place_above(&zm->tree->node, &w->frame_tree->node);

    // The scene sends no frame callbacks to the hidden window.
    struct wlr_surface* surface = window_wlr_surface(w);
    if (surface == NULL) return;

    struct timespec now;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_surface_for_each_surface(surface, send_frame_done, &now);
}

static void zoom_step(struct Zoom* zm, int64_t now) {
    struct Window* w = zm->window;

    if (w != NULL) {
        if (w->space_hidden || w->minimized) {
            finish(zm);
            return;
        }

        zm->tile = window_is_tile(w);
        zm->anim.to = destination(w);
        if (!zm->tile) zm->anim.from = anchor_point(w, &zm->anim.to);
    }

    animation_step(&zm->anim, now);
    if (!zm->anim.running) {
        finish(zm);
        return;
    }

    if (w != NULL) follow_window(zm, w);

    render(zm);
    wlr_output_schedule_frame(zm->output);
}

static void handle_output_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Zoom* zm = wl_container_of(l, zm, output_destroy);
    finish(zm);
}

static void handle_tree_destroy(struct wl_listener* l, void* data) {
    (void)data;

    struct Zoom* zm = wl_container_of(l, zm, tree_destroy);
    if (zm->window != NULL) zm->window->zoom = NULL;

    wl_list_remove(&zm->link);
    wl_list_remove(&zm->output_destroy.link);
    wl_list_remove(&zm->tree_destroy.link);
    free(zm);
}

static struct Zoom* zoom_create(
    struct Window* w, struct AnimationBox from, struct AnimationBox to,
    int32_t duration
) {
    const struct Output* o = w->output != NULL ? w->output : output_primary();

    // Tiles move in step with their neighbours.
    if (window_is_tile(w)) duration = wm.animations.duration_move;

    if (o == NULL || o->wlr_output == NULL || !o->wlr_output->enabled
        || duration <= 0) {
        return NULL;
    }

    struct Zoom* zm = calloc(1, sizeof(*zm));
    if (zm == NULL) return NULL;

    zm->tree = wlr_scene_tree_create(w->frame_tree->node.parent);
    if (zm->tree == NULL) {
        free(zm);
        return NULL;
    }

    zm->output = o->wlr_output;
    zm->tile = window_is_tile(w);
    sync_source(zm, w);
    retarget(zm, from, to, duration);

    zm->output_destroy.notify = handle_output_destroy;
    wl_signal_add(&zm->output->events.destroy, &zm->output_destroy);
    zm->tree_destroy.notify = handle_tree_destroy;
    wl_signal_add(&zm->tree->node.events.destroy, &zm->tree_destroy);
    wl_list_insert(&zooms, &zm->link);

    wlr_output_schedule_frame(zm->output);
    return zm;
}

struct AnimationBox zoom_box(struct Zoom* zm) { return zm->anim.current; }

void zoom_open(struct Window* w) {
    if (!w->mapped || w->space_hidden || w->minimized
        || server.overview_active) {
        return;
    }

    const struct AnimationBox to = destination(w);
    const struct AnimationBox from = anchor_point(w, &to);

    if (w->zoom != NULL) { // moved while still opening: pop again
        retarget(w->zoom, from, to, w->zoom->anim.duration_ms);
        return;
    }

    struct Zoom* zm = zoom_create(w, from, to, wm.animations.duration_open);
    if (zm == NULL) return;

    zm->window = w;
    zm->source = w->frame_tree;
    w->zoom = zm;

    show_window(w, false);
}

void zoom_close(struct Window* w, bool shown) {
    struct AnimationBox from = natural_box(w);
    if (w->zoom != NULL) { // closed while still opening
        from = w->zoom->anim.current;
        finish(w->zoom);
    }

    if (!shown || !w->pos_valid || !wm.animations.enabled
        || server.overview_active) {
        return;
    }

    struct Zoom* zm = zoom_create(
        w, from, anchor_point(w, &from), wm.animations.duration_close
    );

    if (zm == NULL) return;

    // The client's surfaces are about to go away.
    zm->source = wlr_scene_tree_create(zm->tree);
    if (zm->source == NULL) {
        finish(zm);
        return;
    }

    wlr_scene_node_set_enabled(&zm->source->node, false);
    copy_nodes(w->frame_tree, zm->source, 0, 0, 1.0, 1.0);

    // Stay above the neighbours.
    wlr_scene_node_raise_to_top(&zm->tree->node);
    render(zm);
}

// Tile zooms + animations.
void zoom_resync(void) {
    struct Zoom *zm = NULL, *tmp = NULL;
    wl_list_for_each_safe(zm, tmp, &zooms, link) {
        if (!zm->tile) continue;

        const struct AnimationBox from = zm->anim.current;
        const struct AnimationBox to =
            zm->window != NULL ? destination(zm->window) : zm->anim.to;

        // Drop a ghost only if a tile would hit it.
        if (zm->window == NULL && wm_tiles_collide(&from, &to, NULL)) {
            finish(zm);
            continue;
        }

        retarget(zm, from, to, zm->anim.duration_ms);
    }
}

bool zoom_active(void) { return !wl_list_empty(&zooms); }

void zoom_tick_all(int64_t now) {
    struct Zoom *zm = NULL, *tmp = NULL;
    wl_list_for_each_safe(zm, tmp, &zooms, link) zoom_step(zm, now);
}
