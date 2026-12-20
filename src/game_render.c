/*
 * game_render.c -- Rendering dispatch for SDL2-based XBoing.
 *
 * Draws all visible game elements: playfield border, blocks, paddle,
 * balls, bullets, score digits, lives, specials panel, and messages.
 *
 * Each game element has its own render function that queries the
 * corresponding module for render info and draws textures from the
 * sprite catalog.
 *
 * This file starts with block rendering (Bead 1.4) and grows as
 * later beads wire more elements.
 */

#include "game_render.h"
#include "game_render_ui.h"

#include <SDL2/SDL.h>

#include "ball_system.h"
#include "ball_types.h"
#include "block_system.h"
#include "block_types.h"
#include "dialogue_system.h"
#include "editor_system.h"
#include "eyedude_system.h"
#include "game_context.h"
#include "gun_system.h"
#include "level_system.h"
#include "message_system.h"
#include "paddle_system.h"
#include "score_system.h"
#include "sdl2_font.h"
#include "sdl2_regions.h"
#include "sdl2_renderer.h"
#include "sdl2_state.h"
#include "sdl2_texture.h"
#include "sfx_system.h"
#include "special_system.h"
#include "sprite_catalog.h"

/* =========================================================================
 * Play area geometry (from stage.h constants)
 * ========================================================================= */

/*
 * Layout constants from legacy stage.c:CreateAllWindows().
 *
 * offsetX = MAIN_WIDTH / 2 = 35
 * mainWindow: 575 x 720 (PLAY_WIDTH + MAIN_WIDTH + 10) x (PLAY_HEIGHT + MAIN_HEIGHT + 10)
 * scoreWindow:  x=35,  y=10,  w=224, h=42
 * levelWindow:  x=284, y=5,   w=286, h=52
 * playWindow:   x=35,  y=60,  w=495, h=580 (border=2)
 * messWindow:   x=35,  y=655, w=247, h=30
 * specialWindow: x=292, y=655, w=180, h=35
 * timeWindow:   x=477, y=655, w=61,  h=35
 */
#define OFFSET_X SFX_WINDOW_X
#define PLAY_AREA_X OFFSET_X
#define PLAY_AREA_Y SFX_WINDOW_Y
#define PLAY_AREA_W GAME_PLAY_WIDTH
#define PLAY_AREA_H GAME_PLAY_HEIGHT

/* Border thickness — matches legacy playWindow border_width=2 */
#define BORDER_THICKNESS 2

/* X11 moved the play subwindow, leaving sibling HUD windows fixed
 * (original/sfx.c:277-316). Translate logical coordinates before SDL scales. */
static sfx_shake_pos_t play_origin(const game_ctx_t *ctx)
{
    sdl2_state_mode_t mode = sdl2_state_current(ctx->state);
    if (mode == SDL2ST_DIALOGUE)
        mode = sdl2_state_saved_mode(ctx->state);
    if ((mode == SDL2ST_GAME || mode == SDL2ST_PAUSE) && sfx_system_get_enabled(ctx->sfx))
        return sfx_system_get_shake_pos(ctx->sfx);
    return (sfx_shake_pos_t){PLAY_AREA_X, PLAY_AREA_Y};
}

/* =========================================================================
 * Block rendering
 * ========================================================================= */

/* Forward declaration — definition follows game_render_blocks. */
static void render_block_composite(const game_ctx_t *ctx, SDL_Renderer *sdl, int block_x,
                                   int block_y, int block_type, int hit_points);

void game_render_blocks(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    sfx_shake_pos_t origin = play_origin(ctx);

    for (int row = 0; row < MAX_ROW; row++)
    {
        for (int col = 0; col < MAX_COL; col++)
        {
            block_system_render_info_t info;
            if (block_system_get_render_info(ctx->block, row, col, &info) != BLOCK_SYS_OK)
                continue;
            if (!info.occupied && !info.exploding)
                continue;

            /* Select sprite key based on block state */
            const char *key = NULL;

            /* The state machine increments the slide before rendering.
             * A delayed chain reaction stays intact until its first update. */
            int stage = info.exploding ? info.explode_slide - 2 : -1;
            if (stage >= 3)
                continue;
            if (stage >= 0)
                key = sprite_block_explode_key(info.block_type, stage);
            bool explosion_sprite = key != NULL;
            if (!key && info.block_type == COUNTER_BLK && info.counter_slide > 0)
            {
                /* Counter blocks show their hit count */
                key = sprite_counter_slide_key(info.counter_slide);
            }
            else if (!key)
            {
                /* Animated block types use bonus_slide to select frame */
                key = sprite_block_animated_key(info.block_type, info.bonus_slide);
                if (!key)
                    key = sprite_block_key(info.block_type);
            }

            if (!key)
                continue;

            sdl2_texture_info_t tex;
            if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
                continue;

            /* Draw at the block's pixel position, offset by play area origin */
            SDL_Rect dst = {
                .x = origin.x + info.x,
                .y = origin.y + info.y,
                /* TIMER has a 21x21 body but a 27x27 coin explosion. */
                .w = explosion_sprite ? tex.width : info.width,
                .h = explosion_sprite ? tex.height : info.height,
            };
            SDL_Rect src = {0, 0, tex.width, tex.height};
            if (stage >= 0 && !explosion_sprite && info.block_type != BLACK_BLK)
            {
                /* original/blocks.c:927-963 clears both edges cumulatively.
                 * Crop the remaining center strip without stretching it. */
                int half = info.height / 2;
                int trim = stage == 0 ? half / 3 : (stage == 1 ? half / 2 : half * 2 / 3);
                src.y += trim;
                src.h -= 2 * trim;
                dst.y += trim;
                dst.h -= 2 * trim;
            }
            SDL_RenderCopy(sdl, tex.texture, &src, &dst);

            /* Composite overlays — rendered on top of the base sprite.
             * Shared with game_render_editor_palette so editor previews
             * also show DROP/RANDOM/BULLET composites. */
            if (stage < 0)
            {
                render_block_composite(ctx, sdl, dst.x, dst.y, info.block_type, info.hit_points);
            }
        }
    }
}

/*
 * Render the composite overlay (text or sprite) on top of a base block sprite.
 * Used by game_render_blocks (playfield) and game_render_editor_palette
 * (editor sidebar). Hit_points only matters for DROP_BLK.
 *
 * Per Copilot review F2: caches "- R -" text metrics across calls (the string
 * is constant — sizing it every frame for every RANDOM_BLK is wasteful).
 */
static void render_block_composite(const game_ctx_t *ctx, SDL_Renderer *sdl, int block_x,
                                   int block_y, int block_type, int hit_points)
{
    SDL_Color black = {0, 0, 0, 255};

    switch (block_type)
    {
        case DROP_BLK:
        {
            /* DROP_BLK: centered hit-points digit (original/blocks.c:1729-1735) */
            char hp_buf[8];
            snprintf(hp_buf, sizeof(hp_buf), "%d", hit_points);
            sdl2_font_metrics_t m = {0, 0};
            if (sdl2_font_measure(ctx->font, SDL2F_FONT_DATA, hp_buf, &m) == SDL2F_OK)
            {
                int tx, ty;
                block_overlay_text_pos(block_x, block_y, BLOCK_WIDTH, BLOCK_HEIGHT, m.width,
                                       m.height, &tx, &ty);
                sdl2_font_draw(ctx->font, SDL2F_FONT_DATA, hp_buf, tx, ty, black);
            }
            break;
        }
        case RANDOM_BLK:
        {
            /* RANDOM_BLK: centered "- R -" text (original/blocks.c:1702-1708).
             * String is constant — cache the metrics across calls. */
            static sdl2_font_metrics_t r_metrics = {0, 0};
            static int r_metrics_valid = 0;
            if (!r_metrics_valid)
            {
                if (sdl2_font_measure(ctx->font, SDL2F_FONT_DATA, "- R -", &r_metrics) == SDL2F_OK)
                    r_metrics_valid = 1;
            }
            if (r_metrics_valid)
            {
                int tx, ty;
                block_overlay_text_pos(block_x, block_y, BLOCK_WIDTH, BLOCK_HEIGHT, r_metrics.width,
                                       r_metrics.height, &tx, &ty);
                sdl2_font_draw(ctx->font, SDL2F_FONT_DATA, "- R -", tx, ty, black);
            }
            break;
        }
        case BULLET_BLK:
        {
            /* BULLET_BLK: 4 bullets at center-point offsets (6,10),(15,10),
             * (24,10),(33,10) per original/blocks.c:1682-1685.
             * DrawTheBullet subtracts BULLET_WC=3, BULLET_HC=8. */
            sdl2_texture_info_t btex;
            if (sdl2_texture_get(ctx->texture, SPR_BULLET, &btex) == SDL2T_OK)
            {
                int bwc = btex.width / 2;
                int bhc = btex.height / 2;
                static const int bullet_offsets_x[] = {6, 15, 24, 33};
                for (int b = 0; b < 4; b++)
                {
                    SDL_Rect bdst = {
                        .x = block_x + bullet_offsets_x[b] - bwc,
                        .y = block_y + 10 - bhc,
                        .w = btex.width,
                        .h = btex.height,
                    };
                    SDL_RenderCopy(sdl, btex.texture, NULL, &bdst);
                }
            }
            break;
        }
        default:
            break;
    }
}

/* =========================================================================
 * Ball rendering
 * ========================================================================= */

void game_render_balls(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    sfx_shake_pos_t origin = play_origin(ctx);
    int killer = special_system_is_active(ctx->special, SPECIAL_KILLER);

    for (int i = 0; i < MAX_BALLS; i++)
    {
        ball_system_render_info_t info;
        if (ball_system_get_render_info(ctx->ball, i, &info) != BALL_SYS_OK)
            continue;
        if (!info.active)
            continue;

        const char *key = NULL;

        switch (info.state)
        {
            case BALL_CREATE:
            {
                /* Birth animation: slide is 1-8 */
                key = sprite_ball_birth_key(info.slide);
                break;
            }

            case BALL_ACTIVE:
            case BALL_DIE:
                /* MoveBall keeps cycling the normal slide under Killer (original/ball.c:405). */
                key = killer ? SPR_BALL_KILLER : sprite_ball_key(info.slide);
                break;

            case BALL_READY:
            case BALL_WAIT:
                key = info.killer ? SPR_BALL_KILLER : sprite_ball_key(info.slide);
                break;

            case BALL_POP:
                /* Pop animation reuses birth frames in reverse */
                key = sprite_ball_birth_key(info.slide);
                break;

            default:
                continue;
        }

        if (!key)
            continue;

        sdl2_texture_info_t tex;
        if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
            continue;

        /* Interpolate ball position.
         * BALL_ACTIVE/BALL_DIE move every BALL_FRAME_RATE ticks — interpolate
         * across that interval. Other states update every tick — use raw alpha. */
        double move_alpha;
        switch (info.state)
        {
            case BALL_ACTIVE:
            case BALL_DIE:
                move_alpha =
                    ((double)info.ticks_since_move + ctx->render_alpha) / (double)BALL_FRAME_RATE;
                break;
            default:
                move_alpha = ctx->render_alpha;
                break;
        }
        if (move_alpha < 0.0)
            move_alpha = 0.0;
        if (move_alpha > 1.0)
            move_alpha = 1.0;
        int rx = info.from_x + (int)((double)(info.x - info.from_x) * move_alpha);
        int ry = info.from_y + (int)((double)(info.y - info.from_y) * move_alpha);

        /* Ball position is center — convert to top-left */
        SDL_Rect dst = {
            .x = origin.x + rx - BALL_WC,
            .y = origin.y + ry - BALL_HC,
            .w = BALL_WIDTH,
            .h = BALL_HEIGHT,
        };
        SDL_RenderCopy(sdl, tex.texture, NULL, &dst);

        /* Draw launch direction guide above BALL_READY balls */
        if (info.state == BALL_READY)
        {
            ball_system_guide_info_t guide = ball_system_get_guide_info(ctx->ball);
            const char *gkey = sprite_guide_key(guide.pos);
            sdl2_texture_info_t gtex;
            if (sdl2_texture_get(ctx->texture, gkey, &gtex) == SDL2T_OK)
            {
                /* Legacy top-left: (ballx-14, bally-22) for 29x12 sprite.
                 * X: center on ball. Y: 16px gap + half sprite height above ball. */
                SDL_Rect gdst = {
                    .x = origin.x + rx - gtex.width / 2,
                    .y = origin.y + ry - 16 - gtex.height / 2,
                    .w = gtex.width,
                    .h = gtex.height,
                };
                SDL_RenderCopy(sdl, gtex.texture, NULL, &gdst);
            }
        }
    }
}

/* =========================================================================
 * Paddle rendering
 * ========================================================================= */

void game_render_paddle(const game_ctx_t *ctx)
{
    sfx_shake_pos_t origin = play_origin(ctx);
    paddle_system_render_info_t info;
    if (paddle_system_get_render_info(ctx->paddle, &info) != PADDLE_SYS_OK)
        return;

    const char *key = sprite_paddle_key(info.width);
    sdl2_texture_info_t tex;
    if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
        return;

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    /* Interpolate paddle position between previous and current physics tick */
    double a = ctx->render_alpha;
    int rx = info.prev_pos + (int)((double)(info.pos - info.prev_pos) * a);

    /* Paddle position is center X in play-area coordinates.
     * Convert to top-left corner for SDL_RenderCopy. */
    SDL_Rect dst = {
        .x = origin.x + rx - info.width / 2,
        .y = origin.y + info.y,
        .w = info.width,
        .h = info.height,
    };
    SDL_RenderCopy(sdl, tex.texture, NULL, &dst);
}

/* =========================================================================
 * Playfield rendering
 * ========================================================================= */

void game_render_playfield(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    sfx_shake_pos_t origin = play_origin(ctx);

    /* Draw play area border — matches legacy playWindow border_width=2.
     * BorderGlow (game_render_border_glow) is attract/menu-only in the
     * original (original/sfx.c; handleGameMode never calls BorderGlow), so
     * gameplay and the editor keep a static (non-pulsing) border.  Color is
     * static green while the no-walls special is active and static red
     * otherwise, matching ToggleWallsOn (original/special.c:141 green,
     * original/special.c:146 red). */
    if (special_system_is_active(ctx->special, SPECIAL_NO_WALLS))
        SDL_SetRenderDrawColor(sdl, 0, 200, 0, 255);
    else
        SDL_SetRenderDrawColor(sdl, 200, 0, 0, 255);

    int bx = origin.x - BORDER_THICKNESS;
    int by = origin.y - BORDER_THICKNESS;
    int bw = PLAY_AREA_W + 2 * BORDER_THICKNESS;
    int bh = PLAY_AREA_H + 2 * BORDER_THICKNESS;

    SDL_Rect top = {bx, by, bw, BORDER_THICKNESS};
    SDL_Rect bottom = {bx, by + bh - BORDER_THICKNESS, bw, BORDER_THICKNESS};
    SDL_Rect left = {bx, by, BORDER_THICKNESS, bh};
    SDL_Rect right = {bx + bw - BORDER_THICKNESS, by, BORDER_THICKNESS, bh};
    SDL_RenderFillRect(sdl, &top);
    SDL_RenderFillRect(sdl, &bottom);
    SDL_RenderFillRect(sdl, &left);
    SDL_RenderFillRect(sdl, &right);

    /* Clip all play area content to the border bounds */
    SDL_Rect clip = {origin.x, origin.y, PLAY_AREA_W, PLAY_AREA_H};
    SDL_RenderSetClipRect(sdl, &clip);

    /* Render blocks */
    game_render_blocks(ctx);

    /* Paddle and ball are suppressed in the editor except during
     * play-test (RedrawEditorArea, original/editor.c:206-216, never
     * draws them; SetupPlayTest, original/editor.c:587-621, places
     * them explicitly for the play-test run).  Gameplay modes
     * (GAME/PAUSE) are unaffected since sdl2_state_current() there
     * is never SDL2ST_EDIT. */
    int suppress_paddle_ball = sdl2_state_current(ctx->state) == SDL2ST_EDIT &&
                               editor_system_get_state(ctx->editor) != EDITOR_STATE_TEST;

    if (!suppress_paddle_ball)
    {
        /* Render paddle */
        game_render_paddle(ctx);

        /* Render balls */
        game_render_balls(ctx);
    }

    /* Render bullets and tinks */
    game_render_bullets(ctx);

    /* Remove clip rect */
    SDL_RenderSetClipRect(sdl, NULL);
}

/* =========================================================================
 * Editor grid overlay
 * ========================================================================= */

/*
 * Faint red grid lines over the editable play area, matching
 * DrawEditorGrid (original/editor.c:139-153):
 *
 *   xinc = PLAY_WIDTH / MAX_COL;                     // 495/9  = 55
 *   yinc = PLAY_HEIGHT / MAX_ROW;                    // 580/18 = 32
 *   for (x = xinc; x <= PLAY_WIDTH; x += xinc)
 *       DrawLine(x, 0, x, PLAY_HEIGHT - 4 - ((MAX_ROW - MAX_ROW_EDIT) * yinc), reds[4]);
 *   for (y = yinc; y <= PLAY_HEIGHT - ((MAX_ROW - MAX_ROW_EDIT) * yinc); y += yinc)
 *       DrawLine(0, y, PLAY_WIDTH, y, reds[4]);
 *
 * MAX_ROW - MAX_ROW_EDIT = 18 - 15 = 3 (the paddle-reserved bottom rows,
 * EDITOR_MAX_ROW_EDIT from editor_system.h), so vertical lines run from
 * the top of the play area down to y=480 (580 - 4 - 3*32), and horizontal
 * lines run at y=32,64,...,480 across the full play width.  Color matches
 * reds[4] = "#700" (original/init.c:231) -> RGB(0x77, 0x00, 0x00).
 *
 * Caller gates this off during play-test (RedrawEditorArea,
 * original/editor.c:210-211: "if (EditState != EDIT_TEST)").
 */
static void game_render_editor_grid(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    int xinc = PLAY_AREA_W / MAX_COL;
    int yinc = PLAY_AREA_H / MAX_ROW;
    int reserved_rows = MAX_ROW - EDITOR_MAX_ROW_EDIT;
    int vert_bottom = PLAY_AREA_H - 4 - reserved_rows * yinc;
    int horiz_loop_bound = PLAY_AREA_H - reserved_rows * yinc;

    SDL_SetRenderDrawColor(sdl, 0x77, 0x00, 0x00, 255);

    for (int x = xinc; x <= PLAY_AREA_W; x += xinc)
        SDL_RenderDrawLine(sdl, PLAY_AREA_X + x, PLAY_AREA_Y, PLAY_AREA_X + x,
                           PLAY_AREA_Y + vert_bottom);

    for (int y = yinc; y <= horiz_loop_bound; y += yinc)
        SDL_RenderDrawLine(sdl, PLAY_AREA_X, PLAY_AREA_Y + y, PLAY_AREA_X + PLAY_AREA_W,
                           PLAY_AREA_Y + y);
}

/* =========================================================================
 * Background rendering
 * ========================================================================= */

void game_render_background(const game_ctx_t *ctx)
{
    sfx_shake_pos_t origin = play_origin(ctx);
    int bg_num = level_system_get_background(ctx->level);
    const char *key = sprite_background_key(bg_num);

    sdl2_texture_info_t tex;
    if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
        return;

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    /* Background PNGs are small tiles (e.g., 32x32) — tile them across the play area */
    int tw = tex.width;
    int th = tex.height;
    if (tw <= 0 || th <= 0)
        return;

    for (int ty = origin.y; ty < origin.y + PLAY_AREA_H; ty += th)
    {
        for (int tx = origin.x; tx < origin.x + PLAY_AREA_W; tx += tw)
        {
            int dw = tw;
            int dh = th;

            /* Clip partial tiles at play area edges */
            if (tx + dw > origin.x + PLAY_AREA_W)
                dw = origin.x + PLAY_AREA_W - tx;
            if (ty + dh > origin.y + PLAY_AREA_H)
                dh = origin.y + PLAY_AREA_H - ty;

            SDL_Rect src = {0, 0, dw, dh};
            SDL_Rect dst = {tx, ty, dw, dh};
            SDL_RenderCopy(sdl, tex.texture, &src, &dst);
        }
    }
}

/* =========================================================================
 * Bullet and tink rendering
 * ========================================================================= */

void game_render_bullets(const game_ctx_t *ctx)
{
    sfx_shake_pos_t origin = play_origin(ctx);
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    /* Render bullets */
    sdl2_texture_info_t btex;
    int have_bullet_tex = (sdl2_texture_get(ctx->texture, SPR_BULLET, &btex) == SDL2T_OK);

    for (int i = 0; i < GUN_MAX_BULLETS; i++)
    {
        gun_system_bullet_info_t info;
        if (gun_system_get_bullet_info(ctx->gun, i, &info) != GUN_SYS_OK)
            continue;
        if (!info.active)
            continue;

        if (have_bullet_tex)
        {
            /* Interpolate bullet Y across GUN_BULLET_FRAME_RATE interval */
            double move_alpha =
                ((double)info.ticks_since_move + ctx->render_alpha) / (double)GUN_BULLET_FRAME_RATE;
            if (move_alpha < 0.0)
                move_alpha = 0.0;
            if (move_alpha > 1.0)
                move_alpha = 1.0;
            int ry = info.from_y + (int)((double)(info.y - info.from_y) * move_alpha);

            SDL_Rect dst = {
                .x = origin.x + info.x - GUN_BULLET_WC,
                .y = origin.y + ry - GUN_BULLET_HC,
                .w = GUN_BULLET_WIDTH,
                .h = GUN_BULLET_HEIGHT,
            };
            SDL_RenderCopy(sdl, btex.texture, NULL, &dst);
        }
    }

    /* Render tinks (impact effects) */
    sdl2_texture_info_t ttex;
    int have_tink_tex = (sdl2_texture_get(ctx->texture, SPR_TINK, &ttex) == SDL2T_OK);

    for (int i = 0; i < GUN_MAX_TINKS; i++)
    {
        gun_system_tink_info_t info;
        if (gun_system_get_tink_info(ctx->gun, i, &info) != GUN_SYS_OK)
            continue;
        if (!info.active)
            continue;

        if (have_tink_tex)
        {
            /* Tinks render at top of play area at the bullet's X position */
            SDL_Rect dst = {
                .x = origin.x + info.x - GUN_TINK_WC,
                .y = origin.y + 2 - GUN_TINK_HC, /* original/gun.c:212,521-525 */
                .w = GUN_TINK_WIDTH,
                .h = GUN_TINK_HEIGHT,
            };
            SDL_RenderCopy(sdl, ttex.texture, NULL, &dst);
        }
    }
}

/* =========================================================================
 * Lives display — small ball sprites below the score area
 * ========================================================================= */

/* Level window position (from legacy stage.c: scoreWidth + offsetX + 25 = 284) */
#define LEVEL_AREA_X 284
#define LEVEL_AREA_Y 5

void game_render_lives(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    sdl2_texture_info_t tex;
    if (sdl2_texture_get(ctx->texture, SPR_BALL_LIFE, &tex) != SDL2T_OK)
        return;

    /* Draw lives right-to-left, anchored at LEVEL_AREA_X + 175 (life i=0
     * is the rightmost icon, original/level.c:223-224).  Sprite dimensions
     * come from the texture cache so future asset swaps stay correct. */
    int lives = ctx->lives_left;
    if (lives > 5)
        lives = 5; /* Cap display at 5 */

    for (int i = 0; i < lives; i++)
    {
        SDL_Rect dst = {.w = tex.width, .h = tex.height};
        level_life_position(LEVEL_AREA_X, LEVEL_AREA_Y, i, tex.width, tex.height, &dst.x, &dst.y);
        SDL_RenderCopy(sdl, tex.texture, NULL, &dst);
    }

    /* Draw level number right-anchored at LEVEL_AREA_X + 260 in absolute
     * coords (original/level.c:210 DisplayLevelNumber → DrawOutNumber at
     * window-local x=260, y=5).  Iterate digits least-significant first
     * so digit_index 0 is the rightmost. */
    sdl2_state_mode_t effective_mode = sdl2_state_current(ctx->state);
    if (effective_mode == SDL2ST_DIALOGUE)
        effective_mode = sdl2_state_saved_mode(ctx->state);

    int level;
    if (effective_mode == SDL2ST_EDIT)
        level = editor_system_get_level_number(ctx->editor);
    else
        level = (!ctx->game_active && ctx->attract_level_display > 0) ? ctx->attract_level_display
                                                                      : ctx->level_number;
    if (level <= 0)
        level = 1;

    int digit_index = 0;
    int remaining = level;
    do
    {
        int digit = remaining % 10;
        sdl2_texture_info_t dtex;
        if (sdl2_texture_get(ctx->texture, sprite_digit_key(digit), &dtex) == SDL2T_OK)
        {
            SDL_Rect dst = {.w = SCORE_DIGIT_WIDTH, .h = SCORE_DIGIT_HEIGHT};
            level_number_digit_position(LEVEL_AREA_X, LEVEL_AREA_Y, digit_index, &dst.x, &dst.y);
            SDL_RenderCopy(sdl, dtex.texture, NULL, &dst);
        }
        remaining /= 10;
        digit_index++;
    } while (remaining > 0);

    /* Ammo belt — bullet strip in the level panel */
    game_render_ammo_belt(ctx);
}

/* =========================================================================
 * Ammo belt rendering — horizontal strip of bullet sprites in the level panel
 * ========================================================================= */

/*
 * Render the current ammo count as a row of bullet sprites.
 *
 * Original/level.c:ReDrawBulletsLeft draws each bullet with
 * DrawTheBullet(display, levelWindow, x, 43) where (x, 43) is the
 * CENTER of the bullet in levelWindow coordinates.  DrawTheBullet
 * (original/gun.c:534-538) renders at (x - BULLET_WC, y - BULLET_HC)
 * where BULLET_WC=3 and BULLET_HC=8 (half-width/height of 7×16).
 *
 * X formula: x = 192 - ((i + 1) * 9)  for i = 0..ammo_count-1
 * Y center: 43 in levelWindow → absolute y = LEVEL_AREA_Y + 43
 * Top-left: (center_x - 3, center_y - 8) = (x - 3, LEVEL_AREA_Y + 35)
 *
 * original/level.c:324-334 ReDrawBulletsLeft draws GetNumberBullets()
 * bullets unconditionally — no unlimited-ammo check, no cap.  MAXAMMO
 * (original/blocks.c:1588-1593) sets the ammo count to the 21
 * (GUN_MAX_AMMO+1) sentinel used for the unlimited-ammo bonus, and the
 * original belt draws all 21.  The belt must draw the same raw count
 * the end-of-level bullet bonus reads, or the two desync.
 */
int game_render_ammo_belt_count(const game_ctx_t *ctx)
{
    if (ctx == NULL || ctx->gun == NULL)
        return 0;

    int ammo_count = gun_system_get_ammo(ctx->gun);
    if (ammo_count < 0)
        return 0;

    return ammo_count;
}

void game_render_ammo_belt(const game_ctx_t *ctx)
{
    int ammo_count = game_render_ammo_belt_count(ctx);
    if (ammo_count <= 0)
        return;

    sdl2_texture_info_t btex;
    if (sdl2_texture_get(ctx->texture, SPR_BULLET, &btex) != SDL2T_OK)
        return;

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    int bullet_wc = btex.width / 2;
    int bullet_hc = btex.height / 2;

    for (int i = 0; i < ammo_count; i++)
    {
        /* Center position in levelWindow coords, matching original */
        int cx = 192 - ((i + 1) * 9);
        int cy = 43;
        SDL_Rect dst = {
            .x = LEVEL_AREA_X + cx - bullet_wc,
            .y = LEVEL_AREA_Y + cy - bullet_hc,
            .w = btex.width,
            .h = btex.height,
        };
        SDL_RenderCopy(sdl, btex.texture, NULL, &dst);
    }
}

/* =========================================================================
 * Score digit rendering
 * ========================================================================= */

/* Score window position (from legacy stage.c: offsetX=35, y=10) */
#define SCORE_AREA_X OFFSET_X
#define SCORE_AREA_Y 10

void game_render_score(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    /* Editor Button3 (right-click) inspect override: the original's
     * scoreWindow shows the clicked block's hit points until the next
     * right-click, with no path that reverts it to the real score
     * (original/editor.c:547-557).  Gated strictly to editor mode (including
     * the editor-dialogue overlay, via saved_mode) so it can never leak into
     * the gameplay HUD even if the flag is never cleared.  Mirrors the
     * effective-mode pattern in game_render_lives/game_render_timer. */
    sdl2_state_mode_t effective_mode = sdl2_state_current(ctx->state);
    if (effective_mode == SDL2ST_DIALOGUE)
        effective_mode = sdl2_state_saved_mode(ctx->state);

    unsigned long score_val = (effective_mode == SDL2ST_EDIT && ctx->editor_inspect_active)
                                  ? ctx->editor_inspect_value
                                  : score_system_get(ctx->score);

    score_system_digit_layout_t layout;
    score_system_get_digit_layout(score_val, &layout);

    for (int i = 0; i < layout.count; i++)
    {
        const char *key = sprite_digit_key(layout.digits[i]);
        sdl2_texture_info_t tex;
        if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
            continue;

        SDL_Rect dst = {
            .x = SCORE_AREA_X + layout.x_positions[i],
            .y = SCORE_AREA_Y + layout.y,
            .w = SCORE_DIGIT_WIDTH,
            .h = SCORE_WINDOW_HEIGHT,
        };
        SDL_RenderCopy(sdl, tex.texture, NULL, &dst);
    }
}

/* =========================================================================
 * Full frame rendering
 * ========================================================================= */

/* Skip only space tiles fully covered by an opaque level background. */
static bool level_covers_playfield(const game_ctx_t *ctx, sdl2_state_mode_t mode)
{
    if (mode != SDL2ST_GAME && mode != SDL2ST_PAUSE)
        return false;

    const char *key = sprite_background_key(level_system_get_background(ctx->level));
    sdl2_texture_info_t tile;
    SDL_BlendMode blend;
    return sdl2_texture_get(ctx->texture, key, &tile) == SDL2T_OK &&
           SDL_GetTextureBlendMode(tile.texture, &blend) == 0 && blend == SDL_BLENDMODE_NONE;
}

static void render_main_background(const game_ctx_t *ctx, sdl2_state_mode_t mode)
{
    sdl2_texture_info_t tex;
    if (sdl2_texture_get(ctx->texture, SPR_BGRND_SPACE, &tex) != SDL2T_OK)
        return;

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    int tw = tex.width;
    int th = tex.height;
    if (tw <= 0 || th <= 0)
        return;

    /* Query the renderer's *current* logical size rather than the
     * compile-time SDL2R_LOGICAL_WIDTH/HEIGHT macros — SDL2ST_EDIT
     * widens the logical canvas at runtime (see
     * sdl2_renderer_set_logical_width, docs/specs/
     * 2026-07-11-editor-window-width.md) and the background must
     * tile across the full widened canvas, not just the original
     * 575px play/status area. */
    int logical_w = 0;
    int logical_h = 0;
    sdl2_renderer_get_logical_size(ctx->renderer, &logical_w, &logical_h);
    bool covered = level_covers_playfield(ctx, mode);
    sfx_shake_pos_t origin = play_origin(ctx);

    for (int ty = 0; ty < logical_h; ty += th)
    {
        for (int tx = 0; tx < logical_w; tx += tw)
        {
            if (covered && tx >= origin.x && tx + tw <= origin.x + PLAY_AREA_W && ty >= origin.y &&
                ty + th <= origin.y + PLAY_AREA_H)
                continue;

            int dw = tw;
            int dh = th;
            if (tx + dw > logical_w)
                dw = logical_w - tx;
            if (ty + dh > logical_h)
                dh = logical_h - ty;
            SDL_Rect src = {0, 0, dw, dh};
            SDL_Rect dst = {tx, ty, dw, dh};
            SDL_RenderCopy(sdl, tex.texture, &src, &dst);
        }
    }
}

/* =========================================================================
 * Editor palette rendering — sidebar with block type selection
 * ========================================================================= */

/* Palette renders to the right of the play area.
 *
 * These constants are the SINGLE shared geometry for both the render loop
 * (game_render_editor_palette) and mouse hit-testing
 * (game_render_editor_palette_index_at / game_render_editor_palette_entry_center).
 * Render and hit-test must never diverge again — if the layout changes,
 * change it here once. */
#define PALETTE_X (PLAY_AREA_X + PLAY_AREA_W + 15)
#define PALETTE_Y PLAY_AREA_Y
#define PALETTE_ROW_PITCH (PLAY_AREA_H / MAX_ROW)

/* Two-column layout (original/editor.c:329-369, SetupBlockWindow).
 * Column 1 holds indices 0..min(MAX_ROW, MAX_STATIC_BLOCKS)-1; column 2
 * continues with the remaining static types, then the 5 counter-block
 * slide variants, matching editor_system_init_palette's fill order. */
#define PALETTE_COL1_COUNT ((MAX_ROW < MAX_STATIC_BLOCKS) ? MAX_ROW : MAX_STATIC_BLOCKS)

/* Column boundary — mx < this is column 1, mx >= this is column 2. */
#define PALETTE_COL_DIVIDER_X (PALETTE_X + EDITOR_TOOL_WIDTH / 2)

/* Horizontal center of each column's swatches. */
#define PALETTE_COL1_CENTER_X (PALETTE_X + EDITOR_TOOL_WIDTH / 4)
#define PALETTE_COL2_CENTER_X (PALETTE_X + EDITOR_TOOL_WIDTH / 2 + EDITOR_TOOL_WIDTH / 4)

/*
 * Look up the sprite key for a palette entry, accounting for COUNTER_BLK's
 * five slide variants (original/editor.c:364: DrawTheBlock(..., COUNTER_BLK,
 * j, 0, 0) with j=1..5 selecting the digit sprite).
 */
static const char *palette_entry_sprite_key(const editor_palette_entry_t *entry)
{
    if (entry->block_type == COUNTER_BLK && entry->counter_slide > 0)
        return sprite_counter_slide_key(entry->counter_slide);
    return sprite_block_key(entry->block_type);
}

/*
 * Draw a 2px red border ring around the outside of rgn, matching the
 * 2px red border blockWindow/typeWindow got for free from XCreateSimpleWindow
 * (original/stage.c:273-279: border_width=2, border color=red).  The ring
 * sits OUTSIDE rgn (expanded by thickness on every side), since the X11
 * border was drawn outside each window's client area, not overlapping it.
 */
static void draw_panel_border(SDL_Renderer *sdl, SDL_Rect rgn, int thickness)
{
    SDL_SetRenderDrawColor(sdl, 200, 0, 0, 255);

    int bx = rgn.x - thickness;
    int by = rgn.y - thickness;
    int bw = rgn.w + 2 * thickness;
    int bh = rgn.h + 2 * thickness;

    SDL_Rect top = {bx, by, bw, thickness};
    SDL_Rect bottom = {bx, by + bh - thickness, bw, thickness};
    SDL_Rect left = {bx, by, thickness, bh};
    SDL_Rect right = {bx + bw - thickness, by, thickness, bh};
    SDL_RenderFillRect(sdl, &top);
    SDL_RenderFillRect(sdl, &bottom);
    SDL_RenderFillRect(sdl, &left);
    SDL_RenderFillRect(sdl, &right);
}

void game_render_editor_palette(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    int count = editor_system_get_palette_count(ctx->editor);
    int col1_count = PALETTE_COL1_COUNT;

    /* blockWindow / typeWindow 2px red borders (original/stage.c:273-279). */
    draw_panel_border(sdl, sdl2_region_get(SDL2RGN_EDITOR), BORDER_THICKNESS);
    draw_panel_border(sdl, sdl2_region_get(SDL2RGN_EDITOR_TYPE), BORDER_THICKNESS);

    for (int i = 0; i < count; i++)
    {
        const editor_palette_entry_t *entry = editor_system_get_palette_entry(ctx->editor, i);
        if (!entry)
            continue;

        const char *key = palette_entry_sprite_key(entry);
        if (!key)
            continue;

        sdl2_texture_info_t tex;
        if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
            continue;

        int in_col1 = i < col1_count;
        int row = in_col1 ? i : i - col1_count;
        int col_base = in_col1 ? PALETTE_COL1_CENTER_X : PALETTE_COL2_CENTER_X;
        int ex = col_base - tex.width / 2;
        /* Center each sprite within its row cell (original/editor.c:339:
         * y = y1 + ((editorRowHeight / 2) - (BlockInfo[i].height / 2))). */
        int ey = PALETTE_Y + row * PALETTE_ROW_PITCH + (PALETTE_ROW_PITCH / 2 - tex.height / 2);

        SDL_Rect dst = {ex, ey, tex.width, tex.height};
        SDL_RenderCopy(sdl, tex.texture, NULL, &dst);

        /* Composite overlay (DROP digit, RANDOM "- R -", BULLET 4-bullets)
         * shared with game_render_blocks per Copilot review F3.
         * hit_points=1 is a sentinel for editor preview — DROP_BLK shows "1". */
        render_block_composite(ctx, sdl, ex, ey, entry->block_type, 1);
    }

    /* "Active:" indicator (original/editor.c:256-268, SetCurrentSymbol) —
     * the only 1996 selection feedback; no per-swatch in-list highlight. */
    SDL_Rect type_rgn = sdl2_region_get(SDL2RGN_EDITOR_TYPE);
    SDL_Color active_label_color = {0, 200, 0, 255};
    sdl2_font_metrics_t label_m = {0, 0};
    int label_y = type_rgn.y + type_rgn.h / 2;
    if (sdl2_font_measure(ctx->font, SDL2F_FONT_DATA, "Active:", &label_m) == SDL2F_OK)
        label_y -= label_m.height / 2;
    sdl2_font_draw_shadow(ctx->font, SDL2F_FONT_DATA, "Active:", type_rgn.x + 10, label_y,
                          active_label_color);

    int selected = editor_system_get_selected_palette(ctx->editor);
    const editor_palette_entry_t *active_entry =
        editor_system_get_palette_entry(ctx->editor, selected);
    if (active_entry)
    {
        const char *akey = palette_entry_sprite_key(active_entry);
        if (akey)
        {
            sdl2_texture_info_t atex;
            if (sdl2_texture_get(ctx->texture, akey, &atex) == SDL2T_OK)
            {
                int ax = type_rgn.x + 65;
                int ay = type_rgn.y + type_rgn.h / 2 - atex.height / 2;
                SDL_Rect adst = {ax, ay, atex.width, atex.height};
                SDL_RenderCopy(sdl, atex.texture, NULL, &adst);
                render_block_composite(ctx, sdl, ax, ay, active_entry->block_type, 1);
            }
        }
    }
}

/*
 * Hit-test the editor palette at absolute pixel (mx, my).
 *
 * Uses the SAME geometry constants as game_render_editor_palette's render
 * loop above, so a click can never select a different entry than the one
 * rendered at that pixel.  The click region is the full row-band within a
 * column half (not the tight sprite rect) — clicking anywhere in a
 * swatch's cell selects it, matching the render loop's per-cell layout.
 *
 * Returns the palette index at (mx, my), or -1 if outside the palette.
 */
int game_render_editor_palette_index_at(const game_ctx_t *ctx, int mx, int my)
{
    if (mx < PALETTE_X || mx >= PALETTE_X + EDITOR_TOOL_WIDTH || my < PALETTE_Y)
        return -1;

    int col1_count = PALETTE_COL1_COUNT;
    int in_col1 = mx < PALETTE_COL_DIVIDER_X;
    int row = (my - PALETTE_Y) / PALETTE_ROW_PITCH;
    int index = in_col1 ? row : col1_count + row;

    if (in_col1 && row >= col1_count)
        return -1;

    int count = editor_system_get_palette_count(ctx->editor);
    if (index < 0 || index >= count)
        return -1;

    return index;
}

/*
 * Compute the rendered center (absolute pixel coords) of palette entry
 * `index`, using the same PALETTE_* constants as the render loop and
 * game_render_editor_palette_index_at.  Row centering is texture-size
 * independent — the render loop's ey = row_top + (pitch/2 - tex_h/2), so
 * ey + tex_h/2 == row_top + pitch/2 regardless of tex_h.  This is the
 * agreement anchor tests use to prove render and hit-test never diverge.
 */
void game_render_editor_palette_entry_center(const game_ctx_t *ctx, int index, int *cx, int *cy)
{
    (void)ctx;

    int col1_count = PALETTE_COL1_COUNT;
    int in_col1 = index < col1_count;
    int row = in_col1 ? index : index - col1_count;

    if (cx)
        *cx = in_col1 ? PALETTE_COL1_CENTER_X : PALETTE_COL2_CENTER_X;
    if (cy)
        *cy = PALETTE_Y + row * PALETTE_ROW_PITCH + PALETTE_ROW_PITCH / 2;
}

/* =========================================================================
 * EyeDude rendering
 * ========================================================================= */

void game_render_eyedude(const game_ctx_t *ctx)
{
    sfx_shake_pos_t origin = play_origin(ctx);
    eyedude_render_info_t info = eyedude_system_get_render_info(ctx->eyedude);
    if (!info.visible)
        return;

    /* Select sprite based on direction and frame */
    const char *key = NULL;
    if (info.dir == EYEDUDE_DIR_LEFT)
    {
        static const char *const left_keys[] = {SPR_GUY_LEFT_1, SPR_GUY_LEFT_2, SPR_GUY_LEFT_3,
                                                SPR_GUY_LEFT_4, SPR_GUY_LEFT_5, SPR_GUY_LEFT_6};
        key = left_keys[info.frame_index % 6];
    }
    else if (info.dir == EYEDUDE_DIR_RIGHT)
    {
        static const char *const right_keys[] = {SPR_GUY_RIGHT_1, SPR_GUY_RIGHT_2, SPR_GUY_RIGHT_3,
                                                 SPR_GUY_RIGHT_4, SPR_GUY_RIGHT_5, SPR_GUY_RIGHT_6};
        key = right_keys[info.frame_index % 6];
    }
    else if (info.dir == EYEDUDE_DIR_DEAD)
    {
        key = SPR_EYEDUDE_DEAD;
    }

    if (!key)
        return;

    sdl2_texture_info_t tex;
    if (sdl2_texture_get(ctx->texture, key, &tex) != SDL2T_OK)
        return;

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    SDL_Rect dst = {
        .x = origin.x + info.x - EYEDUDE_WC,
        .y = origin.y + info.y - EYEDUDE_HC,
        .w = EYEDUDE_WIDTH,
        .h = EYEDUDE_HEIGHT,
    };
    SDL_RenderCopy(sdl, tex.texture, NULL, &dst);
}

/* =========================================================================
 * Border glow rendering — ambient color cycling on the play area border
 * ========================================================================= */

void game_render_border_glow(const game_ctx_t *ctx)
{
    /* Read-only — the glow animation is advanced only by the attract/menu
     * mode update handlers (sfx_system_update_glow), never during gameplay
     * (BorderGlow is attract-only in the original; original/sfx.c). */
    sfx_glow_state_t glow = sfx_system_get_glow_state(ctx->sfx);

    /* Map color_index (0-6) to intensity (100-255) */
    int intensity = 100 + (glow.color_index * 155 / (SFX_GLOW_STEPS - 1));

    /* SPECIAL_NO_WALLS forces a green border (matches
     * original/special.c:138-148 ToggleWallsOn — XSetWindowBorder green
     * when no-walls active, red when walls on).  The intensity cycle
     * still applies, giving a pulsing green for the duration. */
    int use_green = glow.use_green || special_system_is_active(ctx->special, SPECIAL_NO_WALLS);

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    if (use_green)
        SDL_SetRenderDrawColor(sdl, 0, (Uint8)intensity, 0, 255);
    else
        SDL_SetRenderDrawColor(sdl, (Uint8)intensity, 0, 0, 255);

    int bx = PLAY_AREA_X - BORDER_THICKNESS;
    int by = PLAY_AREA_Y - BORDER_THICKNESS;
    int bw = PLAY_AREA_W + 2 * BORDER_THICKNESS;
    int bh = PLAY_AREA_H + 2 * BORDER_THICKNESS;

    SDL_Rect top = {bx, by, bw, BORDER_THICKNESS};
    SDL_Rect bottom = {bx, by + bh - BORDER_THICKNESS, bw, BORDER_THICKNESS};
    SDL_Rect left = {bx, by, BORDER_THICKNESS, bh};
    SDL_Rect right = {bx + bw - BORDER_THICKNESS, by, BORDER_THICKNESS, bh};
    SDL_RenderFillRect(sdl, &top);
    SDL_RenderFillRect(sdl, &bottom);
    SDL_RenderFillRect(sdl, &left);
    SDL_RenderFillRect(sdl, &right);
}

/* =========================================================================
 * Devil eyes rendering
 * ========================================================================= */

void game_render_deveyes(const game_ctx_t *ctx)
{
    sfx_shake_pos_t origin = play_origin(ctx);
    sfx_deveye_info_t info = sfx_system_get_deveye_info(ctx->sfx);
    if (!info.active)
        return;

    static const char *const eye_keys[] = {SPR_EYEDUDE,   SPR_EYEDUDE_1, SPR_EYEDUDE_2,
                                           SPR_EYEDUDE_3, SPR_EYEDUDE_4, SPR_EYEDUDE_5};
    int fi = info.frame_index % SFX_DEVEYE_FRAMES;
    sdl2_texture_info_t tex;
    if (sdl2_texture_get(ctx->texture, eye_keys[fi], &tex) != SDL2T_OK)
        return;

    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);
    SDL_Rect dst = {
        .x = origin.x + info.x,
        .y = origin.y + info.y,
        .w = SFX_DEVEYE_WIDTH,
        .h = SFX_DEVEYE_HEIGHT,
    };
    SDL_RenderCopy(sdl, tex.texture, NULL, &dst);
}

/* =========================================================================
 * Message bar rendering — status text below the play area
 * ========================================================================= */

/* messWindow: x=35, y=655, w=247, h=30 */
#define MESSAGE_AREA_X OFFSET_X
#define MESSAGE_AREA_Y 655
#define MESSAGE_AREA_W 247

void game_render_messages(const game_ctx_t *ctx)
{
    const char *text = message_system_get_text(ctx->message);
    if (!text || text[0] == '\0')
        return;

    SDL_Color green = {0, 190, 0, 255};
    sdl2_font_draw_shadow(ctx->font, SDL2F_FONT_TEXT, text, MESSAGE_AREA_X + 5, MESSAGE_AREA_Y + 5,
                          green);
}

/* =========================================================================
 * Timer display — seconds remaining, right side below play area
 * ========================================================================= */

/* timeWindow: x=477, y=655, w=61, h=35 */
#define TIMER_AREA_X 477
#define TIMER_AREA_Y 655

void game_render_timer(const game_ctx_t *ctx)
{
    sdl2_state_mode_t effective_mode = sdl2_state_current(ctx->state);
    if (effective_mode == SDL2ST_DIALOGUE)
        effective_mode = sdl2_state_saved_mode(ctx->state);

    int seconds_remaining;
    if (effective_mode == SDL2ST_EDIT)
    {
        /* The editor never counts down (it never runs the gameplay tick) --
         * show the loaded level's full time bonus, statically, matching
         * DoLoadLevel's timeWindow population (original/editor.c:196-201,
         * original/file.c:366).  Gate on the editor's own value, not
         * ctx->time_bonus_total, so a level with no gameplay history yet
         * still shows its timer. */
        seconds_remaining = level_system_get_time_bonus(ctx->level);
        if (seconds_remaining <= 0)
            return; /* No timer for this level */
    }
    else
    {
        if (ctx->time_bonus_total <= 0)
            return; /* No timer for this level */
        seconds_remaining = ctx->time_remaining;
    }

    /* Format as MM:SS to match legacy DrawLevelTimeBonus */
    int minutes = seconds_remaining / 60;
    int seconds = seconds_remaining % 60;
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", minutes, seconds);

    /* Color thresholds match legacy: <=10s red, <=60s yellow, else green */
    SDL_Color color;
    if (seconds_remaining <= 10)
        color = (SDL_Color){255, 50, 50, 255}; /* Red — critical */
    else if (seconds_remaining <= 60)
        color = (SDL_Color){255, 255, 50, 255}; /* Yellow — getting low */
    else
        color = (SDL_Color){50, 255, 50, 255}; /* Green — plenty of time */

    /* Legacy uses titleFont (bold 24pt) with shadow at (2,7) then color at (0,5) */
    sdl2_font_draw_shadow(ctx->font, SDL2F_FONT_TITLE, buf, TIMER_AREA_X, TIMER_AREA_Y + 5, color);
}

/* =========================================================================
 * Specials panel rendering — 8 power-up labels below the play area
 * ========================================================================= */

/* specialWindow: x=292, y=655, w=180, h=35 — original/stage.c:263 */
#define SPECIAL_PANEL_ORIGIN_X 292
#define SPECIAL_PANEL_ORIGIN_Y 655

void game_render_specials_coords(int lh, const special_label_info_t *labels, int i, int *abs_x,
                                 int *abs_y)
{
    *abs_x = SPECIAL_PANEL_ORIGIN_X + labels[i].col_x;
    *abs_y = SPECIAL_PANEL_ORIGIN_Y + SPECIAL_ROW0_Y + labels[i].row * (lh + SPECIAL_GAP);
}

void game_render_specials(const game_ctx_t *ctx)
{
    if (ctx->special == NULL || ctx->paddle == NULL)
        return;

    int reverse_on = paddle_system_get_reverse(ctx->paddle);
    special_label_info_t labels[SPECIAL_COUNT];
    special_system_get_labels(ctx->special, reverse_on, labels);

    int lh = sdl2_font_line_height(ctx->font, SDL2F_FONT_COPY);
    SDL_Color yellow = {255, 255, 50, 255};
    SDL_Color white = {255, 255, 255, 255};

    for (int i = 0; i < SPECIAL_COUNT; i++)
    {
        int abs_x;
        int abs_y;
        game_render_specials_coords(lh, labels, i, &abs_x, &abs_y);
        SDL_Color color = labels[i].active ? yellow : white;
        sdl2_font_draw_shadow(ctx->font, SDL2F_FONT_COPY, labels[i].label, abs_x, abs_y, color);
    }
}

/* =========================================================================
 * Dialogue overlay — modal text input box
 * ========================================================================= */

static void game_render_dialogue(const game_ctx_t *ctx)
{
    SDL_Renderer *sdl = sdl2_renderer_get(ctx->renderer);

    dialogue_state_t state = dialogue_system_get_state(ctx->dialogue);
    if (state == DIALOGUE_STATE_NONE || state == DIALOGUE_STATE_FINISHED)
        return;

    /* Position matches original/stage.c:282-285:
     * x = ((PLAY_WIDTH + MAIN_WIDTH) / 2) - (DIALOGUE_WIDTH / 2) = 92
     * y = ((PLAY_HEIGHT + MAIN_HEIGHT) / 2) - (DIALOGUE_HEIGHT / 2) = 295 */
    int bw = DIALOGUE_WIDTH;
    int bh = DIALOGUE_HEIGHT;
    int bx = 92;
    int by = 295;

    /* 1. Stone tile background — original/dialogue.c:165 DrawStageBackground */
    sdl2_texture_info_t bg;
    if (sdl2_texture_get(ctx->texture, SPR_BGRND_MAIN, &bg) == SDL2T_OK && bg.width > 0 &&
        bg.height > 0)
    {
        for (int ty = by; ty < by + bh; ty += bg.height)
        {
            for (int tx = bx; tx < bx + bw; tx += bg.width)
            {
                int dw = bg.width;
                int dh = bg.height;
                if (tx + dw > bx + bw)
                    dw = bx + bw - tx;
                if (ty + dh > by + bh)
                    dh = by + bh - ty;
                SDL_Rect src = {0, 0, dw, dh};
                SDL_Rect dst = {tx, ty, dw, dh};
                SDL_RenderCopy(sdl, bg.texture, &src, &dst);
            }
        }
    }

    /* 2. Red border (4px) — original/stage.c:284 border_width=4, red */
    SDL_SetRenderDrawColor(sdl, 200, 0, 0, 255);
    SDL_Rect border_top = {bx, by, bw, 4};
    SDL_Rect border_bot = {bx, by + bh - 4, bw, 4};
    SDL_Rect border_lft = {bx, by, 4, bh};
    SDL_Rect border_rgt = {bx + bw - 4, by, 4, bh};
    SDL_RenderFillRect(sdl, &border_top);
    SDL_RenderFillRect(sdl, &border_bot);
    SDL_RenderFillRect(sdl, &border_lft);
    SDL_RenderFillRect(sdl, &border_rgt);

    /* 3. Icon — original/dialogue.c:176 RenderShape at (2, 4) */
    sdl2_texture_info_t icon;
    if (sdl2_texture_get(ctx->texture, SPR_TEXT, &icon) == SDL2T_OK)
    {
        SDL_Rect dst = {bx + 2, by + 4, icon.width, icon.height};
        SDL_RenderCopy(sdl, icon.texture, NULL, &dst);
    }

    /* 4. Green shadow message — original/dialogue.c:169 y=10 */
    const char *msg = dialogue_system_get_message(ctx->dialogue);
    if (msg != NULL && msg[0] != '\0')
    {
        SDL_Color green = {0, 200, 0, 255};
        sdl2_font_metrics_t m;
        int msg_x = bx + 10;
        if (sdl2_font_measure(ctx->font, SDL2F_FONT_TEXT, msg, &m) == SDL2F_OK)
            msg_x = bx + (bw - m.width) / 2;
        sdl2_font_draw_shadow(ctx->font, SDL2F_FONT_TEXT, msg, msg_x, by + 10, green);
    }

    /* 5. White separator — original/dialogue.c:187 DrawLine y=45, 2px */
    SDL_SetRenderDrawColor(sdl, 255, 255, 255, 255);
    SDL_Rect sep = {bx + 10, by + 45, bw - 20, 2};
    SDL_RenderFillRect(sdl, &sep);

    /* 6. Input area — original/dialogue.c:234-242 */
    const char *input = dialogue_system_get_input(ctx->dialogue);
    if (input != NULL && input[0] != '\0')
    {
        SDL_Color yellow = {255, 255, 0, 255};
        sdl2_font_metrics_t m = {0, 0};
        int inp_x = bx + 10;
        if (sdl2_font_measure(ctx->font, SDL2F_FONT_TEXT, input, &m) == SDL2F_OK)
            inp_x = bx + (bw - m.width) / 2;
        sdl2_font_draw_shadow(ctx->font, SDL2F_FONT_TEXT, input, inp_x, by + 70, yellow);

        /* Cursor after text */
        SDL_SetRenderDrawColor(sdl, 255, 255, 255, 255);
        SDL_Rect cursor = {inp_x + m.width, by + 70, 2, 16};
        SDL_RenderFillRect(sdl, &cursor);
    }
    else
    {
        /* Question mark icon when input is empty — original uses (DIALOGUE_WIDTH/2)-16 */
        sdl2_texture_info_t qmark;
        if (sdl2_texture_get(ctx->texture, SPR_QUESTION, &qmark) == SDL2T_OK)
        {
            SDL_Rect dst = {bx + bw / 2 - 16, by + 70, qmark.width, qmark.height};
            SDL_RenderCopy(sdl, qmark.texture, NULL, &dst);
        }
    }
}

void game_render_draw_frame(const game_ctx_t *ctx)
{
    sdl2_renderer_clear(ctx->renderer);

    sdl2_state_mode_t mode = sdl2_state_current(ctx->state);
    render_main_background(ctx, mode);

    switch (mode)
    {
        case SDL2ST_PRESENTS:
            game_render_presents(ctx);
            break;

        /* Attract-mode screens: each renderer draws inner content only.
         * Outer shell (HUD) is rendered once after the switch. */
        case SDL2ST_INTRO:
            game_render_intro(ctx);
            break;
        case SDL2ST_INSTRUCT:
            game_render_instruct(ctx);
            break;
        case SDL2ST_DEMO:
            game_render_demo(ctx);
            break;
        case SDL2ST_PREVIEW:
            game_render_background(ctx);
            game_render_preview(ctx);
            break;
        case SDL2ST_KEYS:
            game_render_keys(ctx);
            break;
        case SDL2ST_KEYSEDIT:
            game_render_keysedit(ctx);
            break;
        case SDL2ST_HIGHSCORE:
            game_render_highscore(ctx);
            break;

        case SDL2ST_BONUS:
            game_render_bonus(ctx);
            break;

        case SDL2ST_DIALOGUE:
        {
            /* Render the underlying mode behind the dialogue overlay.
             * Q fires from any mode except EDIT, so the saved mode can
             * be GAME, PAUSE, INTRO, INSTRUCT, DEMO, etc. */
            sdl2_state_mode_t saved = sdl2_state_saved_mode(ctx->state);
            switch (saved)
            {
                case SDL2ST_HIGHSCORE:
                    game_render_highscore(ctx);
                    break;
                case SDL2ST_GAME:
                case SDL2ST_PAUSE:
                    game_render_background(ctx);
                    game_render_playfield(ctx);
                    /* BorderGlow is attract/menu-only in the original
                     * (original/sfx.c); handleGameMode never calls it, so
                     * gameplay under the dialogue overlay shows the static
                     * red/green border drawn by game_render_playfield()
                     * (original/special.c:141,146). */
                    game_render_eyedude(ctx);
                    game_render_deveyes(ctx);
                    break;
                case SDL2ST_INTRO:
                    game_render_intro(ctx);
                    break;
                case SDL2ST_INSTRUCT:
                    game_render_instruct(ctx);
                    break;
                case SDL2ST_DEMO:
                    game_render_demo(ctx);
                    break;
                case SDL2ST_PREVIEW:
                    game_render_background(ctx);
                    game_render_preview(ctx);
                    break;
                case SDL2ST_KEYS:
                    game_render_keys(ctx);
                    break;
                case SDL2ST_KEYSEDIT:
                    game_render_keysedit(ctx);
                    break;
                case SDL2ST_BONUS:
                    game_render_bonus(ctx);
                    break;
                case SDL2ST_PRESENTS:
                    game_render_presents(ctx);
                    break;
                default:
                    break;
            }
            game_render_dialogue(ctx);
            break;
        }

        case SDL2ST_GAME:
        case SDL2ST_PAUSE:
            /* Play area background (level-specific tile) */
            game_render_background(ctx);
            /* Playfield border + blocks + paddle + balls + bullets (clipped) */
            game_render_playfield(ctx);
            /* BorderGlow is attract/menu-only in the original
             * (original/sfx.c); handleGameMode never calls it, so gameplay
             * shows the static red/green border drawn by
             * game_render_playfield() above (original/special.c:141,146),
             * matching the original's unanimated playWindow border. */
            /* EyeDude character (inside play area, after clip removed) */
            game_render_eyedude(ctx);
            /* Devil eyes blink animation */
            game_render_deveyes(ctx);
            /* Score and status */
            game_render_score(ctx);
            /* Lives and level */
            game_render_lives(ctx);
            /* Message bar and timer */
            game_render_messages(ctx);
            game_render_timer(ctx);
            /* Specials panel */
            game_render_specials(ctx);
            break;

        case SDL2ST_EDIT:
            /* Editor: show grid background + blocks + palette.
             * Grid drawn BEFORE blocks (RedrawEditorArea,
             * original/editor.c:206-216: DrawStageBackground ->
             * DrawEditorGrid -> RedrawAllBlocks), so block sprites paint
             * over the grid lines in occupied cells; the grid is visible
             * only in empty cells, matching the original.  Gated off
             * during play-test per editor.c:210-211. */
            game_render_background(ctx);
            if (editor_system_get_state(ctx->editor) != EDITOR_STATE_TEST)
                game_render_editor_grid(ctx);
            game_render_playfield(ctx);
            game_render_editor_palette(ctx);
            break;

        default:
            break;
    }

    /* Outer shell: HUD elements shared by all attract modes.
     * Matches the original's always-mapped X11 sub-windows
     * (scoreWindow, levelWindow, messWindow, specialWindow).
     * Also render when in dialogue over an attract mode (highscore entry). */
    sdl2_state_mode_t effective = mode;
    if (mode == SDL2ST_DIALOGUE)
        effective = sdl2_state_saved_mode(ctx->state);

    if (effective == SDL2ST_INTRO || effective == SDL2ST_INSTRUCT || effective == SDL2ST_DEMO ||
        effective == SDL2ST_PREVIEW || effective == SDL2ST_KEYS || effective == SDL2ST_KEYSEDIT ||
        effective == SDL2ST_HIGHSCORE || effective == SDL2ST_BONUS || effective == SDL2ST_EDIT)
    {
        game_render_score(ctx);
        game_render_lives(ctx);
        game_render_messages(ctx);
        game_render_timer(ctx);
        game_render_specials(ctx);

        if (effective == SDL2ST_INTRO || effective == SDL2ST_KEYS)
            game_render_deveyes(ctx);
    }
}

void game_render_frame(const game_ctx_t *ctx)
{
    game_render_draw_frame(ctx);
    sdl2_renderer_present(ctx->renderer);
}
