/*
 * test_attract_screenshots.c — Visual regression: direct vs C-key transitions.
 *
 * Captures each attract screen entered two ways:
 *   1. Direct sdl2_state_transition (canonical enter path)
 *   2. C-key from the prior screen (user fast-forward)
 *
 * Saves BMP pairs to .tmp/ and compares pixel-by-pixel.  Differences
 * prove that the C-key path leaves the screen in a different visual
 * state than the direct path — a structural initialization bug.
 *
 * Uses SDL_VIDEODRIVER=offscreen for pixel rendering.
 * Uses -nosound to avoid SDL_mixer teardown crash with dummy audio.
 */

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <sys/stat.h>

#include <SDL2/SDL.h>
#include <cmocka.h>

#include "game_context.h"
#include "game_init.h"
#include "game_input.h"
#include "sdl2_input.h"
#include "sdl2_loop.h"
#include "sdl2_renderer.h"
#include "sdl2_state.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

static void inject_key(game_ctx_t *ctx, SDL_Scancode sc)
{
    sdl2_input_begin_frame(ctx->input);
    SDL_Event e = {0};
    e.type = SDL_KEYDOWN;
    e.key.keysym.scancode = sc;
    e.key.keysym.mod = KMOD_NONE;
    e.key.repeat = 0;
    sdl2_input_process_event(ctx->input, &e);
}

static void advance_ticks(game_ctx_t *ctx, int count)
{
    for (int i = 0; i < count; i++)
    {
        sdl2_input_begin_frame(ctx->input);
        sdl2_loop_update(ctx->loop, 8);
    }
}

#define STABILIZE_TICKS 100

static void stabilize_screen(game_ctx_t *ctx)
{
    /* The preview chooses a random level on its first update. Both entry
     * paths must render the same level before comparing their pixels. */
    srand(42);
    advance_ticks(ctx, STABILIZE_TICKS);
}

/* The caller owns the returned surface. SDL reads the full renderer output,
 * which can be larger than the game's logical resolution. */
static SDL_Surface *capture_and_save(const game_ctx_t *ctx, const char *bmp_path)
{
    SDL_Renderer *r = sdl2_renderer_get(ctx->renderer);
    assert_non_null(r);
    int w, h;
    int size_rc = SDL_GetRendererOutputSize(r, &w, &h);
    assert_int_equal(size_rc, 0);

    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    assert_non_null(surf);
    int rc = SDL_RenderReadPixels(r, NULL, SDL_PIXELFORMAT_RGBA32, surf->pixels, surf->pitch);
    if (rc != 0)
    {
        SDL_FreeSurface(surf);
        fail_msg("SDL_RenderReadPixels failed: %s", SDL_GetError());
    }

    if (bmp_path)
    {
        int save_rc = SDL_SaveBMP(surf, bmp_path);
        if (save_rc != 0)
            fprintf(stderr, "WARNING: SDL_SaveBMP(%s) failed: %s\n", bmp_path, SDL_GetError());
    }

    return surf;
}

static double compare_framebuffers(const SDL_Surface *a, const SDL_Surface *b)
{
    assert_int_equal(a->w, b->w);
    assert_int_equal(a->h, b->h);
    int total = a->w * a->h;
    if (total == 0)
    {
        return 1.0;
    }
    int matching = 0;
    for (int y = 0; y < a->h; y++)
    {
        const uint8_t *ra = (const uint8_t *)a->pixels + y * a->pitch;
        const uint8_t *rb = (const uint8_t *)b->pixels + y * b->pitch;
        for (int x = 0; x < a->w; x++)
        {
            int off = x * 4;
            if (ra[off] == rb[off] && ra[off + 1] == rb[off + 1] && ra[off + 2] == rb[off + 2])
            {
                matching++;
            }
        }
    }
    return (double)matching / (double)total;
}

/* =========================================================================
 * Shared game context
 * ========================================================================= */

static game_ctx_t *g_ctx;

static int group_setup(void **vstate)
{
    char arg0[] = "xboing_test";
    char arg1[] = "-nosound";
    char *argv[] = {arg0, arg1, NULL};
    g_ctx = game_create(2, argv);
    assert_non_null(g_ctx);
    mkdir(".tmp", 0700);
    sdl2_state_transition(g_ctx->state, SDL2ST_PRESENTS);
    *vstate = g_ctx;
    return 0;
}

static int group_teardown(void **vstate)
{
    (void)vstate;
    game_destroy(g_ctx);
    g_ctx = NULL;
    return 0;
}

/* =========================================================================
 * Screen definitions — C-key cycle order per game_input.c
 * ========================================================================= */

typedef struct
{
    sdl2_state_mode_t prior;
    sdl2_state_mode_t target;
    const char *label;
} screen_pair_t;

static const screen_pair_t attract_screens[] = {
    {SDL2ST_INTRO, SDL2ST_INSTRUCT, "instruct"},  {SDL2ST_INSTRUCT, SDL2ST_DEMO, "demo"},
    {SDL2ST_DEMO, SDL2ST_KEYS, "keys"},           {SDL2ST_KEYS, SDL2ST_KEYSEDIT, "keysedit"},
    {SDL2ST_KEYSEDIT, SDL2ST_PREVIEW, "preview"}, {SDL2ST_PREVIEW, SDL2ST_HIGHSCORE, "highscore"},
};

#define NUM_SCREENS (sizeof(attract_screens) / sizeof(attract_screens[0]))

/* CMocka runs teardown even when a later capture or comparison asserts. */
static SDL_Surface *direct_fbs[NUM_SCREENS];
static SDL_Surface *ckey_fbs[NUM_SCREENS];

static int release_captures(void **state)
{
    (void)state;
    for (size_t i = 0; i < NUM_SCREENS; i++)
    {
        SDL_FreeSurface(direct_fbs[i]);
        SDL_FreeSurface(ckey_fbs[i]);
        direct_fbs[i] = NULL;
        ckey_fbs[i] = NULL;
    }
    return 0;
}

/* =========================================================================
 * Test: compare direct vs C-key entry for every attract screen
 *
 * Captures 12 screenshots (6 direct, 6 C-key) and reports pixel
 * similarity.  Screens with >5% pixel difference FAIL.
 * ========================================================================= */

static void test_all_screens(void **vstate)
{
    (void)vstate;
    game_ctx_t *ctx = g_ctx;
    int failures = 0;

    /* Phase 1: capture direct-entry screenshots */
    for (size_t i = 0; i < NUM_SCREENS; i++)
    {
        char path[128];
        snprintf(path, sizeof(path), ".tmp/direct_%s.bmp", attract_screens[i].label);
        sdl2_state_transition(ctx->state, attract_screens[i].target);
        stabilize_screen(ctx);
        direct_fbs[i] = capture_and_save(ctx, path);
    }

    /* Phase 2: capture C-key screenshots */
    for (size_t i = 0; i < NUM_SCREENS; i++)
    {
        char path[128];
        snprintf(path, sizeof(path), ".tmp/ckey_%s.bmp", attract_screens[i].label);
        sdl2_state_transition(ctx->state, attract_screens[i].prior);
        advance_ticks(ctx, 5);
        inject_key(ctx, SDL_SCANCODE_C);
        game_input_global(ctx);

        if (sdl2_state_current(ctx->state) != attract_screens[i].target)
        {
            fprintf(stderr, "FAIL %s: C-key from %d did not reach %d (got %d)\n",
                    attract_screens[i].label, attract_screens[i].prior, attract_screens[i].target,
                    sdl2_state_current(ctx->state));
            failures++;
            continue;
        }

        stabilize_screen(ctx);
        ckey_fbs[i] = capture_and_save(ctx, path);
    }

    /* Phase 3: compare and report */
    fprintf(stderr, "\n--- Direct vs C-key similarity ---\n");
    for (size_t i = 0; i < NUM_SCREENS; i++)
    {
        if (!ckey_fbs[i])
        {
            fprintf(stderr, "  %-12s  SKIP (transition failed)\n", attract_screens[i].label);
            continue;
        }
        double sim = compare_framebuffers(direct_fbs[i], ckey_fbs[i]);
        const char *verdict = sim > 0.95 ? "PASS" : "FAIL";
        fprintf(stderr, "  %-12s  %.1f%% match  %s\n", attract_screens[i].label, sim * 100.0,
                verdict);
        if (sim <= 0.95)
        {
            failures++;
        }
    }

    if (failures > 0)
    {
        fprintf(stderr, "\n%d screen(s) differ.  Inspect .tmp/direct_*.bmp vs .tmp/ckey_*.bmp\n",
                failures);
    }
    assert_int_equal(failures, 0);
}

static void test_capture_dialogue(void **vstate)
{
    (void)vstate;
    game_ctx_t *ctx = g_ctx;

    sdl2_state_transition(ctx->state, SDL2ST_INTRO);
    advance_ticks(ctx, 50);

    inject_key(ctx, SDL_SCANCODE_Q);
    game_input_global(ctx);
    assert_int_equal(sdl2_state_current(ctx->state), SDL2ST_DIALOGUE);

    advance_ticks(ctx, 5);
    SDL_Surface *dialogue = capture_and_save(ctx, ".tmp/dialogue_q.bmp");
    SDL_FreeSurface(dialogue);
    fprintf(stderr, "Captured .tmp/dialogue_q.bmp\n");
}

/* =========================================================================
 * Runner
 * ========================================================================= */

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_teardown(test_all_screens, release_captures),
        cmocka_unit_test(test_capture_dialogue),
    };
    return cmocka_run_group_tests(tests, group_setup, group_teardown);
}
