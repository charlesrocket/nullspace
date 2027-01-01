#pragma once

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <nullspace/layouts.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

static const char B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static inline size_t b64_len(size_t n) {
    size_t groups = n / 3 + (n % 3 != 0);
    return groups > SIZE_MAX / 4 ? SIZE_MAX : groups * 4;
}

static inline bool set_nosigpipe(int fd) {
    const int val = 1;
    return setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &val, sizeof(val)) == 0;
}

static inline bool ns_parse_int(const char* s, long* out) {
    if (!s || !*s) return false;
    char* end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return false;
    *out = v;
    return true;
}

static inline bool ns_parse_float(const char* s, float* out) {
    if (!s || !*s) return false;
    char* end = NULL;
    errno = 0;
    float v = strtof(s, &end);
    if (errno != 0 || end == s || *end != '\0' || !isfinite(v)) return false;
    *out = v;
    return true;
}

static inline char* ns_trim(char* s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char* end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) end--;
    *end = '\0';
    return s;
}

static inline const char* ns_layout_name(enum Layout l) {
    static const struct {
        enum Layout id;
        const char* name;
    } t[] = {
#define NS_LAYOUT_ROW(id, label, desc) {id, label},
        LAYOUTS_TABLE(NS_LAYOUT_ROW)
#undef NS_LAYOUT_ROW
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (t[i].id == l) return t[i].name;
    }
    return "?";
}

static inline bool ns_parse_layout_name(const char* s, enum Layout* out) {
    static const struct {
        enum Layout id;
        const char* name;
    } t[] = {
#define NS_LAYOUT_ROW(id, label, desc) {id, label},
        LAYOUTS_TABLE(NS_LAYOUT_ROW)
#undef NS_LAYOUT_ROW
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (s && !strcmp(s, t[i].name)) {
            *out = t[i].id;
            return true;
        }
    }
    return false;
}

static inline unsigned int ns_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return (unsigned int)(c - '0');
    if (c >= 'a' && c <= 'f') return (unsigned int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (unsigned int)(c - 'A' + 10);
    return 0u;
}

// '#RRGGBB'/ '#RRGGBBAA' straight-alpha
static inline bool ns_parse_hex_color(const char* s, float out[4]) {
    if (s == NULL || out == NULL || s[0] != '#') return false;

    const char* p = s + 1;
    const size_t len = strlen(p);
    if (len != 6 && len != 8) return false;

    for (size_t i = 0; i < len; i++) {
        char c = p[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')
               || (c >= 'A' && c <= 'F');

        if (!ok) return false;
    }

    out[0] = (float)(ns_hex_nibble(p[0]) * 16u + ns_hex_nibble(p[1])) / 255.0f;
    out[1] = (float)(ns_hex_nibble(p[2]) * 16u + ns_hex_nibble(p[3])) / 255.0f;
    out[2] = (float)(ns_hex_nibble(p[4]) * 16u + ns_hex_nibble(p[5])) / 255.0f;
    out[3] =
        (len == 8)
            ? (float)(ns_hex_nibble(p[6]) * 16u + ns_hex_nibble(p[7])) / 255.0f
            : 1.0f;

    return true;
}

static inline bool ns_color_equal(const float a[4], const float b[4]) {
    for (int i = 0; i < 4; ++i) {
        union {
            float f;
            uint32_t u;
        } ua = {.f = a[i]};

        union {
            float f;
            uint32_t u;
        } ub = {.f = b[i]};

        if (ua.u != ub.u) return false;
    }

    return true;
}

static inline bool ns_is_bidi_control(const unsigned char* p) {
    if (p[0] == 0xD8 && p[1] == 0x9C) return true; // U+061C

    if (p[0] == 0xE2) {
        if (p[1] == 0x80) {
            unsigned char c = p[2];
            return c == 0x8E || c == 0x8F || (c >= 0xAA && c <= 0xAE);
        }

        if (p[1] == 0x81) {
            unsigned char c = p[2];
            return c >= 0xA6 && c <= 0xA9;
        }
    }

    return false;
}

static inline bool ns_is_invisible_control(const unsigned char* p) {
    // U+00AD
    if (p[0] == 0xC2 && p[1] == 0xAD) return true;

    // 3-byte invisible formatting characters
    if (p[0] == 0xE2) {
        if (p[1] == 0x80) {
            unsigned char c = p[2];
            return c == 0x8B || c == 0x8C || c == 0x8D || c == 0xA8
                || c == 0xA9;
        }

        if (p[1] == 0x81) {
            unsigned char c = p[2];
            return c == 0xA0 || (c >= 0xA1 && c <= 0xA4);
        }
    }

    // 3-byte in the EF XX XX range
    if (p[0] == 0xEF) {
        // U+FEFF BOM
        if (p[1] == 0xBB && p[2] == 0xBF) return true;
        // U+FE00..U+FE0F variation selectors
        if (p[1] == 0xB8 && p[2] >= 0x80 && p[2] <= 0x8F) return true;
        // U+FDD0..U+FDEF noncharacters
        if (p[1] == 0xB7 && p[2] >= 0x90 && p[2] <= 0xAF) return true;
        // U+FFFE / U+FFFF noncharacters
        if (p[1] == 0xBF && (p[2] == 0xBE || p[2] == 0xBF)) return true;
    }

    // 4-byte tag characters U+E0000..U+E007F -> F3 A0 80/81 XX
    if (p[0] == 0xF3 && p[1] == 0xA0 && (p[2] == 0x80 || p[2] == 0x81))
        return true;

    return false;
}

static inline void
ns_copy_sanitized(char* dst, size_t dstlen, const char* src) {
    if (dstlen == 0) return;
    size_t i = 0;

    while (*src != '\0' && i + 1 < dstlen) {
        const unsigned char* p = (const unsigned char*)src;
        size_t seq_len = 0;

        if (p[0] < 0x80) {
            seq_len = 1;
        } else if (p[0] >= 0xC2 && p[0] <= 0xDF) {
            // C0/C1, anything below C2 is invalid.
            if (p[1] == '\0' || (p[1] & 0xC0) != 0x80) {
                dst[i++] = '?';
                src++;
                continue;
            }

            seq_len = 2;
        } else if (p[0] >= 0xE0 && p[0] <= 0xEF) {
            if (p[1] == '\0' || (p[1] & 0xC0) != 0x80) {
                dst[i++] = '?';
                src++;
                continue;
            }

            // E0 80..9F and ED A0..BF.
            if (p[0] == 0xE0 && p[1] < 0xA0) {
                dst[i++] = '?';
                src++;
                continue;
            }

            if (p[0] == 0xED && p[1] >= 0xA0) {
                dst[i++] = '?';
                src++;
                continue;
            }

            if (p[2] == '\0' || (p[2] & 0xC0) != 0x80) {
                dst[i++] = '?';
                src++;
                continue;
            }

            seq_len = 3;
        } else if (p[0] >= 0xF0 && p[0] <= 0xF4) {
            if (p[1] == '\0' || (p[1] & 0xC0) != 0x80) {
                dst[i++] = '?';
                src++;
                continue;
            }

            // F0 80..8F and beyond U+10FFFF (F4 90..BF).
            if (p[0] == 0xF0 && p[1] < 0x90) {
                dst[i++] = '?';
                src++;
                continue;
            }

            if (p[0] == 0xF4 && p[1] >= 0x90) {
                dst[i++] = '?';
                src++;
                continue;
            }

            if (p[2] == '\0' || (p[2] & 0xC0) != 0x80) {
                dst[i++] = '?';
                src++;
                continue;
            }

            if (p[3] == '\0' || (p[3] & 0xC0) != 0x80) {
                dst[i++] = '?';
                src++;
                continue;
            }
            seq_len = 4;
        } else {
            // Stray continuation byte (80..BF), C0/C1, F5..FF.
            dst[i++] = '?';
            src++;
            continue;
        }

        // Drop bidi controls and invisible formatting
        if (ns_is_bidi_control(p) || ns_is_invisible_control(p)) {
            src += seq_len;
            continue;
        }

        // C1 controls: U+0080..U+009F -> C2 80..C2 9F
        // (Includes CSI U+009B, NEL U+0085, etc)
        if (p[0] == 0xC2 && p[1] >= 0x80 && p[1] <= 0x9F) {
            dst[i++] = '?';
            src += 2;
            continue;
        }

        // C0 controls and DEL (single-byte only)
        if (seq_len == 1 && (p[0] < 0x20 || p[0] == 0x7F)) {
            dst[i++] = '?';
            src++;
            continue;
        }

        if (i + seq_len < dstlen) {
            memcpy(dst + i, p, seq_len);
            i += seq_len;
            src += seq_len;
        } else {
            break; // not enough room for sequence + NUL
        }
    }

    dst[i] = '\0';
}
