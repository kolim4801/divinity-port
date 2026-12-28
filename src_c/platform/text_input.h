/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_PLATFORM_TEXT_INPUT_H
#define DIV_PLATFORM_TEXT_INPUT_H

#include <string.h>

/* Copy complete UTF-8 sequences, reading at most cap - 1 source bytes. */
static inline size_t div_text_input_copy(char *dst, size_t cap, const char *src)
{
    if (!cap) return 0;
    size_t len = 0;
    while (len < cap - 1u && src[len]) {
        unsigned char lead = (unsigned char)src[len];
        size_t width = lead < 0x80u ? 1u : lead < 0xE0u ? 2u : lead < 0xF0u ? 3u : 4u;
        if ((lead >= 0x80u && lead < 0xC2u) || lead > 0xF4u || width > cap - 1u - len) break;
        size_t i = 1u;
        for (; i < width; ++i) {
            unsigned char byte = (unsigned char)src[len + i];
            if (byte < 0x80u || byte > 0xBFu) break;
            if (i == 1u && ((lead == 0xE0u && byte < 0xA0u) || (lead == 0xEDu && byte > 0x9Fu) ||
                            (lead == 0xF0u && byte < 0x90u) || (lead == 0xF4u && byte > 0x8Fu))) break;
        }
        if (i != width) break;
        len += width;
    }
    memcpy(dst, src, len);
    memset(dst + len, 0, cap - len);
    return len;
}

#endif
