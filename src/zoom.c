#include "zoom.h"

#include "animation.h"
#include "border.h"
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
    struct wlr_output* output;
    struct wlr_scene_tree* tree;   // owns the nodes
    struct wlr_scene_tree* source; // unscaled nodes
    struct wlr_scene_tree* view;   // scaled copy (rebuilt every frame)
    struct Window* window;         // NULL when closing (may be freed)

    struct wl_listener frame, output_destroy, tree_destroy;
    struct wlr_box box; // outer geometry at scale 1

    enum AnimationType type;

    double from, to, scale;
    int64_t start_ms;
    int32_t src_w, src_h, // natural outer size of unscaled nodes
        duration_ms;
};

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

static double zoom_ease(double t, enum AnimationType type) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    const double u = 1.0 - t;

    if (type == ANIM_CLOSE) { return t * t * t; }

    return 1.0 - u * u * u;
}

static bool no_input(struct wlr_scene_buffer* buf, double* sx, double* sy) {
    (void)buf;
    (void)sx;
    (void)sy;
    return false;
}

static void copy_nodes(
    struct wlr_scene_tree* src, struct wlr_scene_tree* dst, int x, int y,
    double sx, double sy
) {
    struct wlr_scene_node* node;
    wl_list_for_each(node, &src->children, link) {
        const int nx = x + node->x;
        const int ny = y + node->y;

        if (node->type == WLR_SCENE_NODE_TREE) {
            copy_nodes(wlr_scene_tree_from_node(node), dst, nx, ny, sx, sy);
            continue;
        }

        if (node->type == WLR_SCENE_NODE_BLUR) {
            struct wlr_scene_blur* in = wlr_scene_blur_from_node(node);
            if (in->width <= 0 || in->height <= 0) continue;

            const int x0 = (int)lround(nx * sx);
            const int x1 = (int)lround((nx + in->width) * sx);
            const int y0 = (int)lround(ny * sy);
            const int y1 = (int)lround((ny + in->height) * sy);
            if (x1 <= x0 || y1 <= y0) continue;

            struct wlr_scene_blur* out =
                wlr_scene_blur_create(dst, x1 - x0, y1 - y0);

            if (out == NULL) continue;

            const double rs = sx < sy ? sx : sy;
            const float rs_f =
                (float)rs; // TODO maybe refactor to drop this convertion

            wlr_scene_blur_set_strength(out, in->strength * rs_f); // TODO * rs?
            wlr_scene_blur_set_alpha(out, in->alpha);
            wlr_scene_blur_set_corner_radii(out, radii_scale(in->corners, rs));

            wlr_scene_node_set_position(&out->node, x0, y0);
            wlr_scene_node_lower_to_bottom(&out->node);

            continue;
        }

        if (node->type == WLR_SCENE_NODE_RECT) {
            struct wlr_scene_rect* in = wlr_scene_rect_from_node(node);
            const int x0 = (int)lround(nx * sx);
            const int x1 = (int)lround((nx + in->width) * sx);
            const int y0 = (int)lround(ny * sy);
            const int y1 = (int)lround((ny + in->height) * sy);
            if (x1 <= x0 || y1 <= y0) continue;

            struct wlr_scene_rect* out =
                wlr_scene_rect_create(dst, x1 - x0, y1 - y0, in->color);

            if (out == NULL) continue;

            const double rs = sx < sy ? sx : sy;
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

            wlr_scene_node_set_position(&out->node, x0, y0);
            out->accepts_input = false;
            continue;
        }

        if (node->type != WLR_SCENE_NODE_BUFFER) continue;

        struct wlr_scene_buffer* in = wlr_scene_buffer_from_node(node);
        if (in->buffer == NULL) continue;

        const int w = in->dst_width > 0 ? in->dst_width : in->buffer->width;
        const int h = in->dst_height > 0 ? in->dst_height : in->buffer->height;

        const int x0 = (int)lround(nx * sx);
        const int x1 = (int)lround((nx + w) * sx);
        const int y0 = (int)lround(ny * sy);
        const int y1 = (int)lround((ny + h) * sy);
        if (x1 <= x0 || y1 <= y0) continue;

        struct wlr_scene_buffer* out = wlr_scene_buffer_create(dst, in->buffer);
        if (out == NULL) continue;

        wlr_scene_buffer_set_source_box(out, &in->src_box);
        wlr_scene_buffer_set_transform(out, in->transform);
        wlr_scene_buffer_set_dest_size(out, x1 - x0, y1 - y0);
        wlr_scene_buffer_set_opacity(out, in->opacity);
        wlr_scene_buffer_set_filter_mode(out, WLR_SCALE_FILTER_BILINEAR);
        wlr_scene_buffer_set_corner_radii(out, radii_scale(in->corners, sx));
        wlr_scene_node_set_position(&out->node, x0, y0);

        out->point_accepts_input = no_input;
    }
}

static void sync_window(struct Zoom* zm, const struct Window* w) {
    zm->box = (struct wlr_box){w->x, w->y, w->width, w->height};
    zm->src_w = w->width > 0 ? w->width : 1;
    zm->src_h = w->height > 0 ? w->height : 1;
}

static void render(struct Zoom* zm) { // TODO
    if (zm->view != NULL) wlr_scene_node_destroy(&zm->view->node);
    zm->view = wlr_scene_tree_create(zm->tree);
    if (zm->view == NULL) return;

    // Never below 1px!
    // Every frame must cause damage to keep the frames coming.
    int sw = (int)lround((double)zm->box.width * zm->scale);
    int sh = (int)lround((double)zm->box.height * zm->scale);
    if (sw < 1) sw = 1;
    if (sh < 1) sh = 1;

    wlr_scene_node_set_position(
        &zm->view->node, zm->box.x + (zm->box.width - sw) / 2,
        zm->box.y + (zm->box.height - sh) / 2
    );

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
    sync_window(zm, w);
    zm->box.width = w->target_box.width;
    zm->box.height = w->target_box.height;

    wlr_scene_node_reparent(&zm->tree->node, w->frame_tree->node.parent);
    wlr_scene_node_place_above(&zm->tree->node, &w->frame_tree->node);

    // The scene sends no frame callbacks to the hidden window.
    struct wlr_surface* surface = window_wlr_surface(w);
    if (surface == NULL) return;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_surface_for_each_surface(surface, send_frame_done, &now);
}

static void handle_frame(struct wl_listener* l, void* data) {
    (void)data;

    struct Zoom* zm = wl_container_of(l, zm, frame);
    struct Window* w = zm->window;

    if (zm->start_ms == 0) zm->start_ms = animation_now_ms();

    const double t =
        (double)(animation_now_ms() - zm->start_ms) / (double)zm->duration_ms;

    if (t >= 1.0 || (w != NULL && (w->space_hidden || w->minimized))) {
        finish(zm);
        return;
    }

    zm->scale = zm->from + (zm->to - zm->from) * zoom_ease(t, zm->type);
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

    wl_list_remove(&zm->frame.link);
    wl_list_remove(&zm->output_destroy.link);
    wl_list_remove(&zm->tree_destroy.link);
    free(zm);
}

static struct Zoom*
zoom_create(struct Window* w, enum AnimationType type, double from, double to) {
    const struct Output* o = w->output != NULL ? w->output : output_primary();
    if (o == NULL || o->wlr_output == NULL || !o->wlr_output->enabled
        || wm.animations.duration_open <= 0) {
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
    zm->type = type;
    zm->from = zm->scale = from;
    zm->to = to;
    zm->start_ms = 0;
    zm->duration_ms = wm.animations.duration_open;

    zm->frame.notify = handle_frame;
    wl_signal_add(&zm->output->events.frame, &zm->frame);
    zm->output_destroy.notify = handle_output_destroy;
    wl_signal_add(&zm->output->events.destroy, &zm->output_destroy);
    zm->tree_destroy.notify = handle_tree_destroy;
    wl_signal_add(&zm->tree->node.events.destroy, &zm->tree_destroy);

    wlr_output_schedule_frame(zm->output);
    return zm;
}

void zoom_open(struct Window* w) {
    if (!w->mapped || w->space_hidden || w->minimized || w->zoom != NULL
        || server.overview_active) {
        return;
    }

    struct Zoom* zm = zoom_create(w, ANIM_OPEN, 0.0, 1.0);
    if (zm == NULL) return;

    zm->window = w;
    zm->source = w->frame_tree;
    w->zoom = zm;

    show_window(w, false);
}

void zoom_close(struct Window* w, bool shown) {
    double from = 1.0;
    if (w->zoom != NULL) { // closed while still opening
        from = w->zoom->scale;
        finish(w->zoom);
    }

    if (!shown || !w->pos_valid || !wm.animations.enabled
        || server.overview_active) {
        return;
    }

    struct Zoom* zm = zoom_create(w, ANIM_CLOSE, from, 0.0);
    if (zm == NULL) return;

    // The client's surfaces are about to go away.
    zm->source = wlr_scene_tree_create(zm->tree);
    if (zm->source == NULL) {
        finish(zm);
        return;
    }

    wlr_scene_node_set_enabled(&zm->source->node, false);
    copy_nodes(w->frame_tree, zm->source, 0, 0, 1.0, 1.0);
    sync_window(zm, w);

    // Stay above the neighbours.
    wlr_scene_node_raise_to_top(&zm->tree->node);
    render(zm);
}
