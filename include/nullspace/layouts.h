#pragma once

enum Layout {
    LAYOUT_VERTICAL_TILE = 0,
    LAYOUT_VERTICAL_GRID = 1,
    LAYOUT_HORIZONTAL_TILE = 2,
    LAYOUT_HORIZONTAL_RIGHT_TILE = 3,
    LAYOUT_HORIZONTAL_MONOCLE = 4,
    LAYOUT_HORIZONTAL_GRID = 5,

    LAYOUT_FLOATING = 6,
    LAYOUT_LAST = LAYOUT_FLOATING,
};

#define LAYOUTS_TABLE(X)                                                       \
    X(LAYOUT_VERTICAL_TILE, "vtile",                                           \
      "vertical tile: master column on top, stack below")                      \
    X(LAYOUT_VERTICAL_GRID, "vgrid", "vertical grid")                          \
    X(LAYOUT_HORIZONTAL_TILE, "htile",                                         \
      "horizontal tile: master column to the left, stack to the right")        \
    X(LAYOUT_HORIZONTAL_RIGHT_TILE, "hrtile",                                  \
      "horizontal right tile: master column to the right, stack to he left")   \
    X(LAYOUT_HORIZONTAL_MONOCLE, "monocle",                                    \
      "focused window centered, previews below")                               \
    X(LAYOUT_HORIZONTAL_GRID, "hgrid", "horizontal grid")                      \
    X(LAYOUT_FLOATING, "float", "floating windows")
