#pragma once

#include "animation.h"

#include <stdbool.h>
#include <stdint.h>

struct Window;
struct Zoom;

struct AnimationBox zoom_box(struct Zoom* zm);

void zoom_open(struct Window* w);
void zoom_close(struct Window* w, bool shown);

bool zoom_active(void);
void zoom_tick_all(int64_t now);
void zoom_resync(void);
