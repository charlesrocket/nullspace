#include "config.h"

#include "actions.h"
#include "input.h"
#include "log.h"
#include "nullspace/layouts.h"
#include "security.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <ns-util.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/syslimits.h>
#include <sys/types.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>

#define LOG_TOPIC        "config"

#define CONFIG_MAX_BYTES (1024L * 1024L)

#ifndef ARRAY_LEN
#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#endif

struct Config config;
static bool initialized, wrote_default;
static size_t permission_rule_count, permission_spec_count;
static char config_file[PATH_MAX];

static const char* const default_window_rules[] = {CFG_WINDOW_RULES};

struct StringKey {
    const char* key;
    char** field;
    const char* def;
};

struct IntKey {
    const char* key;
    int* field;
    long min, max;
    long def;
};

struct BoolKey {
    const char* key;
    bool* field;
    bool def;
};

struct FloatKey {
    const char* key;
    float* field;
    float def;
    bool (*validate)(float v, float* out);
};

static bool validate_mfact(float v, float* out) {
    if (v > 0.0f && v < 1.0f) {
        *out = v;
        return true;
    }

    return false;
}

static bool validate_accel_speed(float v, float* out) {
    if (v >= -1.0f && v <= 1.0f) {
        *out = v;
        return true;
    }

    if (v <= -2.0f) {
        *out = -2.0f;
        return true;
    }

    return false;
}

static const struct FloatKey float_keys[] = {
    {            "mfact",             &config.mfact,           CFG_MFACT,validate_mfact          },
    {"input_accel_speed", &config.input_accel_speed, CFG_INPUT_ACCEL_SPD,
     validate_accel_speed},
};

static const struct StringKey string_keys[] = {
    {                   "cmd_start",                    &config.cmd_start,CFG_CMD_START                                                                          },
    {                "cursor_theme",                 &config.cursor_theme,        CFG_CURSOR_THEME},
    {                "cmd_terminal",                 &config.cmd_terminal,        CFG_CMD_TERMINAL},
    {                      "cmd_f1",                       &config.cmd_f1,              CFG_CMD_F1},
    {                      "cmd_f2",                       &config.cmd_f2,              CFG_CMD_F2},
    {                      "cmd_f3",                       &config.cmd_f3,              CFG_CMD_F3},
    {                      "cmd_f4",                       &config.cmd_f4,              CFG_CMD_F4},
    {                      "cmd_f5",                       &config.cmd_f5,              CFG_CMD_F5},
    {                      "cmd_f6",                       &config.cmd_f6,              CFG_CMD_F6},
    {                      "cmd_f7",                       &config.cmd_f7,              CFG_CMD_F7},
    {                      "cmd_f8",                       &config.cmd_f8,              CFG_CMD_F8},
    {                      "cmd_f9",                       &config.cmd_f9,              CFG_CMD_F9},
    {                     "cmd_f10",                      &config.cmd_f10,             CFG_CMD_F10},
    {                  "kb_options",                   &config.kb_options,          CFG_KB_OPTIONS},
    {                  "kb_layouts",                   &config.kb_layouts,          CFG_KB_LAYOUTS},
    {                   "deco_font",                    &config.deco_font,           CFG_DECO_FONT},
    {           "deco_color_active",            &config.deco_color_active,   CFG_DECO_COLOR_ACTIVE},
    {         "deco_color_inactive",          &config.deco_color_inactive, CFG_DECO_COLOR_INACTIVE},
    {    "deco_color_button_active",     &config.deco_color_button_active,
     CFG_DECO_COLOR_BUTTON_ACTIVE                                                                 },
    {  "deco_color_button_inactive",   &config.deco_color_button_inactive,
     CFG_DECO_COLOR_BUTTON_INACTIVE                                                               },
    {      "deco_color_font_active",       &config.deco_color_font_active,
     CFG_DECO_COLOR_FONT_ACTIVE                                                                   },
    {    "deco_color_font_inactive",     &config.deco_color_font_inactive,
     CFG_DECO_COLOR_FONT_INACTIVE                                                                 },
    {  "window_border_color_active",   &config.window_border_color_active,
     CFG_BORDER_WINDOW_COLOR_ACTIVE                                                               },
    {"window_border_color_inactive", &config.window_border_color_inactive,
     CFG_BORDER_WINDOW_COLOR_INACTIVE                                                             },

    {              "wallpaper_path",               &config.wallpaper_path,      CFG_WALLPAPER_PATH},
};

static const struct IntKey int_keys[] = {
    {                   "gaps",                    &config.gaps,       0,1000,           CFG_GAPS                                                                                  },
    {            "cursor_size",             &config.cursor_size,       0,    1000,             CFG_CURSOR_SIZE},
    {           "border_width",            &config.border_width,       0,     100,     CFG_BORDER_WINDOW_WIDTH},
    {          "corner_radius",           &config.corner_radius,       0,      40,  CFG_ROUNDED_CORNERS_RADIUS},
    {          "slider_height",           &config.slider_height,       0,      50,      CFG_DECO_SLIDER_HEIGHT},
    {        "animations_move",         &config.animations.move,       0,   60000,
     CFG_ANIM_DURATION_MOVE                                                                                   },
    {       "animations_close",        &config.animations.close,       0,   60000,
     CFG_ANIM_DURATION_CLOSE                                                                                  },
    {        "animations_open",         &config.animations.open,       0,   60000,
     CFG_ANIM_DURATION_OPEN                                                                                   },
    {       "animations_space",        &config.animations.space,       0,   60000,
     CFG_ANIM_DURATION_SPACE                                                                                  },
    {      "animations_window",       &config.animations.window,       0,   60000,
     CFG_ANIM_DURATION_WINDOW                                                                                 },
    {               "nmasters",                &config.nmasters,       1,    1024,                CFG_NMASTERS},
    {             "kb_rate_hz",              &config.kb_rate_hz,       1,    1000,              CFG_KB_RATE_HZ},
    {            "kb_delay_ms",             &config.kb_delay_ms,       0,   10000,             CFG_KB_DELAY_MS},
    {        "input_tap_state",         &config.input_tap_state, INT_MIN, INT_MAX,
     CFG_INPUT_TAP_STATE                                                                                      },
    {   "input_natural_scroll",    &config.input_natural_scroll, INT_MIN, INT_MAX,
     CFG_INPUT_NATURAL_SCROLL                                                                                 },
    {      "input_left_handed",       &config.input_left_handed, INT_MIN, INT_MAX,
     CFG_INPUT_LEFT_HANDED                                                                                    },
    { "input_middle_emulation",  &config.input_middle_emulation, INT_MIN, INT_MAX,
     CFG_INPUT_MIDDLE_EMULATION                                                                               },
    {              "input_dwt",               &config.input_dwt, INT_MIN, INT_MAX,               CFG_INPUT_DWT},
    {             "input_drag",              &config.input_drag, INT_MIN, INT_MAX,              CFG_INPUT_DRAG},
    {        "input_drag_lock",         &config.input_drag_lock, INT_MIN, INT_MAX,
     CFG_INPUT_DRAG_LOCK                                                                                      },
    {"input_three_finger_drag", &config.input_three_finger_drag, INT_MIN,
     INT_MAX, CFG_INPUT_THREE_FINGER_DRAG                                                                     },
    {    "input_accel_profile",     &config.input_accel_profile, INT_MIN, INT_MAX,
     CFG_INPUT_ACCEL_PROFILE                                                                                  },
    {     "input_click_method",      &config.input_click_method, INT_MIN, INT_MAX,
     CFG_INPUT_CLICK_METHOD                                                                                   },
    {    "input_scroll_method",     &config.input_scroll_method, INT_MIN, INT_MAX,
     CFG_INPUT_SCROLL_METHOD                                                                                  },
};

static const struct BoolKey bool_keys[] = {
    {              "smart_gaps",               &config.smart_gaps,CFG_SMART_GAPS                                                                  },
    {       "center_overspread",        &config.center_overspread,  CFG_CENTER_OVERSPREAD},
    {"center_when_single_stack", &config.center_when_single_stack,
     CFG_CENTER_WHEN_SINGLE_STACK                                                        },
    {            "focus_follow",             &config.focus_follow,       CFG_FOCUS_FOLLOW},
    {       "focus_on_activate",        &config.focus_on_activate,  CFG_FOCUS_ON_ACTIVATE},
    {      "animations_enabled",       &config.animations.enabled, CFG_ANIMATIONS_ENABLED},
    {             "blur_window",              &config.blur.window,        CFG_BLUR_WINDOW},
    {          "blur_wallpaper",           &config.blur.wallpaper,     CFG_BLUR_WALLPAPER},
    {    "security_permissions",     &config.security_permissions,
     CFG_SECURITY_PERMISSIONS                                                            },
    {       "input_touchscreen",        &config.input_touchscreen,  CFG_INPUT_TOUCHSCREEN},
    {          "input_gestures",           &config.input_gestures,     CFG_INPUT_GESTURES},
#ifdef XWAYLAND
    {                "xwayland",                 &config.xwayland,           CFG_XWAYLAND},
#endif
};

static bool set_string(char** dst, const char* value) {
    char* copy = strdup(value ? value : "");
    if (!copy) return false;

    free(*dst);
    *dst = copy;

    return true;
}

static bool parse_bool(const char* key, const char* value, bool* out) {
    static const char* const yes[] = {"1", "true", "on", "yes"};
    static const char* const no[] = {"0", "false", "off", "no"};

    for (size_t i = 0; i < ARRAY_LEN(yes); i++) {
        if (strcasecmp(value, yes[i]) == 0) {
            *out = true;
            return true;
        }

        if (strcasecmp(value, no[i]) == 0) {
            *out = false;
            return true;
        }
    }

    log_warn("Bad %s '%s'", key, value);
    return false;
}

static bool parse_int_in_range(
    const char* key, const char* value, long min, long max, long* out
) {
    long l = 0;
    if (ns_parse_int(value, &l) && l >= min && l <= max) {
        *out = l;
        return true;
    }

    log_warn("Bad %s '%s'", key, value);
    return false;
}

static size_t fmt_long(char* buf, size_t size, long v) {
    if (size < 2) return 0;

    bool neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-(v + 1)) + 1UL : (unsigned long)v;

    char tmp[32];
    size_t len = 0;
    do {
        tmp[len++] = (char)('0' + (u % 10UL));
        u /= 10UL;
    } while (u > 0);

    size_t total = len + (neg ? 1 : 0);
    if (total + 1 > size) return 0;

    size_t i = 0;

    if (neg) buf[i++] = '-';

    while (len > 0) buf[i++] = tmp[--len];

    buf[i] = '\0';
    return i;
}

static size_t fmt_double(char* buf, size_t size, double v, int decimals) {
    if (size < 2) return 0;
    if (isnan(v)) return 0;

    if (decimals < 0) decimals = 0;
    if (decimals > 9) decimals = 9;

    bool neg = v < 0.0;
    if (neg) v = -v;

    double scale = 1.0;
    for (int i = 0; i < decimals; i++) scale *= 10.0;

    double scaled_d = v * scale + 0.5;
    if (scaled_d >= (double)ULONG_MAX) return 0;

    unsigned long scaled = (unsigned long)scaled_d;
    unsigned long divisor = (unsigned long)scale;

    if (scaled == 0) neg = false;

    unsigned long whole = scaled / divisor;
    unsigned long frac = scaled % divisor;

    char rev_whole[32];
    size_t wlen = 0;
    do {
        rev_whole[wlen++] = (char)('0' + (whole % 10UL));
        whole /= 10UL;
    } while (whole > 0);

    char rev_frac[16];
    size_t flen = 0;

    for (int i = 0; i < decimals; i++) {
        rev_frac[flen++] = (char)('0' + (frac % 10UL));
        frac /= 10UL;
    }

    // Drop trailing zeroes of the decimal part (leading in rev_frac).
    size_t skip = 0;
    while (skip < flen && rev_frac[skip] == '0') skip++;

    if (skip > 0) {
        for (size_t j = 0; j + skip < flen; j++)
            rev_frac[j] = rev_frac[j + skip];

        flen -= skip;
    }

    size_t total = wlen + (flen > 0 ? 1 + flen : 0) + (neg ? 1 : 0);
    if (total + 1 > size) return 0;

    size_t i = 0;

    if (neg) buf[i++] = '-';

    while (wlen > 0) buf[i++] = rev_whole[--wlen];

    if (flen > 0) {
        buf[i++] = '.';
        while (flen > 0) buf[i++] = rev_frac[--flen];
    }

    buf[i] = '\0';
    return i;
}

static bool write_all(int fd, const char* buf, size_t len) {
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }

        if (n == 0) {
            errno = EIO;
            return false;
        }

        buf += n;
        len -= (size_t)n;
    }

    return true;
}

static bool w_str(int fd, const char* s) { return write_all(fd, s, strlen(s)); }

static bool w_kv_str(int fd, const char* k, const char* v) {
    return w_str(fd, k) && w_str(fd, "=") && w_str(fd, v ? v : "")
        && w_str(fd, "\n");
}

static bool w_long(int fd, long v) {
    char num[32];
    size_t n = fmt_long(num, sizeof(num), v);
    if (n == 0) {
        errno = EINVAL;
        return false;
    }

    return write_all(fd, num, n);
}

static bool w_float(int fd, double v, int decimals) {
    char num[64];
    size_t n = fmt_double(num, sizeof(num), v, decimals);
    if (n == 0) {
        errno = EINVAL;
        return false;
    }

    return write_all(fd, num, n);
}

static bool w_kv_long(int fd, const char* k, long v) {
    return w_str(fd, k) && w_str(fd, "=") && w_long(fd, v) && w_str(fd, "\n");
}

static bool w_kv_float(int fd, const char* k, double v, int decimals) {
    return w_str(fd, k) && w_str(fd, "=") && w_float(fd, v, decimals)
        && w_str(fd, "\n");
}

static bool w_kv_bool(int fd, const char* k, bool v) {
    return w_kv_str(fd, k, v ? "true" : "false");
}

static bool w_json_str(int fd, const char* s) {
    static const char hex[] = "0123456789abcdef";

    bool ok = w_str(fd, "\"");
    for (; ok && s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20) {
            const char esc[] = {'\\', 'u',         '0',
                                '0',  hex[c >> 4], hex[c & 0x0f]};

            ok = write_all(fd, esc, sizeof(esc));
        } else {
            if (c == '"' || c == '\\') ok = w_str(fd, "\\");
            ok = ok && write_all(fd, s, 1);
        }
    }

    return ok && w_str(fd, "\"");
}

static bool
w_json_head(int fd, const char** sep, const char* name, const char* type) {
    bool ok = w_str(fd, *sep) && w_str(fd, "\n{\"name\":")
           && w_json_str(fd, name) && w_str(fd, ",\"type\":")
           && w_json_str(fd, type) && w_str(fd, ",\"default\":");

    *sep = ",";
    return ok;
}

bool config_dump_keys(int fd) {
    const char* sep = "";
    bool ok = w_str(fd, "[");

    for (size_t i = 0; ok && i < ARRAY_LEN(string_keys); i++) {
        const struct StringKey* k = &string_keys[i];
        ok = w_json_head(fd, &sep, k->key, "string") && w_json_str(fd, k->def)
          && w_str(fd, "}");
    }

    for (size_t i = 0; ok && i < ARRAY_LEN(int_keys); i++) {
        const struct IntKey* k = &int_keys[i];
        ok = w_json_head(fd, &sep, k->key, "int") && w_long(fd, k->def)
          && w_str(fd, ",\"min\":") && w_long(fd, k->min)
          && w_str(fd, ",\"max\":") && w_long(fd, k->max) && w_str(fd, "}");
    }

    for (size_t i = 0; ok && i < ARRAY_LEN(bool_keys); i++) {
        const struct BoolKey* k = &bool_keys[i];
        ok = w_json_head(fd, &sep, k->key, "bool")
          && w_str(fd, k->def ? "true}" : "false}");
    }

    for (size_t i = 0; ok && i < ARRAY_LEN(float_keys); i++) {
        const struct FloatKey* k = &float_keys[i];
        ok = w_json_head(fd, &sep, k->key, "float")
          && w_float(fd, (double)k->def, 3) && w_str(fd, "}");
    }

    return ok && w_str(fd, "\n]\n");
}

static void clear_window_rules(void) {
    for (size_t i = 0; i < config.window_rule_count; i++)
        free(config.window_rules[i]);

    free((void*)config.window_rules);
    config.window_rules = NULL;
    config.window_rule_count = 0;
}

static void clear_space_rules(void) {
    for (size_t i = 0; i < config.space_rule_count; i++)
        free(config.space_rules[i]);

    free((void*)config.space_rules);
    config.space_rules = NULL;
    config.space_rule_count = 0;
}

static bool append_window_rule(const char* value) {
    char* copy = strdup(value);
    if (!copy) return false;

    char** rules = (char**)reallocarray(
        (void*)config.window_rules, config.window_rule_count + 1, sizeof(*rules)
    );

    if (!rules) {
        free(copy);
        return false;
    }

    config.window_rules = rules;
    config.window_rules[config.window_rule_count++] = copy;

    return true;
}

static bool append_space_rule(const char* value) {
    char* copy = strdup(value);
    if (copy == NULL) return false;

    char** rules = (char**)reallocarray(
        (void*)config.space_rules, config.space_rule_count + 1, sizeof(*rules)
    );

    if (rules == NULL) {
        free(copy);
        return false;
    }

    config.space_rules = rules;
    config.space_rules[config.space_rule_count++] = copy;

    return true;
}

static void set_defaults(void) {
    config.default_layout = CFG_DEFAULT_LAYOUT;

    for (size_t i = 0; i < ARRAY_LEN(default_window_rules); i++)
        append_window_rule(default_window_rules[i]);

    for (size_t i = 0; i < ARRAY_LEN(string_keys); i++)
        set_string(string_keys[i].field, string_keys[i].def);

    for (size_t i = 0; i < ARRAY_LEN(int_keys); i++)
        *int_keys[i].field = (int)int_keys[i].def;

    for (size_t i = 0; i < ARRAY_LEN(bool_keys); i++)
        *bool_keys[i].field = bool_keys[i].def;

    for (size_t i = 0; i < ARRAY_LEN(float_keys); i++)
        *float_keys[i].field = float_keys[i].def;
}

static bool has_bind(uint32_t mods, xkb_keysym_t key) {
    for (size_t i = 0; i < config.bind_count; i++) {
        if (config.binds[i].mods == mods && config.binds[i].key == key)
            return true;
    }

    return false;
}

// Takes ownership of `arg`
static bool
add_bind(uint32_t mods, xkb_keysym_t key, enum Action action, char* arg) {
    struct UserBind* b =
        reallocarray(config.binds, config.bind_count + 1, sizeof(*b));
    if (!b) {
        free(arg);
        return false;
    }

    config.binds = b;
    config.binds[config.bind_count].mods = mods;
    config.binds[config.bind_count].key = key;
    config.binds[config.bind_count].action = action;
    config.binds[config.bind_count].arg = arg;
    config.bind_count++;
    return true;
}

// NONE | SUPER | SHIFT | CTRL | ALT, split on `|` or `+`.
// Modifies `mods_s` in place.
static bool parse_mods(char* mods_s, uint32_t* out) {
    uint32_t mods = 0;
    char *mcur = mods_s, *tok = NULL;

    while ((tok = strsep(&mcur, "|+")) != NULL) {
        tok = ns_trim(tok);
        if (*tok == '\0') continue;

        if (strcasecmp(tok, "NONE") == 0) {
            continue;
        } else if (strcasecmp(tok, "SUPER") == 0
                   || strcasecmp(tok, "LOGO") == 0) {
            mods |= WLR_MODIFIER_LOGO;
        } else if (strcasecmp(tok, "SHIFT") == 0) {
            mods |= WLR_MODIFIER_SHIFT;
        } else if (strcasecmp(tok, "CTRL") == 0) {
            mods |= WLR_MODIFIER_CTRL;
        } else if (strcasecmp(tok, "ALT") == 0) {
            mods |= WLR_MODIFIER_ALT;
        } else {
            log_warn("Bind: unknown mod '%s'", tok);
            return false;
        }
    }

    *out = mods;
    return true;
}

static bool parse_space_index(const char* s, int* out) {
    if (s[0] < '0' || s[0] > '9' || s[1] != '\0') return false;
    *out = s[0] - '0';
    return true;
}

static bool parse_action(const char* s, enum Action* action, bool* needs_arg) {
    static const struct {
        const char* name;
        enum Action action;
        bool needs_arg;
    } actions[] = {
        {       "spawn",  ACTION_SPAWN_SHELL,  true},
        {       "close",        ACTION_CLOSE, false},
        {  "focus_next",   ACTION_FOCUS_NEXT, false},
        {"cycle_layout", ACTION_CYCLE_LAYOUT, false},
        {        "exit",         ACTION_EXIT, false},
        {  "fullscreen",   ACTION_FULLSCREEN, false},
        {        "move",         ACTION_MOVE, false},
        {      "resize",       ACTION_RESIZE, false},
    };

    *needs_arg = false;

    for (size_t i = 0; i < ARRAY_LEN(actions); i++) {
        if (strcmp(s, actions[i].name) == 0) {
            *action = actions[i].action;
            *needs_arg = actions[i].needs_arg;
            return true;
        }
    }

    int n = 0;

    if (strncmp(s, "space_", 6) == 0 && parse_space_index(s + 6, &n)) {
        *action = (enum Action)(ACTION_SPACE_0 + n);
        return true;
    }

    if (strncmp(s, "move_to_space_", 14) == 0
        && parse_space_index(s + 14, &n)) {
        *action = (enum Action)(ACTION_MOVE_TO_SPACE_0 + n);
        return true;
    }

    return false;
}

// MODS,KEY,ACTION[,ARGS...]
// ARGS may contain commas, everything after the 3rd comma is an argument.
static bool parse_bind_fields(char* line) {
    char* cur = line;
    char* mods_s = strsep(&cur, ",");
    char* key_s = strsep(&cur, ",");
    char* action_s = strsep(&cur, ",");
    char* args = cur;

    if (!key_s || !action_s) {
        log_warn("Bind: needs MODS,KEY,ACTION[,ARGS]");
        return false;
    }

    mods_s = ns_trim(mods_s);
    key_s = ns_trim(key_s);
    action_s = ns_trim(action_s);
    if (args) args = ns_trim(args);

    uint32_t mods = 0;
    if (!parse_mods(mods_s, &mods)) return false;

    xkb_keysym_t key = xkb_keysym_from_name(key_s, XKB_KEYSYM_CASE_INSENSITIVE);
    if (key == XKB_KEY_NoSymbol) {
        log_warn("Bind: unknown key '%s'", key_s);
        return false;
    }

    enum Action action = ACTION_NONE;
    bool needs_arg = false;
    if (!parse_action(action_s, &action, &needs_arg)) {
        log_warn("Bind: unknown action '%s'", action_s);
        return false;
    }

    char* arg = NULL;
    if (needs_arg) {
        if (!args || *args == '\0') {
            log_warn("Bind: action '%s' needs an argument", action_s);
            return false;
        }

        arg = strdup(args);
        if (!arg) return false;
    } else if (args && *args != '\0') {
        log_warn("Bind: action '%s' ignores extra args", action_s);
    }

    return add_bind(mods, key, action, arg);
}

static bool parse_bind(const char* value) {
    char* copy = strdup(value);
    if (!copy) return false;

    bool ok = parse_bind_fields(copy);
    free(copy);
    return ok;
}

static void build_binds(void) {
    static const struct KeyDef builtin_binds[] = {CFG_KEYBINDS};
    for (size_t i = 0; i < ARRAY_LEN(builtin_binds); i++) {
        if (has_bind(builtin_binds[i].mods, builtin_binds[i].key)) continue;
        add_bind(
            builtin_binds[i].mods, builtin_binds[i].key,
            builtin_binds[i].action, NULL
        );
    }

    static const struct {
        xkb_keysym_t key;
        char** cmd;
    } spawn_slots[] = {
        {XKB_KEY_Return, &config.cmd_terminal},
        {    XKB_KEY_F1,       &config.cmd_f1},
        {    XKB_KEY_F2,       &config.cmd_f2},
        {    XKB_KEY_F3,       &config.cmd_f3},
        {    XKB_KEY_F4,       &config.cmd_f4},
        {    XKB_KEY_F5,       &config.cmd_f5},
        {    XKB_KEY_F6,       &config.cmd_f6},
        {    XKB_KEY_F7,       &config.cmd_f7},
        {    XKB_KEY_F8,       &config.cmd_f8},
        {    XKB_KEY_F9,       &config.cmd_f9},
        {   XKB_KEY_F10,      &config.cmd_f10},
    };

    for (size_t i = 0; i < ARRAY_LEN(spawn_slots); i++) {
        if (has_bind(CFG_MOD_SUPER, spawn_slots[i].key)) continue;

        const char* cmd = *spawn_slots[i].cmd;
        if (!cmd || *cmd == '\0') continue;

        char* dup = strdup(cmd);
        if (!dup) continue;

        add_bind(CFG_MOD_SUPER, spawn_slots[i].key, ACTION_SPAWN_SHELL, dup);
    }
}

static void parse_permission_rule(const char* value) {
    permission_spec_count++;

    char* copy = strdup(value);
    if (copy == NULL) {
        log_warn("OOM parsing permission rule");
        return;
    }

    char* cur = copy;
    char* id = strsep(&cur, ",");
    char* type = strsep(&cur, ",");
    char* mode = cur;

    if (id == NULL || type == NULL || mode == NULL) {
        log_warn("Bad permission rule '%s' (want ID,TYPE,MODE)", value);
        free(copy);
        return;
    }

    id = ns_trim(id);
    type = ns_trim(type);
    mode = ns_trim(mode);

    if (id[0] == '\0' || type[0] == '\0' || mode[0] == '\0') {
        log_warn("Bad permission rule '%s' (empty field)", value);
        free(copy);
        return;
    }

    if (!security_permission_set(id, type, mode))
        log_warn("Bad permission rule '%s'", value);
    else
        permission_rule_count++;

    free(copy);
}

static void apply_default_permission_rules(void) {
    static const char* const defaults[] = {CFG_SECURITY_DEFAULT_RULES};
    for (size_t i = 0; i < ARRAY_LEN(defaults); i++)
        parse_permission_rule(defaults[i]);
}

static void
parse_key(const char* key, const char* value, bool* seen_window_rule) {
    for (size_t i = 0; i < ARRAY_LEN(string_keys); i++) {
        if (strcmp(key, string_keys[i].key) != 0) continue;
        if (!set_string(string_keys[i].field, value))
            log_warn("OOM setting '%s'", key);

        return;
    }

    for (size_t i = 0; i < ARRAY_LEN(int_keys); i++) {
        if (strcmp(key, int_keys[i].key) != 0) continue;
        long l = 0;
        if (parse_int_in_range(
                key, value, int_keys[i].min, int_keys[i].max, &l
            ))
            *int_keys[i].field = (int)l;

        return;
    }

    for (size_t i = 0; i < ARRAY_LEN(bool_keys); i++) {
        if (strcmp(key, bool_keys[i].key) != 0) continue;
        parse_bool(key, value, bool_keys[i].field);
        return;
    }

    for (size_t i = 0; i < ARRAY_LEN(float_keys); i++) {
        if (strcmp(key, float_keys[i].key) != 0) continue;
        float f = 0;
        if (ns_parse_float(value, &f) && float_keys[i].validate(f, &f))
            *float_keys[i].field = f;
        else
            log_warn("Bad %s '%s'", key, value);

        return;
    }

    if (strcmp(key, "default_layout") == 0) {
        enum Layout layout = LAYOUT_VERTICAL_TILE;
        if (ns_parse_layout_name(value, &layout))
            config.default_layout = layout;
        else
            log_warn("Bad default_layout '%s'", value);
    } else if (strcmp(key, "window_rule") == 0) {
        if (!*seen_window_rule) {
            clear_window_rules();
            *seen_window_rule = true;
        }

        if (*value != '\0') append_window_rule(value);
    } else if (strcmp(key, "permission") == 0) {
        parse_permission_rule(value);
    } else if (strcmp(key, "space_rule") == 0) {
        if (*value != '\0') append_space_rule(value);
    } else if (strcmp(key, "bind") == 0) {
        parse_bind(value);
    } else {
        log_warn("Unknown key '%s'", key);
    }
}

static bool set_config_path(const char* custom) {
    const char* base = custom;
    const char* suffix = "";

    if (!base) {
        base = getenv("XDG_CONFIG_HOME");
        suffix = "/nullspace/config";

        if (!base || base[0] != '/') {
            base = getenv("HOME");
            suffix = "/.config/nullspace/config";
            if (!base || base[0] != '/') return false;
        }
    }

    int n = snprintf(config_file, sizeof(config_file), "%s%s", base, suffix);
    if (n < 0 || (size_t)n >= sizeof(config_file)) {
        config_file[0] = '\0'; // discard truncated paths
        return false;
    }

    return true;
}

static bool make_dir(const char* p) {
    if (mkdir(p, 0700) == 0) return true;

    int saved = errno;
    struct stat st;
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return true;

    errno = (saved == EEXIST) ? ENOTDIR : saved;
    return false;
}

static bool ensure_parent_dir(const char* path) {
    char tmp[PATH_MAX];
    if (strlcpy(tmp, path, sizeof(tmp)) >= sizeof(tmp)) {
        errno = ENAMETOOLONG;
        return false;
    }

    char* slash = strrchr(tmp, '/');
    if (!slash || slash == tmp) return true;
    *slash = '\0';

    for (char* p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (!make_dir(tmp)) return false;
        *p = '/';
    }

    return make_dir(tmp);
}

static bool write_default_config(const char* path) {
    if (!ensure_parent_dir(path)) {
        log_warn("Cannot create directory for '%s': %s", path, strerror(errno));
        return false;
    }

    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (errno != EEXIST) log_warn("open('%s'): %s", path, strerror(errno));
        return false;
    }

    errno = 0;
    bool ok = true;

    ok = ok && w_str(fd, "# nullspace configuration\n\n");

    ok = ok
      && w_kv_str(fd, "default_layout", ns_layout_name(config.default_layout));
    ok = ok && w_kv_long(fd, "gaps", config.gaps);
    ok = ok && w_kv_long(fd, "cursor_size", config.cursor_size);
    ok = ok && w_kv_str(fd, "cursor_theme", config.cursor_theme);
    ok = ok && w_kv_bool(fd, "smart_gaps", config.smart_gaps);
    ok = ok && w_kv_long(fd, "nmasters", config.nmasters);
    ok = ok && w_kv_long(fd, "border_width", config.border_width);
    ok = ok && w_kv_long(fd, "corner_radius", config.corner_radius);
    ok = ok && w_kv_long(fd, "slider_height", config.slider_height);
    ok = ok && w_kv_float(fd, "mfact", (double)config.mfact, 3);
    ok = ok && w_kv_bool(fd, "blur_window", config.blur.window);
    ok = ok && w_kv_bool(fd, "blur_wallpaper", config.blur.wallpaper);
    ok = ok && w_kv_bool(fd, "center_overspread", config.center_overspread);
    ok = ok
      && w_kv_bool(
             fd, "center_when_single_stack", config.center_when_single_stack
      );

    ok = ok && w_str(fd, "\n");

    ok = ok && w_kv_str(fd, "cmd_start", config.cmd_start);
    ok = ok && w_kv_str(fd, "cmd_terminal", config.cmd_terminal);
    ok = ok && w_kv_str(fd, "cmd_f1", config.cmd_f1);
    ok = ok && w_kv_str(fd, "cmd_f2", config.cmd_f2);
    ok = ok && w_kv_str(fd, "cmd_f3", config.cmd_f3);
    ok = ok && w_kv_str(fd, "cmd_f4", config.cmd_f4);
    ok = ok && w_kv_str(fd, "cmd_f5", config.cmd_f5);
    ok = ok && w_kv_str(fd, "cmd_f6", config.cmd_f6);
    ok = ok && w_kv_str(fd, "cmd_f7", config.cmd_f7);
    ok = ok && w_kv_str(fd, "cmd_f8", config.cmd_f8);
    ok = ok && w_kv_str(fd, "cmd_f9", config.cmd_f9);
    ok = ok && w_kv_str(fd, "cmd_f10", config.cmd_f10);

    ok = ok && w_str(fd, "\n");

    ok = ok && w_kv_str(fd, "deco_font", config.deco_font);
    ok = ok && w_kv_str(fd, "deco_color_active", config.deco_color_active);
    ok = ok && w_kv_str(fd, "deco_color_inactive", config.deco_color_inactive);
    ok = ok
      && w_kv_str(fd, "deco_color_font_active", config.deco_color_font_active);
    ok = ok
      && w_kv_str(
             fd, "deco_color_font_inactive", config.deco_color_font_inactive
      );
    ok = ok
      && w_kv_str(
             fd, "deco_color_button_active", config.deco_color_button_active
      );
    ok = ok
      && w_kv_str(
             fd, "deco_color_button_inactive", config.deco_color_button_inactive
      );
    ok = ok
      && w_kv_str(
             fd, "window_border_color_active", config.window_border_color_active
      );
    ok = ok
      && w_kv_str(
             fd, "window_border_color_inactive",
             config.window_border_color_inactive
      );

    ok = ok && w_str(fd, "\n");

    ok = ok && w_kv_bool(fd, "animations_enabled", config.animations.enabled);
    ok = ok && w_kv_long(fd, "animations_window", config.animations.window);
    ok = ok && w_kv_long(fd, "animations_space", config.animations.space);
    ok = ok && w_kv_long(fd, "animations_move", config.animations.move);
    ok = ok && w_kv_long(fd, "animations_open", config.animations.open);
    ok = ok && w_kv_long(fd, "animations_close", config.animations.close);

    ok = ok && w_str(fd, "\n");

    ok = ok
      && w_kv_bool(fd, "security_permissions", config.security_permissions);
    ok = ok && w_kv_str(fd, "permission", "*,*,ask");

    ok = ok && w_str(fd, "\n");

    ok = ok && w_kv_str(fd, "space_rule", "id:0,layout:float");
    for (size_t i = 0; ok && i < config.window_rule_count; i++)
        ok = w_kv_str(fd, "window_rule", config.window_rules[i]);

    ok = ok && w_str(fd, "\n");

    ok = ok && w_kv_bool(fd, "focus_follow", config.focus_follow);
    ok = ok && w_kv_bool(fd, "focus_on_activate", config.focus_on_activate);

    ok = ok && w_str(fd, "\n");

    ok = ok && w_kv_str(fd, "kb_options", config.kb_options);
    ok = ok && w_kv_str(fd, "kb_layouts", config.kb_layouts);
    ok = ok && w_kv_long(fd, "kb_rate_hz", config.kb_rate_hz);
    ok = ok && w_kv_long(fd, "kb_delay_ms", config.kb_delay_ms);

    ok = ok && w_str(fd, "\n");
    ok = ok && w_kv_long(fd, "input_tap_state", config.input_tap_state);
    ok = ok
      && w_kv_long(fd, "input_natural_scroll", config.input_natural_scroll);

    ok = ok && w_kv_long(fd, "input_left_handed", config.input_left_handed);
    ok = ok
      && w_kv_long(fd, "input_middle_emulation", config.input_middle_emulation);

    ok = ok && w_kv_bool(fd, "input_touchscreen", config.input_touchscreen);
    ok = ok && w_kv_bool(fd, "input_gestures", config.input_gestures);
    ok = ok && w_kv_long(fd, "input_dwt", config.input_dwt);
    ok = ok && w_kv_long(fd, "input_drag", config.input_drag);
    ok = ok && w_kv_long(fd, "input_drag_lock", config.input_drag_lock);
    ok = ok
      && w_kv_long(
             fd, "input_three_finger_drag", config.input_three_finger_drag
      );

    ok = ok && w_kv_long(fd, "input_accel_profile", config.input_accel_profile);
    ok = ok
      && w_kv_float(
             fd, "input_accel_speed", (double)config.input_accel_speed, 3
      );

    ok = ok && w_kv_long(fd, "input_click_method", config.input_click_method);
    ok = ok && w_kv_long(fd, "input_scroll_method", config.input_scroll_method);

    ok = ok && w_str(fd, "\n");
    ok = ok && w_kv_str(fd, "wallpaper_path", config.wallpaper_path);
#ifdef XWAYLAND
    ok = ok && w_str(fd, "\n");
    ok = ok && w_kv_bool(fd, "xwayland", config.xwayland);
#endif

    static const char footer[] =
        "\n"
        "# bind = MODS,KEY,ACTION[,ARGS...]\n"
        "# MODS: NONE SUPER SHIFT CTRL ALT, combined with | or +\n"
        "# ACTION: spawn (takes shell command), close, focus_next,\n"
        "#         cycle_layout, exit, fullscreen, move, resize,\n"
        "#         space_0..space_9, move_to_space_0..move_to_space_9\n"
        "#\n"
        "# window_rule = key:value[,key:value...]\n"
        "# KEYS:  appid:<regex>  title:<regex>  space:<0-9>\n"
        "#        blur:<on|off>  border:<on|off>\n"
        "#\n"
        "# space_rule = id:<0-9>[,layout:<name>][,border:<on|off>]\n"
        "# LAYOUTS: vtile vgrid htile hrtile monocle hgrid float\n"
        "#\n"
        "# permission = ID,TYPE,MODE\n"
        "# ID:    /abs/path or *\n"
        "# TYPES: screencopy clipboard cursorpos keyboard\n"
        "# MODES: allow ask deny\n";

    ok = ok && write_all(fd, footer, sizeof(footer) - 1);

    int err = 0;
    if (!ok) err = errno ? errno : EIO;

    if (close(fd) < 0 && ok) {
        ok = false;
        err = errno;
    }

    if (!ok) {
        unlink(path);
        log_warn("Failed writing '%s': %s", path, strerror(err));
        return false;
    }

    log_info("Default config installed to '%s'", path);
    return true;
}

static FILE* open_config(const char* path, bool* missing) {
    *missing = false;

    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        if (errno == ENOENT)
            *missing = true;
        else
            log_warn("open('%s'): %s", path, strerror(errno));
        return NULL;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        log_warn("fstat('%s'): %s", path, strerror(errno));
        close(fd);
        return NULL;
    }

    const char* why = NULL;
    if (!S_ISREG(st.st_mode))
        why = "not a regular file";
    else if (st.st_size > CONFIG_MAX_BYTES)
        why = "exceeds maximum allowed size";

    if (why) {
        log_warn("Ignoring '%s': %s", path, why);
        close(fd);
        return NULL;
    }

    FILE* f = fdopen(fd, "r");
    if (!f) {
        log_warn("fdopen('%s'): %s", path, strerror(errno));
        close(fd);
        return NULL;
    }

    return f;
}

static void parse_config_file(FILE* f) {
    char* line = NULL;
    size_t cap = 0;
    bool seen_window_rule = false;

    while (getline(&line, &cap, f) >= 0) {
        line[strcspn(line, "\r\n")] = '\0';

        char* s = ns_trim(line);
        if (*s == '\0' || *s == '#') continue;

        char* eq = strchr(s, '=');
        if (!eq) {
            log_warn("Ignoring line without '=': %s", s);
            continue;
        }

        *eq = '\0';

        char* key = ns_trim(s);
        char* value = ns_trim(eq + 1);
        if (*key == '\0') continue;

        parse_key(key, value, &seen_window_rule);
    }

    free(line);
}

static void load_user_config(const char* path) {
    bool missing = false;
    FILE* f = open_config(path, &missing);

    if (f) {
        parse_config_file(f);
        if (ferror(f)) log_warn("Read error on '%s'", path);
        (void)fclose(f);

        log_info("Loaded '%s'", path);
        return;
    }

    if (missing && write_default_config(path)) {
        wrote_default = true;
        return;
    }

    log_info("Using built-in defaults");
}

void config_init(const char* path) {
    if (initialized) return;

    config = (struct Config){0};
    set_defaults();
    apply_default_permission_rules();
    initialized = true;

    if (set_config_path(path))
        load_user_config(config_file);
    else
        log_warn("Cannot determine config path (using built-in defaults)");

    build_binds();
    log_info(
        "Permissions %s",
        config.security_permissions ? "activated" : "deactivated"
    );

    if (permission_spec_count > 0) {
        log_info(
            "Permissions: %zu/%zu", permission_rule_count, permission_spec_count
        );
    }
}

void config_finish(void) {
    if (!initialized) return;

    clear_window_rules();
    clear_space_rules();

    for (size_t i = 0; i < ARRAY_LEN(string_keys); i++)
        free(*string_keys[i].field);

    for (size_t i = 0; i < config.bind_count; i++) free(config.binds[i].arg);
    free(config.binds);

    config = (struct Config){0};
    config_file[0] = '\0';
    permission_rule_count = permission_spec_count = 0;
    wrote_default = false;
    initialized = false;
}

bool config_default_was_written(void) { return wrote_default; }

bool config_persist_permission(
    const char* id, const char* type, const char* mode
) {
    if (id == NULL || type == NULL || mode == NULL) return false;
    if (id[0] == '\0' || type[0] == '\0' || mode[0] == '\0') return false;

    if (strcmp(id, "*") == 0) {
        log_warn("Refusing to persist wildcard permission rule");
        return false;
    }

    if (id[0] != '/') {
        log_warn("Refusing to persist non-absolute id: '%s'", id);
        return false;
    }

    if (strpbrk(id, "\n\r") != NULL) {
        log_warn("Refusing to persist rule with newline in id");
        return false;
    }

    size_t ilen = strlen(id);
    if (isspace((unsigned char)id[0]) || isspace((unsigned char)id[ilen - 1])) {
        log_warn(
            "Refusing to persist rule with leading/trailing whitespace in ID"
        );

        return false;
    }

    if (config_file[0] == '\0') {
        log_warn("Cannot resolve config path for persistence");
        return false;
    }

    int fd = open(config_file, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        log_warn("open('%s'): %s", config_file, strerror(errno));
        return false;
    }

    bool ok = w_str(fd, "\n# AUTO-ADDED\npermission = ") && w_str(fd, id)
           && w_str(fd, ",") && w_str(fd, type) && w_str(fd, ",")
           && w_str(fd, mode) && w_str(fd, "\n");

    if (!ok) log_warn("write('%s'): %s", config_file, strerror(errno));
    close(fd);

    if (ok) log_info("Persisted permission: %s,%s,%s", id, type, mode);
    return ok;
}
