#include "border.h"

#include "config.h"
#include "log.h"
#include "manager.h"

#include <ns-util.h>
#include <scenefx/types/fx/clipped_region.h>
#include <scenefx/types/wlr_scene.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wlr/util/box.h>

#define LOG_TOPIC "border"

struct StyleColor {
    float raw[4]; // straight RGBA, as configured
    float pm[4];  // premultiplied, used for painting
};

static struct {
    struct StyleColor active, inactive;
} style;

static struct StyleColor* style_slot(bool active) {
    return active ? &style.active : &style.inactive;
}

void border_style_get(bool active, float out[4]) {
    const struct StyleColor* s = style_slot(active);
    for (int i = 0; i < 4; i++) out[i] = s->raw[i];
}

void border_style_set(bool active, const float c[4]) {
    struct StyleColor* s = style_slot(active);
    for (int i = 0; i < 4; i++) s->raw[i] = c[i];
    for (int i = 0; i < 3; i++) s->pm[i] = s->raw[i] * s->raw[3];
    s->pm[3] = s->raw[3];
}

static void init_color(const char* hex, bool active) {
    float c[4];
    if (hex == NULL || !ns_parse_hex_color(hex, c)) {
        log_warn("Invalid color '%s'", hex ? hex : "(null)");
        return;
    }

    border_style_set(active, c);
}

int32_t border_width(void) { return wm.border_width; }
void border_set_width(int w) { wm.border_width = w; }

void border_init(void) {
    border_set_width(CFG_BORDER_WINDOW_WIDTH);
    init_color(CFG_BORDER_WINDOW_COLOR_ACTIVE, true);
    init_color(CFG_BORDER_WINDOW_COLOR_INACTIVE, false);
}

void border_create(struct Border* b, struct wlr_scene_tree* parent) {
    *b = (struct Border){0};
    if (wm.border_width <= 0) return;

    b->rect = wlr_scene_rect_create(parent, 1, 1, style.inactive.pm);
    if (b->rect == NULL) return;

    // Stays hidden until the first update.
    wlr_scene_node_set_enabled(&b->rect->node, false);
    wlr_scene_node_lower_to_bottom(&b->rect->node);
}

static int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }

static uint16_t grow(uint16_t r) {
    return r > 0 ? (uint16_t)(r + wm.border_width) : 0;
}

static struct fx_corner_radii outer_radii(struct fx_corner_radii r) {
    return (struct fx_corner_radii){
        .top_left = grow(r.top_left),
        .top_right = grow(r.top_right),
        .bottom_left = grow(r.bottom_left),
        .bottom_right = grow(r.bottom_right),
    };
}

static void paint(struct wlr_scene_rect* r, float t) {
    float c[4]; // premultiplied
    for (int i = 0; i < 4; i++) {
        c[i] = style.inactive.pm[i]
             + (style.active.pm[i] - style.inactive.pm[i]) * t;
    }

    wlr_scene_rect_set_color(r, c);
}

static void piece_hide(struct wlr_scene_rect* r) {
    if (r != NULL) wlr_scene_node_set_enabled(&r->node, false);
}

static void ring_piece(
    struct wlr_scene_rect* r, struct wlr_box piece,
    struct fx_corner_radii outer, struct wlr_box hole,
    struct fx_corner_radii hole_radii
) {
    if (piece.width <= 0 || piece.height <= 0) {
        piece_hide(r);
        return;
    }

    const int32_t x0 = imax(hole.x, piece.x);
    const int32_t y0 = imax(hole.y, piece.y);
    const int32_t x1 = imin(hole.x + hole.width, piece.x + piece.width);
    const int32_t y1 = imin(hole.y + hole.height, piece.y + piece.height);

    struct clipped_region clip = clipped_region_get_default();
    if (x1 > x0 && y1 > y0) {
        clip.area =
            (struct wlr_box){x0 - piece.x, y0 - piece.y, x1 - x0, y1 - y0};
        clip.corners = fx_corner_radii_filter(hole_radii, outer);
    }

    wlr_scene_node_set_enabled(&r->node, true);
    wlr_scene_node_set_position(&r->node, piece.x, piece.y);
    wlr_scene_rect_set_size(r, piece.width, piece.height);
    wlr_scene_rect_set_corner_radii(r, outer);
    wlr_scene_rect_set_clipped_region(r, clip);
}

void border_update(
    struct Border* b, struct wlr_box box, struct fx_corner_radii radii,
    bool open_bottom
) {
    if (b->rect == NULL) return;

    piece_hide(b->top[0]);
    piece_hide(b->top[1]);

    if (box.width <= 0 || box.height <= 0) {
        piece_hide(b->rect);
        return;
    }

    const int bw = wm.border_width;
    const struct wlr_box piece = {
        box.x - bw, box.y - bw, box.width + 2 * bw,
        box.height + bw + (open_bottom ? 0 : bw)
    };

    ring_piece(b->rect, piece, outer_radii(radii), box, radii);
}

static bool top_pieces_ready(struct Border* b) {
    for (int i = 0; i < 2; i++) {
        if (b->top[i] != NULL) continue;

        struct wlr_scene_rect* r = wlr_scene_rect_create(
            b->rect->node.parent, 1, 1, style.inactive.pm
        );

        if (r == NULL) return false;

        wlr_scene_node_set_enabled(&r->node, false);
        wlr_scene_node_place_above(&r->node, &b->rect->node);
        paint(r, b->mix);
        b->top[i] = r;
    }

    return true;
}

void border_update_notched(
    struct Border* b, struct wlr_box box, struct fx_corner_radii radii,
    int32_t notch_l, int32_t notch_r
) {
    if (b->rect == NULL) return;

    const int32_t bw = wm.border_width;
    const int32_t ox = box.x - bw, oy = box.y - bw;
    const int32_t w = box.width + 2 * bw, h = box.height + 2 * bw;

    // The side columns always stay (only the top edge between them is cut).
    const int32_t nl = imax(notch_l - ox, bw);
    const int32_t nr = imin(notch_r - ox, w - bw);

    const struct fx_corner_radii o = outer_radii(radii);
    const int32_t yt = imax(bw, 2 * imax(o.top_left, o.top_right));

    if (box.width <= 0 || box.height <= 0 || nr <= nl || o.top_left > nl
        || o.top_right > w - nr || yt + imax(o.bottom_left, o.bottom_right) > h
        || !top_pieces_ready(b)) {
        border_update(b, box, radii, false);
        return;
    }

    const struct wlr_box pieces[3] = {
        {     ox, oy + yt,      w, h - yt}, // bottom edge, side columns, bottom corners
        {     ox,      oy,     nl,     yt}, // top-left corner and left column
        {ox + nr,      oy, w - nr,     yt}, // top-right corner and right column
    };

    const struct fx_corner_radii outers[3] = {
        {.bottom_left = o.bottom_left, .bottom_right = o.bottom_right},
        {.top_left = o.top_left},
        {.top_right = o.top_right},
    };

    struct wlr_scene_rect* rects[3] = {b->rect, b->top[0], b->top[1]};

    for (int i = 0; i < 3; i++) {
        ring_piece(rects[i], pieces[i], outers[i], box, radii);
    }
}

void border_set_color(struct Border* b, float t) {
    if (b->rect == NULL) return;

    b->mix = t;
    paint(b->rect, t);
    if (b->top[0] != NULL) paint(b->top[0], t);
    if (b->top[1] != NULL) paint(b->top[1], t);
}

void border_hide(struct Border* b) {
    piece_hide(b->rect);
    piece_hide(b->top[0]);
    piece_hide(b->top[1]);
}

void border_destroy(struct Border* b) {
    if (b->top[0] != NULL) wlr_scene_node_destroy(&b->top[0]->node);
    if (b->top[1] != NULL) wlr_scene_node_destroy(&b->top[1]->node);
    if (b->rect != NULL) wlr_scene_node_destroy(&b->rect->node);
    *b = (struct Border){0};
}
