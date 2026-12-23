#ifndef XBOING_SDL2_TEXTURE_INTERNAL_H
#define XBOING_SDL2_TEXTURE_INTERNAL_H

#include "sdl2_texture.h"

#include <stdbool.h>
#include <stddef.h>

/* For PNGs found by the directory scanner. key_buf needs SDL2T_MAX_KEY_LEN + 1 bytes. */
bool texture_key_from_path(const char *path, size_t capacity, size_t base_dir_len, char *key_buf);

#endif
