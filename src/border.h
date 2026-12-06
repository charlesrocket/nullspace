#pragma once

#include <scenefx/types/fx/clipped_region.h>
#include <scenefx/types/wlr_scene.h>
#include <stdbool.h>
#include <stdint.h>
#include <wlr/util/box.h>

struct Border {
    // ?NULL (disabled / OOM) owned by its parent tree
    struct wlr_scene_rect* rect;
    struct wlr_scene_rect*
        top[2]; // top-left / top-right parts, created on first notch
    float mix;  // last border_set_color() value
};

void border_init(void);
void border_destroy(struct Border* b);
void border_create(struct Border* b, struct wlr_scene_tree* parent);

// t: 0 inactive color | 1 active color
void border_set_color(struct Border* b, float t);
void border_hide(struct Border* b);
void border_set_width(int w);
void border_style_get(bool active, float out[4]);
void border_style_set(bool active, const float c[4]);
void border_update(
    struct Border* b, struct wlr_box box, struct fx_corner_radii radii,
    bool open_bottom
);

void border_update_notched(
    struct Border* b, struct wlr_box box, struct fx_corner_radii radii,
    int32_t notch_l, int32_t notch_r
);

int32_t border_width(void);
