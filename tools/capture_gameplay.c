/* Link with the original game objects, renaming only their main entry point.
 * Read the mapped X11 play window after actual draw and collision calls. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "ball.h"
#include "blocks.h"
#include "eyedude.h"
#include "gun.h"
#include "init.h"
#include "main.h"
#include "paddle.h"
#include "score.h"
#include "special.h"
#include "stage.h"

static Display *display;

static void capture(const char *name, int index, int x, int y, int w, int h)
{
    assert(w > 0 && h > 0);
    XImage *image = XGetImage(display, playWindow, x, y, (unsigned)w, (unsigned)h, AllPlanes,
                              ZPixmap);
    assert(image && image->red_mask == 0xff0000 && image->green_mask == 0xff00 &&
           image->blue_mask == 0xff);
    char path[80];
    snprintf(path, sizeof(path), "%s-%d.ppm", name, index);
    FILE *out = fopen(path, "wb");
    assert(out);
    fprintf(out, "P6\n%d %d\n255\n", w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
        {
            unsigned long rgb = XGetPixel(image, i, j);
            fputc((rgb >> 16) & 255, out);
            fputc((rgb >> 8) & 255, out);
            fputc(rgb & 255, out);
        }
    if (ferror(out) || fclose(out) != 0)
    {
        perror(path);
        exit(EXIT_FAILURE);
    }
    XDestroyImage(image);
}

static void ball(int x, int y, int dx, int dy)
{
    ClearAllBalls();
    balls[0] = (BALL){.active = True,
                      .ballState = BALL_ACTIVE,
                      .oldx = x,
                      .ballx = x,
                      .oldy = y,
                      .bally = y,
                      .dx = dx,
                      .dy = dy,
                      .radius = BALL_WC,
                      .mass = MIN_BALL_MASS,
                      .lastPaddleHitFrame = 5000};
}

static void movement(int speed)
{
    XClearWindow(display, playWindow);
    speedLevel = speed;
    ball(100, 150, 3, 4);
    for (frame = 5; frame <= 80; frame += 5)
    {
        Killer = frame == 65;
        HandleBallMode(display, playWindow);
        if (frame % BALL_ANIM_RATE != 10)
            capture(speed == 1 ? "slow" : "fast", frame, balls[0].ballx - 30, balls[0].bally - 30,
                    60, 60);
    }
    ClearAllBalls();
}

static void impacts(void)
{
    XClearWindow(display, playWindow);
    currentPaddleSize = PADDLE_HUGE;
    ResetPaddleStart(display, playWindow);
    ball(paddlePos, 537, 0, 4);
    frame = 5;
    SetTheScore(0);
    HandleBallMode(display, playWindow);
    assert(score == PADDLE_HIT_SCORE);
    capture("paddle", 0, paddlePos - 40, PLAY_HEIGHT - DIST_BASE, 80, 20);
    ClearAllBalls();
    XClearWindow(display, playWindow);
    frame = 0;
    shootBullet(display, playWindow);
    for (frame = 1; frame <= 337; frame++)
    {
        HandleBulletMode(display, playWindow);
        if (frame == 237 || frame == 336 || frame == 337)
            capture("tink", frame, paddlePos - 8, 0, 16, 10);
    }
}

static void eye(int bullet)
{
    XClearWindow(display, playWindow);
    ClearAllBalls();
    srand(1);
    ChangeEyeDudeMode(EYEDUDE_RESET);
    HandleEyeDudeMode(display, playWindow);
    for (frame = 0; frame <= 24 * EYEDUDE_FRAME_RATE; frame += EYEDUDE_FRAME_RATE)
        HandleEyeDudeMode(display, playWindow);
    int x, y;
    GetEyeDudePosition(&x, &y);
    assert(x == 104 && y == 16);
    capture(bullet ? "bullet" : "ball", 0, x - 16, 0, 32, 32);
    SetTheScore(0);
    if (bullet)
    {
        paddlePos = x;
        shootBullet(display, playWindow);
        for (frame = 3; frame <= 240 && getEyeDudeMode() == EYEDUDE_WALK; frame += 3)
            HandleBulletMode(display, playWindow);
    }
    else
    {
        ball(x, 45, 0, -4);
        frame = 5;
        HandleBallMode(display, playWindow);
    }
    assert(getEyeDudeMode() == EYEDUDE_DIE);
    HandleEyeDudeMode(display, playWindow);
    assert(getEyeDudeMode() == EYEDUDE_NONE && score == EYEDUDE_HIT_BONUS);
    capture(bullet ? "bullet" : "ball", 1, x - 16, 0, 32, 32);
}

int main(void)
{
    char *args[] = {"xboing", "-usedefcmap", NULL};
    display = InitialiseGame(args, 2);
    MapAllWindows(display);
    XSetWindowBackground(display, playWindow, 0x101020);
    colWidth = PLAY_WIDTH / MAX_COL;
    rowHeight = PLAY_HEIGHT / MAX_ROW;
    ClearBlockArray();
    ChangeEyeDudeMode(EYEDUDE_NONE);
    movement(1);
    movement(9);
    impacts();
    eye(0);
    eye(1);
    XClearWindow(display, playWindow);
    frame = 10;
    for (int type = RED_BLK; type <= BONUS_BLK; type++)
    {
        if (type == RANDOM_BLK || type == DYNAMITE_BLK || type == HYPERSPACE_BLK)
            continue;
        int row = type / MAX_COL, col = type % MAX_COL;
        AddNewBlock(display, playWindow, row, col, type, 0, True);
        DrawBlock(display, playWindow, row, col, KILL_BLK);
    }
    for (frame = 10; frame <= 30; frame += 10)
    {
        ExplodeBlocksPending(display, playWindow);
        capture("blocks", frame, 0, 0, PLAY_WIDTH, 4 * rowHeight);
    }
    XCloseDisplay(display);
    return 0;
}
