#pragma once

#include <nullspace/layouts.h>
#include <stdbool.h>
#include <stdint.h>

struct WindowRuleActions {
    int32_t space; // must sync with `wm_switch_space()`

    bool has_space, has_blur, has_border, blur, border;
};

void rules_init(void);
void rules_free(void);
bool rules_window_match(
    const char* app_id, const char* title, struct WindowRuleActions* out
);

bool rules_space_border(int space, bool* out);
bool rules_space_layout(int space, enum Layout* out);
