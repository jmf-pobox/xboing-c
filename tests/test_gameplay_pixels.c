/* Compare production draw calls at 1:1 scale with live X11 captures from
 * tools/capture_gameplay.c. No display size, timing or font assumptions. */
#include <SDL2/SDL_image.h>
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <cmocka.h>

#include "ball_system.h"
#include "block_system.h"
#include "eyedude_system.h"
#include "game_callbacks.h"
#include "game_init.h"
#include "game_render.h"
#include "game_rules.h"
#include "gun_system.h"
#include "message_system.h"
#include "paddle_system.h"
#include "sdl2_audio.h"
#include "sdl2_loop.h"
#include "sdl2_renderer.h"
#include "sdl2_state.h"
#include "sfx_system.h"

static int setup(void **state)
{
    char prog[] = "test_gameplay_pixels";
    char *argv[] = {prog, NULL};
    game_ctx_t *ctx = game_create(1, argv);
    assert_non_null(ctx);
    *state = ctx;
    sdl2_state_transition(ctx->state, SDL2ST_GAME);
    assert_int_equal(sdl2_state_current(ctx->state), SDL2ST_GAME);
    block_system_clear_all(ctx->block);
    ball_system_clear_all(ctx->ball);
    assert_non_null(ctx->audio);
    sdl2_audio_log_clear(ctx->audio);
    SDL_Renderer *r = sdl2_renderer_get(ctx->renderer);
    SDL_Texture *target = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                                            SDL2R_LOGICAL_WIDTH, SDL2R_LOGICAL_HEIGHT);
    assert_non_null(target);
    assert_int_equal(SDL_SetRenderTarget(r, target), 0);
    return 0;
}

static int teardown(void **state)
{
    game_ctx_t *ctx = *state;
    SDL_Renderer *r = sdl2_renderer_get(ctx->renderer);
    SDL_Texture *target = SDL_GetRenderTarget(r);
    SDL_SetRenderTarget(r, NULL);
    SDL_DestroyTexture(target);
    game_destroy(ctx);
    return 0;
}

static void clear(const game_ctx_t *ctx)
{
    SDL_Renderer *r = sdl2_renderer_get(ctx->renderer);
    SDL_SetRenderDrawColor(r, 16, 16, 32, 255);
    assert_int_equal(SDL_RenderClear(r), 0);
}

static void compare(const game_ctx_t *ctx, const char *name, int tick, int x, int y, int w, int h)
{
    char path[128];
    snprintf(path, sizeof(path), "tests/golden/original/gameplay/%s-%d.png", name, tick);
    SDL_Surface *png = IMG_Load(path);
    assert_non_null(png);
    SDL_Surface *expected = SDL_ConvertSurfaceFormat(png, SDL_PIXELFORMAT_RGB24, 0);
    SDL_FreeSurface(png);
    assert_non_null(expected);
    assert_int_equal(expected->w, w);
    assert_int_equal(expected->h, h);
    SDL_Rect crop = {SFX_WINDOW_X + x, SFX_WINDOW_Y + y, w, h};
    SDL_Surface *actual = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
    assert_non_null(actual);
    assert_int_equal(SDL_RenderReadPixels(sdl2_renderer_get(ctx->renderer), &crop,
                                          SDL_PIXELFORMAT_RGB24, actual->pixels, actual->pitch),
                     0);
    int different = 0;
    for (int row = 0; row < h; row++)
    {
        const Uint8 *a = (const Uint8 *)actual->pixels + row * actual->pitch;
        const Uint8 *b = (const Uint8 *)expected->pixels + row * expected->pitch;
        for (int col = 0; col < w; col++)
            different += memcmp(a + col * 3, b + col * 3, 3) != 0;
    }
    print_message("%s: %d differing pixels\n", path, different);
    if (getenv("XBOING_CAPTURE_GAMEPLAY"))
    {
        assert_true(mkdir(".tmp", 0700) == 0 || errno == EEXIST);
        assert_true(mkdir(".tmp/visual-check", 0700) == 0 || errno == EEXIST);
        assert_true(mkdir(".tmp/visual-check/gameplay", 0700) == 0 || errno == EEXIST);
        snprintf(path, sizeof(path), ".tmp/visual-check/gameplay/%s-%d.png", name, tick);
        assert_int_equal(IMG_SavePNG(actual, path), 0);
    }
    SDL_FreeSurface(actual);
    SDL_FreeSurface(expected);
    assert_int_equal(different, 0);
}

static void movement(game_ctx_t *ctx, int speed)
{
    sdl2_loop_set_speed(ctx->loop, speed);
    ball_system_env_t env = game_callbacks_ball_env(ctx);
    assert_int_equal(env.speed_level, speed);
    ball_system_restore(ctx->ball, 0, 0, 1, BALL_ACTIVE, 100, 150, 3, 4, BALL_NONE, 0);
    for (int frame = 5; frame <= 80; frame += 5)
    {
        special_system_set(ctx->special, SPECIAL_KILLER, frame == 65);
        env.killer = special_system_is_active(ctx->special, SPECIAL_KILLER);
        env.frame = frame;
        ball_system_update(ctx->ball, &env);
        if (frame % BALL_ANIM_RATE == 10)
            continue;
        ball_system_render_info_t info;
        ball_system_get_render_info(ctx->ball, 0, &info);
        /* Sample the end of the interpolation interval before the next move. */
        env.frame = frame + BALL_FRAME_RATE - 1;
        ball_system_update(ctx->ball, &env);
        ctx->render_alpha = 1.0;
        clear(ctx);
        game_render_balls(ctx);
        compare(ctx, speed == 1 ? "slow" : "fast", frame, info.x - 30, info.y - 30, 60, 60);
    }
}

static void test_ball(void **state)
{
    movement(*state, 1);
    movement(*state, 9);
}

static void read_ball(const game_ctx_t *ctx, int x, int y, Uint32 *pixels)
{
    SDL_Rect rect = {SFX_WINDOW_X + x - BALL_WC, SFX_WINDOW_Y + y - BALL_HC,
                     BALL_WIDTH, BALL_HEIGHT};
    clear(ctx);
    game_render_balls(ctx);
    assert_int_equal(SDL_RenderReadPixels(sdl2_renderer_get(ctx->renderer), &rect,
                                          SDL_PIXELFORMAT_ARGB8888, pixels, BALL_WIDTH * 4), 0);
}

static void test_stationary_ball(void **state)
{
    game_ctx_t *ctx = *state;
    ball_system_env_t env = game_callbacks_ball_env(ctx);
    ctx->render_alpha = 1.0;
    int y = env.play_height - DIST_BALL_OF_PADDLE;
    ball_system_restore(ctx->ball, 0, 0, 1, BALL_READY, env.paddle_pos, y, 0, 0, BALL_NONE, 0);
    Uint32 normal[BALL_WIDTH * BALL_HEIGHT];
    Uint32 red[BALL_WIDTH * BALL_HEIGHT];
    Uint32 held[BALL_WIDTH * BALL_HEIGHT];
    read_ball(ctx, env.paddle_pos, y, normal);
    special_system_set(ctx->special, SPECIAL_KILLER, 1);
    env.killer = 1;
    env.frame = 1;
    ball_system_update(ctx->ball, &env);
    read_ball(ctx, env.paddle_pos, y, held);
    assert_memory_equal(normal, held, sizeof(normal));
    env.paddle_pos++;
    env.frame++;
    ball_system_update(ctx->ball, &env);
    read_ball(ctx, env.paddle_pos, y, red);
    assert_true(memcmp(normal, red, sizeof(normal)) != 0);
    special_system_set(ctx->special, SPECIAL_KILLER, 0);
    env.killer = 0;
    ball_system_change_mode(ctx->ball, &env, 0, BALL_WAIT);
    read_ball(ctx, env.paddle_pos, y, held);
    assert_memory_equal(red, held, sizeof(red));
    /* Launch resets the interpolation origin to the paddle position. */
    ball_system_change_mode(ctx->ball, &env, 0, BALL_READY);
    assert_int_equal(ball_system_activate_waiting(ctx->ball, &env), 0);
    read_ball(ctx, env.paddle_pos, y, held);
    assert_memory_equal(red, held, sizeof(red));
}

static void test_explosions(void **state)
{
    game_ctx_t *ctx = *state;
    for (int type = RED_BLK; type <= BONUS_BLK; type++)
    {
        /* Random morphs into a color, dynamite is an overlay, hyperspace is immune. */
        if (type == RANDOM_BLK || type == DYNAMITE_BLK || type == HYPERSPACE_BLK)
            continue;
        int row = type / MAX_COL;
        int col = type % MAX_COL;
        assert_int_equal(block_system_add(ctx->block, row, col, type, 0, 10), BLOCK_SYS_OK);
        assert_int_equal(block_system_explode(ctx->block, row, col, 10), BLOCK_SYS_OK);
    }
    for (int frame = 10; frame <= 30; frame += 10)
    {
        block_system_update_explosions(ctx->block, frame, NULL, NULL);
        clear(ctx);
        game_render_blocks(ctx);
        compare(ctx, "blocks", frame, 0, 0, GAME_PLAY_WIDTH, 4 * GAME_ROW_HEIGHT);
    }
    block_system_update_explosions(ctx->block, 40, NULL, NULL);
    assert_int_equal(block_system_get_exploding_count(ctx->block), 0);
}

static void assert_sound(const game_ctx_t *ctx, const char *name)
{
    sdl2_audio_call_t calls[4];
    assert_int_equal(sdl2_audio_log_snapshot(ctx->audio, calls, 4), 1);
    assert_string_equal(calls[0].name, name);
    assert_int_equal(calls[0].status, SDL2A_OK);
}

static void test_paddle(void **state)
{
    game_ctx_t *ctx = *state;
    ball_system_env_t env = game_callbacks_ball_env(ctx);
    ball_system_restore(ctx->ball, 0, 0, 1, BALL_ACTIVE, env.paddle_pos, 537, 0, 4, BALL_NONE, 0);
    env.frame = 5;
    ball_system_update(ctx->ball, &env);
    assert_int_equal(score_system_get(ctx->score), PADDLE_HIT_SCORE);
    assert_sound(ctx, "paddle");
    clear(ctx);
    game_render_playfield(ctx);
    compare(ctx, "paddle", 0, env.paddle_pos - 40, GAME_PLAY_HEIGHT - PADDLE_DIST_BASE, 80, 20);
}

static void test_tink(void **state)
{
    game_ctx_t *ctx = *state;
    gun_system_env_t env = game_callbacks_gun_env(ctx);
    assert_true(gun_system_shoot(ctx->gun, &env));
    sdl2_audio_log_clear(ctx->audio);
    for (env.frame = 1; env.frame <= 337; env.frame++)
    {
        gun_system_update(ctx->gun, &env);
        assert_int_equal(gun_system_get_active_tink_count(ctx->gun),
                         env.frame >= 237 && env.frame < 337);
        if (env.frame == 237 || env.frame == 336 || env.frame == 337)
        {
            clear(ctx);
            game_render_bullets(ctx);
            compare(ctx, "tink", env.frame, env.paddle_pos - 8, 0, 16, 10);
        }
    }
    assert_sound(ctx, "shoot");
}

static void eye_impact(game_ctx_t *ctx, int bullet)
{
    const char *name = bullet ? "bullet" : "ball";
    eyedude_save_state_t eye = {.state = EYEDUDE_STATE_WALK,
                                .dir = EYEDUDE_DIR_RIGHT,
                                .x = 104,
                                .y = 16,
                                .inc = EYEDUDE_WALK_SPEED};
    eyedude_system_restore(ctx->eyedude, &eye);
    clear(ctx);
    game_render_eyedude(ctx);
    compare(ctx, name, 0, 88, 0, 32, 32);
    if (bullet)
    {
        gun_system_env_t env = game_callbacks_gun_env(ctx);
        env.paddle_pos = eye.x;
        assert_true(gun_system_shoot(ctx->gun, &env));
        assert_sound(ctx, "shotgun");
        sdl2_audio_log_clear(ctx->audio);
        for (env.frame = 1; env.frame <= 240 && gun_system_get_active_bullet_count(ctx->gun);
             env.frame++)
            gun_system_update(ctx->gun, &env);
        assert_int_equal(gun_system_get_active_bullet_count(ctx->gun), 0);
    }
    else
    {
        ball_system_restore(ctx->ball, 0, 0, 1, BALL_ACTIVE, eye.x, 45, 0, -4, BALL_NONE, 0);
        ball_system_env_t env = game_callbacks_ball_env(ctx);
        env.frame = 5;
        ball_system_update(ctx->ball, &env);
        game_rules_check_ball_eyedude(ctx);
    }
    assert_int_equal(eyedude_system_get_state(ctx->eyedude), EYEDUDE_STATE_DIE);
    assert_int_equal(score_system_get(ctx->score), 0);
    eyedude_system_update(ctx->eyedude, 1, GAME_PLAY_WIDTH);
    assert_int_equal(eyedude_system_get_state(ctx->eyedude), EYEDUDE_STATE_NONE);
    assert_int_equal(score_system_get(ctx->score), EYEDUDE_HIT_BONUS);
    clear(ctx);
    game_render_eyedude(ctx);
    compare(ctx, name, 1, 88, 0, 32, 32);
    assert_string_equal(message_system_get_text(ctx->message), "- Eye Dude Bonus 10000 -");
    assert_sound(ctx, "supbons");
    message_system_set(ctx->message, "next", 0, 1);
    eyedude_system_update(ctx->eyedude, 2, GAME_PLAY_WIDTH);
    assert_string_equal(message_system_get_text(ctx->message), "next");
    assert_int_equal(score_system_get(ctx->score), EYEDUDE_HIT_BONUS);
    assert_sound(ctx, "supbons");
}

static void test_eye_ball(void **state)
{
    eye_impact(*state, 0);
}

static void test_eye_bullet(void **state)
{
    eye_impact(*state, 1);
}

static int fixed_random(void)
{
    return 0; /* offset -3 on both axes */
}

static void read_frame(const game_ctx_t *ctx, Uint32 *pixels)
{
    game_render_draw_frame(ctx);
    assert_int_equal(SDL_RenderReadPixels(sdl2_renderer_get(ctx->renderer), NULL,
                                          SDL_PIXELFORMAT_ARGB8888, pixels,
                                          SDL2R_LOGICAL_WIDTH * 4),
                     0);
}

static void test_shake(void **state)
{
    game_ctx_t *ctx = *state;
    sfx_system_destroy(ctx->sfx);
    ctx->sfx = sfx_system_create(NULL, NULL, fixed_random);
    assert_non_null(ctx->sfx);
    assert_int_equal(block_system_add(ctx->block, 5, 3, GREEN_BLK, 0, 0), BLOCK_SYS_OK);
    ball_system_restore(ctx->ball, 0, 0, 1, BALL_ACTIVE, 120, 210, 3, 4, BALL_NONE, 0);
    eyedude_save_state_t eye = {
        .state = EYEDUDE_STATE_WALK, .dir = EYEDUDE_DIR_RIGHT, .x = 104, .y = 16};
    eyedude_system_restore(ctx->eyedude, &eye);
    static Uint32 before[SDL2R_LOGICAL_HEIGHT][SDL2R_LOGICAL_WIDTH];
    static Uint32 after[SDL2R_LOGICAL_HEIGHT][SDL2R_LOGICAL_WIDTH];
    read_frame(ctx, before[0]);
    game_callbacks_on_block_finalize(1, 1, BOMB_BLK, 0, ctx);
    int start = (int)sdl2_state_frame(ctx->state);
    for (int f = start; f <= start + 10; f++)
        assert_true(sfx_system_update(ctx->sfx, f));
    read_frame(ctx, after[0]);
    assert_true(memcmp(before, after, sizeof(before)) != 0);
    /* The fixed ammo belt ends at y=55, overlapping the top border at -3. */
    for (int y = SFX_WINDOW_Y - 1; y < SFX_WINDOW_Y + GAME_PLAY_HEIGHT + 2; y++)
        assert_memory_equal(&before[y][SFX_WINDOW_X - 2], &after[y - 3][SFX_WINDOW_X - 5],
                            (GAME_PLAY_WIDTH + 4) * sizeof(Uint32));
    assert_memory_equal(before, after, 55 * sizeof(before[0]));
    assert_memory_equal(before[650], after[650], (SDL2R_LOGICAL_HEIGHT - 650) * sizeof(before[0]));
    assert_true(sfx_system_update(ctx->sfx, start + 69));
    assert_false(sfx_system_update(ctx->sfx, start + 70));
    read_frame(ctx, after[0]);
    assert_memory_equal(before, after, sizeof(before));
    sfx_system_set_enabled(ctx->sfx, 0);
    game_callbacks_on_block_finalize(1, 1, BOMB_BLK, 0, ctx);
    for (int f = start; f <= start + 10; f++)
        sfx_system_update(ctx->sfx, f);
    read_frame(ctx, after[0]);
    assert_memory_equal(before, after, sizeof(before));
}

static void test_dynamite(void **state)
{
    game_ctx_t *ctx = *state;
    static const int colors[] = {YELLOW_BLK, BLUE_BLK, RED_BLK, PURPLE_BLK,
                                 TAN_BLK, COUNTER_BLK, GREEN_BLK};
    /* Keep one of every possible target out of the bonus spawn area. */
    ctx->play_test_active = true;
    sfx_system_destroy(ctx->sfx);
    ctx->sfx = sfx_system_create(NULL, NULL, fixed_random);
    assert_non_null(ctx->sfx);
    sdl2_state_update(ctx->state);
    for (int enabled = 0; enabled <= 1; enabled++)
    {
        sfx_system_set_enabled(ctx->sfx, enabled);
        int cleared = 0;
        for (unsigned seed = 1; seed <= 500 && !cleared; seed++)
        {
            block_system_clear_all(ctx->block);
            for (int i = 0; i < 7; i++)
                block_system_add(ctx->block, 13, i, colors[i], 0, 0);
            ctx->bonus_block_active = false;
            ctx->next_bonus_frame = (int)sdl2_state_frame(ctx->state);
            srand(seed);
            game_rules_check(ctx);
            for (int i = 0; i < 7; i++)
                cleared += !block_system_is_occupied(ctx->block, 13, i);
        }
        assert_int_equal(cleared, 1);
        static Uint32 before[SDL2R_LOGICAL_HEIGHT * SDL2R_LOGICAL_WIDTH];
        static Uint32 after[SDL2R_LOGICAL_HEIGHT * SDL2R_LOGICAL_WIDTH];
        read_frame(ctx, before);
        int frame = (int)sdl2_state_frame(ctx->state);
        for (int tick = frame; tick <= frame + 10; tick++)
            sfx_system_update(ctx->sfx, tick);
        read_frame(ctx, after);
        assert_int_equal(memcmp(before, after, sizeof(before)) != 0, enabled);
        sfx_system_update(ctx->sfx, frame + 70);
        read_frame(ctx, after);
        assert_memory_equal(before, after, sizeof(before));
    }
}

static void test_shake_new_game(void **state)
{
    game_ctx_t *ctx = *state;
    sfx_system_start_shake(ctx->sfx, 0, 70);
    sdl2_state_transition(ctx->state, SDL2ST_PAUSE);
    sdl2_state_transition(ctx->state, SDL2ST_GAME);
    assert_int_equal(sfx_system_get_mode(ctx->sfx), SFX_MODE_SHAKE);
    sdl2_state_transition(ctx->state, SDL2ST_INTRO);
    sdl2_state_transition(ctx->state, SDL2ST_GAME);
    assert_int_equal(sfx_system_get_mode(ctx->sfx), SFX_MODE_NONE);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup_teardown(test_ball, setup, teardown),
        cmocka_unit_test_setup_teardown(test_stationary_ball, setup, teardown),
        cmocka_unit_test_setup_teardown(test_explosions, setup, teardown),
        cmocka_unit_test_setup_teardown(test_paddle, setup, teardown),
        cmocka_unit_test_setup_teardown(test_tink, setup, teardown),
        cmocka_unit_test_setup_teardown(test_eye_ball, setup, teardown),
        cmocka_unit_test_setup_teardown(test_eye_bullet, setup, teardown),
        cmocka_unit_test_setup_teardown(test_shake, setup, teardown),
        cmocka_unit_test_setup_teardown(test_dynamite, setup, teardown),
        cmocka_unit_test_setup_teardown(test_shake_new_game, setup, teardown),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
