#include "layer.h"

#include "animation.h"
#include "manager.h"
#include "output.h"
#include "popup.h"
#include "seat.h"
#include "server.h"
#include "window.h"

#include <math.h>
#include <scenefx/types/wlr_scene.h>
#include <stdint.h>
#include <stdlib.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr-layer-shell-unstable-v1-protocol.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/edges.h>

#define LOG_TOPIC "layer"

static struct wlr_scene_tree*
layer_tree_for(enum zwlr_layer_shell_v1_layer layer) {
    switch (layer) {
        case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND:
            return server.background_tree;
        case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM: return server.bottom_tree;
        case ZWLR_LAYER_SHELL_V1_LAYER_TOP: return server.top_tree;
        case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY: return server.overlay_tree;
    }

    return server.top_tree;
}

static struct Output* output_for(struct wlr_layer_surface_v1* layer) {
    if (layer->output != NULL) { return output_from_wlr_output(layer->output); }
    return output_primary();
}

static void
consume_exclusive(struct wlr_layer_surface_v1* layer, struct wlr_box* box) {
    const struct wlr_layer_surface_v1_state* state = &layer->current;
    if (state->exclusive_zone <= 0) return;

    const uint32_t edge = wlr_layer_surface_v1_get_exclusive_edge(layer);
    const int32_t zone = state->exclusive_zone;

    switch (edge) {
        case WLR_EDGE_TOP:
            {
                const int32_t off = zone + state->margin.top;

                box->y += off;
                box->height -= off;
                break;
            }
        case WLR_EDGE_BOTTOM:
            {
                const int32_t off = zone + state->margin.bottom;

                box->height -= off;
                break;
            }
        case WLR_EDGE_LEFT:
            {
                const int32_t off = zone + state->margin.left;

                box->x += off;
                box->width -= off;
                break;
            }
        case WLR_EDGE_RIGHT:
            {
                int32_t off = zone + state->margin.right;

                box->width -= off;
                break;
            }
        default: break;
    }

    if (box->width < 0) box->width = 0;
    if (box->height < 0) box->height = 0;
}

static struct wlr_box layer_bounds_for(struct LayerSurface* ls) {
    struct Output* o = ls->output;
    const struct wlr_layer_surface_v1_state* state =
        &ls->layer_surface->current;

    struct wlr_box full = {
        .x = o->pos_x,
        .y = o->pos_y,
        .width = o->width,
        .height = o->height,
    };

    if (state->exclusive_zone < 0) return full;

    if (state->exclusive_zone == 0) {
        struct wlr_box box = full;
        for (int i = 3; i >= 0; i--) {
            struct LayerSurface* it = NULL;
            wl_list_for_each(it, &wm.layer_surfaces, link) {
                if (it->output != o || !it->mapped) continue;
                if (it->layer_surface->current.layer != (uint32_t)i) continue;
                consume_exclusive(it->layer_surface, &box);
            }
        }

        return box;
    }

    struct wlr_box box = full;
    bool reached = false;

    for (int i = 3; i >= 0 && !reached; i--) {
        struct LayerSurface* it = NULL;
        wl_list_for_each(it, &wm.layer_surfaces, link) {
            if (it->layer_surface->current.layer != (uint32_t)i) continue;
            if (it->output != o) continue;
            if (it == ls) {
                reached = true;
                break;
            }

            if (!it->mapped) continue;

            consume_exclusive(it->layer_surface, &box);
        }
    }

    return box;
}

static void update_output_usable_area(struct Output* o) {
    if (o == NULL || o->removed) return;

    struct wlr_box box = {
        .x = o->pos_x,
        .y = o->pos_y,
        .width = o->width,
        .height = o->height,
    };

    for (int i = 3; i >= 0; i--) {
        struct LayerSurface* ls = NULL;
        wl_list_for_each(ls, &wm.layer_surfaces, link) {
            if (ls->output != o || !ls->mapped) continue;
            if (ls->layer_surface->current.layer != (uint32_t)i) continue;
            consume_exclusive(ls->layer_surface, &box);
        }
    }

    int32_t w = box.width > 0 ? box.width : 1;
    int32_t h = box.height > 0 ? box.height : 1;

    if (o->area_set && o->area_x == box.x && o->area_y == box.y
        && o->area_width == w && o->area_height == h) {
        return;
    }

    o->area_x = box.x;
    o->area_y = box.y;
    o->area_width = w;
    o->area_height = h;
    o->area_set = true;

    wm_mark_layout_dirty();
}

static void apply_slide(struct LayerSurface* ls) {
    const struct Output* o = ls->output;
    if (o == NULL || !ls->mapped) return;

    struct wlr_layer_surface_v1* layer = ls->layer_surface;
    const bool background =
        layer->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;

    if (layer->current.exclusive_zone > 0) {
        ls->slide_edge = wlr_layer_surface_v1_get_exclusive_edge(layer);
    }

    const uint32_t edge = background ? WLR_EDGE_NONE : ls->slide_edge;

    // The offset that puts the surface outside its output edge.
    int32_t dx = 0, dy = 0;

    switch (edge) {
        case WLR_EDGE_TOP:
            dy = o->pos_y - (ls->rest_y + layer->surface->current.height);
            break;
        case WLR_EDGE_BOTTOM: dy = o->pos_y + o->height - ls->rest_y; break;
        case WLR_EDGE_LEFT:
            dx = o->pos_x - (ls->rest_x + layer->surface->current.width);
            break;
        case WLR_EDGE_RIGHT: dx = o->pos_x + o->width - ls->rest_x; break;
        default: break;
    }

    // Panels slide, the background stays, everything else toggles at once.

    const bool shown = background || !o->slide_hidden;
    wlr_scene_node_set_enabled(
        &ls->scene_tree->node, edge != WLR_EDGE_NONE ? o->slide < 1.0 : shown
    );

    wlr_scene_node_set_enabled(&ls->popup_tree->node, shown);
    wlr_scene_node_set_position(
        &ls->scene_tree->node, ls->rest_x + (int)lround(dx * o->slide),
        ls->rest_y + (int)lround(dy * o->slide)
    );
}

static void apply_slide_output(const struct Output* o) {
    struct LayerSurface* ls = NULL;
    wl_list_for_each(ls, &wm.layer_surfaces, link) {
        if (ls->output == o) apply_slide(ls);
    }
}

void layer_set_hidden(struct Output* o, bool hidden) {
    o->slide_from = o->slide; // reversing mid-slide stays smooth
    o->slide_hidden = hidden;
    o->slide_start = animation_now_ms();
    o->sliding = true;

    apply_slide_output(o);
    wlr_output_schedule_frame(o->wlr_output);
}

void layer_slide_tick(struct Output* o) {
    if (!o->sliding) return;

    const double dur = (double)wm.animations.duration_move;
    const double t =
        dur > 0.0 ? (double)(animation_now_ms() - o->slide_start) / dur : 1.0;

    const double to = o->slide_hidden ? 1.0 : 0.0;

    o->sliding = t < 1.0;
    o->slide = o->sliding
                 ? o->slide_from
                       + (to - o->slide_from) * animation_ease(t, ANIM_MOVE)
                 : to;

    apply_slide_output(o);

    if (o->sliding) wlr_output_schedule_frame(o->wlr_output);
}

static void arrange_layer_surface(struct LayerSurface* ls) {
    struct wlr_layer_surface_v1* layer = ls->layer_surface;
    struct Output* o = ls->output;

    if (!layer->initialized) {
        ls->configured = false;
        return;
    }

    if (o == NULL || o->width <= 0 || o->height <= 0) return;

    const struct wlr_layer_surface_v1_state* state = &layer->current;
    struct wlr_box bounds = layer_bounds_for(ls);

    struct wlr_box box = {
        .x = 0,
        .y = 0,
        .width = (int32_t)state->desired_width,
        .height = (int32_t)state->desired_height,
    };

    const bool left = state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    const bool right = state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    const bool top = state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    const bool bottom = state->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;

    if (box.width == 0 || (left && !right)) {
        box.x = bounds.x;
    } else if (right && !left) {
        box.x = bounds.x + bounds.width - box.width;
    } else {
        box.x = bounds.x + (bounds.width - box.width) / 2;
    }

    if (box.height == 0 || (top && !bottom)) {
        box.y = bounds.y;
    } else if (bottom && !top) {
        box.y = bounds.y + bounds.height - box.height;
    } else {
        box.y = bounds.y + (bounds.height - box.height) / 2;
    }

    if (box.width == 0) {
        box.x += state->margin.left;
        box.width = bounds.width - (state->margin.left + state->margin.right);
    } else if (left && !right) {
        box.x += state->margin.left;
    } else if (right && !left) {
        box.x -= state->margin.right;
    }

    if (box.height == 0) {
        box.y += state->margin.top;
        box.height = bounds.height - (state->margin.top + state->margin.bottom);
    } else if (top && !bottom) {
        box.y += state->margin.top;
    } else if (bottom && !top) {
        box.y -= state->margin.bottom;
    }

    if (box.width < 1) box.width = 1;
    if (box.height < 1) box.height = 1;

    ls->rest_x = box.x;
    ls->rest_y = box.y;
    apply_slide(ls); // sets the node position

    int px = 0, py = 0;
    wlr_scene_node_coords(&server.popup_tree->node, &px, &py);
    wlr_scene_node_set_position(&ls->popup_tree->node, box.x - px, box.y - py);

    uint32_t cw = (uint32_t)box.width;
    uint32_t ch = (uint32_t)box.height;
    if (ls->configured && ls->last_w == cw && ls->last_h == ch) return;

    ls->configured = true;
    ls->last_w = cw;
    ls->last_h = ch;
    wlr_layer_surface_v1_configure(layer, cw, ch);
}

static void arrange_output(struct Output* o) {
    if (o == NULL || o->removed) return;

    struct LayerSurface* ls = NULL;
    wl_list_for_each(ls, &wm.layer_surfaces, link) {
        if (ls->output == o) arrange_layer_surface(ls);
    }

    update_output_usable_area(o);
}

static void focus_layer_surface(struct LayerSurface* ls) {
    struct wlr_keyboard* kb = server.seat->keyboard_state.keyboard;
    if (kb == NULL) return;

    seat_resize_mode_cancel();
    seat_clear_focus();

    wlr_seat_keyboard_notify_enter(
        server.seat, ls->layer_surface->surface, kb->keycodes, kb->num_keycodes,
        &kb->modifiers
    );
}

static void restore_focus(struct Output* o) {
    struct LayerSurface* ls = NULL;
    wl_list_for_each(ls, &wm.layer_surfaces, link) {
        if (ls->output != o || !ls->mapped) continue;
        if (ls->layer_surface->current.keyboard_interactive
            == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
            focus_layer_surface(ls);
            return;
        }
    }

    struct Window* w = window_focused();
    if (w != NULL) {
        seat_focus(w);
    } else if (!wlr_seat_keyboard_has_grab(server.seat)) {
        wlr_seat_keyboard_notify_clear_focus(server.seat);
    }
}

static void handle_map(struct wl_listener* lst, void* data) {
    (void)data;

    struct LayerSurface* ls = wl_container_of(lst, ls, map);

    ls->mapped = true;
    wlr_scene_node_set_enabled(&ls->scene_tree->node, true);
    wlr_scene_node_set_enabled(&ls->popup_tree->node, true);

    arrange_output(ls->output);

    if (!server.locked
        && ls->layer_surface->current.keyboard_interactive
               == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
        focus_layer_surface(ls);
    }

    idle_update_inhibit();
}

static void handle_unmap(struct wl_listener* lst, void* data) {
    (void)data;

    struct LayerSurface* ls = wl_container_of(lst, ls, unmap);

    bool had_focus = server.seat->keyboard_state.focused_surface
                  == ls->layer_surface->surface;

    ls->mapped = false;
    wlr_scene_node_set_enabled(&ls->scene_tree->node, false);
    wlr_scene_node_set_enabled(&ls->popup_tree->node, false);
    arrange_output(ls->output);
    idle_update_inhibit();

    if (had_focus && !server.locked) restore_focus(ls->output);
}

static void handle_commit(struct wl_listener* lst, void* data) {
    (void)data;

    struct LayerSurface* ls = wl_container_of(lst, ls, commit);
    struct wlr_layer_surface_v1* layer = ls->layer_surface;
    struct wlr_scene_tree* want = layer_tree_for(layer->current.layer);

    if (ls->scene_tree->node.parent != want) {
        wlr_scene_node_reparent(&ls->scene_tree->node, want);
    }

    arrange_output(ls->output);

    if (!ls->mapped || server.locked) return;
    if (!(layer->current.committed
          & WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY)) {
        return;
    }

    switch (layer->current.keyboard_interactive) {
        case ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE:
            if (server.seat->keyboard_state.focused_surface != layer->surface) {
                focus_layer_surface(ls);
            }
            break;
        case ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE:
            if (server.seat->keyboard_state.focused_surface == layer->surface) {
                restore_focus(ls->output);
            }
            break;
        case ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND:
        default: break;
    }
}

static void handle_destroy(struct wl_listener* lst, void* data) {
    (void)data;

    struct LayerSurface* ls = wl_container_of(lst, ls, destroy);

    wl_list_remove(&ls->destroy.link);
    wl_list_remove(&ls->new_popup.link);
    wl_list_remove(&ls->map.link);
    wl_list_remove(&ls->unmap.link);
    wl_list_remove(&ls->commit.link);

    struct Output* o = ls->output;

    wl_list_remove(&ls->link);

    if (ls->scene_tree != NULL) {
        wlr_scene_node_destroy(&ls->scene_tree->node);
    }

    if (ls->popup_tree != NULL) {
        wlr_scene_node_destroy(&ls->popup_tree->node);
    }

    arrange_output(o);
    free(ls);
}

static void handle_new_popup(struct wl_listener* lst, void* data) {
    struct wlr_xdg_popup* popup = data;
    struct LayerSurface* ls = wl_container_of(lst, ls, new_popup);

    popup_track(popup, ls->popup_tree);
}

struct LayerSurface* layer_surface_from_wlr_surface(struct wlr_surface* surface
) {
    if (surface == NULL) return NULL;

    struct LayerSurface* ls = NULL;
    wl_list_for_each(ls, &wm.layer_surfaces, link) {
        if (ls->layer_surface->surface == surface) return ls;
    }

    return NULL;
}

void layer_handle_new_surface(struct wl_listener* listener, void* data) {
    (void)listener;

    struct wlr_layer_surface_v1* layer = data;

    struct Output* o = output_for(layer);
    if (o == NULL || o->wlr_output == NULL) {
        wlr_layer_surface_v1_destroy(layer);
        return;
    }

    layer->output = o->wlr_output;

    struct LayerSurface* ls = calloc(1, sizeof(*ls));
    if (ls == NULL) return;

    ls->layer_surface = layer;
    ls->output = o;
    ls->node_tag.type = NODE_LAYER_SURFACE;

    if (ls->output != NULL && ls->output->wlr_output != NULL) {
        const double scale = (double)ls->output->wlr_output->scale;
        wlr_fractional_scale_v1_notify_scale(layer->surface, scale);
        wlr_surface_set_preferred_buffer_scale(
            layer->surface, (int32_t)ceil(scale)
        );
    }

    struct wlr_scene_tree* parent = layer_tree_for(layer->pending.layer);

    ls->scene_tree = wlr_scene_subsurface_tree_create(parent, layer->surface);
    if (ls->scene_tree == NULL) {
        free(ls);
        return;
    }

    ls->scene_tree->node.data = &ls->node_tag;

    ls->popup_tree = wlr_scene_tree_create(server.popup_tree);
    if (ls->popup_tree == NULL) {
        wlr_scene_node_destroy(&ls->scene_tree->node);
        free(ls);
        return;
    }

    ls->popup_tree->node.data = &ls->node_tag;

    wlr_scene_node_set_enabled(&ls->scene_tree->node, false);
    wlr_scene_node_set_enabled(&ls->popup_tree->node, false);

    ls->map.notify = handle_map;
    ls->unmap.notify = handle_unmap;
    ls->commit.notify = handle_commit;
    ls->destroy.notify = handle_destroy;
    ls->new_popup.notify = handle_new_popup;

    wl_signal_add(&layer->surface->events.map, &ls->map);
    wl_signal_add(&layer->surface->events.unmap, &ls->unmap);
    wl_signal_add(&layer->surface->events.commit, &ls->commit);

    wl_signal_add(&layer->events.destroy, &ls->destroy);
    wl_signal_add(&layer->events.new_popup, &ls->new_popup);

    wl_list_insert(&wm.layer_surfaces, &ls->link);
}

void layer_rearrange_output(struct Output* o) { arrange_output(o); }
