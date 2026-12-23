/* Common boundaries for POSIX paths and single-line display text. */
#ifndef XBOING_CHECKED_INPUT_H
#define XBOING_CHECKED_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Keep complete UTF-8 sequences together, including continuation bytes that
 * look like C1 controls in isolation. Reject malformed and overlong encodings. */
static inline size_t printable_width(const char *s, size_t remaining)
{
    if (!remaining)
        return 0;
    const unsigned char *p = (const unsigned char *)s;
    if (p[0] < 0x80)
        return p[0] >= 0x20 && p[0] != 0x7f ? 1 : 0;
    if (p[0] < 0xc2 || p[0] > 0xf4)
        return 0;
    size_t width = p[0] < 0xe0 ? 2 : (p[0] < 0xf0 ? 3 : 4);
    if (width > remaining)
        return 0;
    unsigned int code = p[0] & (0x7fu >> width);
    for (size_t i = 1; i < width; ++i)
    {
        if ((p[i] & 0xc0) != 0x80)
            return 0;
        code = (code << 6) | (p[i] & 0x3fu);
    }
    if (code < 0xa0 || (width == 3 && code < 0x800) || (width == 4 && code < 0x10000) ||
        (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff)
        return 0;
    /* Unicode line separators and bidirectional controls can rearrange a
     * terminal row. Keep the actual letters of right-to-left scripts. */
    if (code == 0x061c || code == 0x200e || code == 0x200f || (code >= 0x2028 && code <= 0x202e) ||
        (code >= 0x2066 && code <= 0x2069))
        return 0;
    return width;
}

/* May compact in place. Never emit half a character at the size limit. */
static inline const char *single_line_copy(char *dst, size_t size, const char *src)
{
    size_t used = 0;
    if (size == 0)
        return "";
    size_t remaining = strlen(src);
    while (remaining)
    {
        size_t width = printable_width(src, remaining);
        if (!width)
        {
            ++src;
            --remaining;
            continue;
        }
        if (width >= size - used)
            break;
        remaining -= width;
        for (size_t i = 0; i < width; ++i)
            dst[used++] = *src++;
    }
    dst[used] = '\0';
    return dst;
}

/* Terminal output must remain single-line even for data from older files. */
static inline size_t print_single_line(FILE *stream, const char *text)
{
    size_t bytes = 0;
    size_t remaining = strlen(text);
    while (remaining)
    {
        size_t width = printable_width(text, remaining);
        if (width)
            bytes += fwrite(text, 1, width, stream);
        else
            width = 1;
        text += width;
        remaining -= width;
    }
    return bytes;
}

/* A path must be used verbatim or rejected. Never remove bytes or silently
 * shorten a path: that could select a different file. Keep ./ for dev trees. */
static inline bool checked_path_copy(char *dst, size_t size, const char *src)
{
    if (!size)
        return false;
    dst[0] = '\0';
    if (!src || !*src)
        return false;
    size_t length = strlen(src);
    if (length >= size)
        return false;
    size_t used = 0;
    bool component_start = true;
    while (used < length)
    {
        const char *p = src + used;
        if (component_start && strcspn(p, "/") == 2 && strncmp(p, "..", 2) == 0)
            return false;
        component_start = *p == '/';
        size_t width = printable_width(p, length - used);
        if (width == 0)
            return false;
        used += width;
    }
    /* Publish only a complete validated path, never a usable prefix. */
    for (size_t i = 0; i < length; ++i)
        dst[i] = src[i];
    dst[length] = '\0';
    return true;
}

static inline bool safe_leaf(const char *name)
{
    return name && *name && !strchr(name, '/') && strcmp(name, ".") && strcmp(name, "..");
}

static inline bool checked_child_path(char *dst, size_t size, const char *dir, const char *leaf)
{
    if (!safe_leaf(leaf) || !checked_path_copy(dst, size, dir))
        return false;
    size_t n = strlen(dst);
    if (size - n < 2)
        return false;
    dst[n++] = '/';
    return checked_path_copy(dst + n, size - n, leaf);
}

#endif
