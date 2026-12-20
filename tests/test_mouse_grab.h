#ifndef TEST_MOUSE_GRAB_H
#define TEST_MOUSE_GRAB_H

#include "sdl2_renderer.h"

/* X11 applies a pending grab when the window receives input focus. */
static inline bool wait_for_mouse_grab(const sdl2_renderer_t *renderer)
{
    for (int i = 0; i < 100 && !sdl2_renderer_is_mouse_grabbed(renderer); ++i)
    {
        SDL_PumpEvents();
        SDL_Delay(10);
    }
    return sdl2_renderer_is_mouse_grabbed(renderer);
}

#endif
