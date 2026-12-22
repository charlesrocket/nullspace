#pragma once

#include <stdbool.h>

struct Window;

void zoom_open(struct Window* window);
void zoom_close(struct Window* window, bool shown);
