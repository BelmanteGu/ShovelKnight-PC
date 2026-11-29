/* Touching a menu item: the game's cursor is walked to the touched place, then confirmed.
 *
 * What it does: every menu of the game marks its choice in the same light blue (the shovel cursor on the title, the
 * [ ] brackets elsewhere, the letter box on the name screen). After a tap, the picture is read back now and again:
 * the blue marks are grouped into bands of rows; the d-pad is pressed once and the band that moved is the cursor
 * (headers in the same blue stay put). Then it keeps stepping toward the touched point (down/up, or left/right when
 * the cursor moves sideways) until the touched point is within half a step of the cursor, and presses A. It needs no
 * knowledge of each menu's items; it gives up after 40 steps or when the cursor stops moving.
 * What it does not do: decide when a screen is a menu (touch.c), or anything while nothing was touched.
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengles2.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "hle.h"

void touch_pulse(int button);                                  /* touch.c: a button pressed for a few frames */

#define MAXB 32
typedef struct { float x0, x1, y0, y1; int n; } Band;

static int active, phase, wait_frames, steps, last_dir, flips;
static float tx, ty, step_px;
static Band before[MAXB];
static int nbefore;

static int is_blue(const uint8_t *p) {                         /* the game's light blue, 0x3CBCFC */
    return p[2] > 200 && p[1] > 140 && p[1] < 230 && p[0] < 130;
}

/* blue pixels of the frame grouped into horizontal bands (rows read every 2 pixels) */
static int scan(Band *b, int w, int h) {
    uint8_t *px = malloc((size_t)w * h * 4);
    if (!px) return 0;
    GLint fbo;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
    int n = 0, open = 0, gap = 0;
    for (int y = 0; y < h; y += 2) {
        const uint8_t *row = px + 4 * (size_t)(h - 1 - y) * w;  /* top-down */
        int cnt = 0, x0 = w, x1 = -1;
        for (int x = 0; x < w; x += 2)
            if (is_blue(row + 4 * x)) { cnt++; if (x < x0) x0 = x; if (x > x1) x1 = x; }
        if (cnt) {
            if (!open && n < MAXB) { b[n] = (Band){(float)x0, (float)x1, (float)y, (float)y, 0}; open = 1; n++; }
            if (open) {
                Band *c = &b[n - 1];
                if (x0 < c->x0) c->x0 = (float)x0;
                if (x1 > c->x1) c->x1 = (float)x1;
                c->y1 = (float)y;
                c->n += cnt;
            }
            gap = 0;
        } else if (open && ++gap > 3) open = 0;
    }
    free(px);
    int k = 0;                                                  /* specks are not a cursor */
    for (int i = 0; i < n; i++) if (b[i].n >= 6) b[k++] = b[i];
    return k;
}

static int same(const Band *a, const Band *b) {
    return fabsf(a->y0 - b->y0) < 3 && fabsf(a->y1 - b->y1) < 3 && fabsf(a->x0 - b->x0) < 3 && fabsf(a->x1 - b->x1) < 3;
}

enum { DOWN = SDL_GAMEPAD_BUTTON_DPAD_DOWN, UP = SDL_GAMEPAD_BUTTON_DPAD_UP, RIGHT = SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
       LEFT = SDL_GAMEPAD_BUTTON_DPAD_LEFT };
static void press(int dir) {
    touch_pulse(dir);
    last_dir = dir;
    wait_frames = 12;
    extern uint32_t pad_dbg_calls, pad_dbg_on;
    if (getenv("SK_LOG_EVENTS")) fprintf(stderr, "usf: menu touch: press %d (pad reads %u, pressed %u)\n", dir, pad_dbg_calls, pad_dbg_on);
}

void menu_touch_tap(float x, float y);
void menu_touch_tap(float x, float y) {
    tx = x; ty = y;
    active = 1; phase = 0; steps = 0; flips = 0; last_dir = 0; step_px = 0;
}
int menu_touch_busy(void);
int menu_touch_busy(void) { return active; }

/* once a frame from touch.c, before the controls are drawn */
void menu_touch_frame(int w, int h);
void menu_touch_frame(int w, int h) {
    if (!active) return;
    if (wait_frames > 0) { wait_frames--; return; }
    if (phase == 0) {                                           /* the marks as they are, then a first step */
        nbefore = scan(before, w, h);
        if (getenv("SK_LOG_EVENTS")) {
            fprintf(stderr, "usf: menu touch: %d blue bands\n", nbefore);
            for (int i = 0; i < nbefore; i++) fprintf(stderr, "  band y %.0f-%.0f x %.0f-%.0f n %d\n", before[i].y0, before[i].y1, before[i].x0, before[i].x1, before[i].n);
        }
        if (!nbefore) { active = 0; touch_pulse(SDL_GAMEPAD_BUTTON_SOUTH); return; }   /* no cursor seen: just confirm */
        phase = 1;
        press(DOWN);
        return;
    }
    Band now[MAXB];
    int n = scan(now, w, h), moved = -1;
    for (int i = 0; i < n && moved < 0; i++) {
        int found = 0;
        for (int j = 0; j < nbefore; j++) if (same(&now[i], &before[j])) found = 1;
        if (!found) moved = i;
    }
    if (moved < 0) {                                            /* that way the cursor does not go: try sideways */
        if (last_dir == DOWN && steps == 0) { press(RIGHT); steps++; return; }
        if (last_dir == RIGHT && steps == 1) { press(UP); steps++; return; }
        active = 0;
        return;
    }
    Band c = now[moved];
    int vertical = last_dir == DOWN || last_dir == UP;
    for (int j = 0; j < nbefore; j++) {                         /* the step size: where it was before */
        int match = 0;
        for (int i = 0; i < n; i++) if (same(&now[i], &before[j])) match = 1;
        if (!match) {
            float d = vertical ? fabsf((before[j].y0 + before[j].y1) / 2 - (c.y0 + c.y1) / 2)
                               : fabsf((before[j].x0 + before[j].x1) / 2 - (c.x0 + c.x1) / 2);
            if (d > 2 && d < (vertical ? h : w) / 2.0f) step_px = d;
            break;
        }
    }
    memcpy(before, now, sizeof(Band) * (size_t)n);
    nbefore = n;
    float cy = (c.y0 + c.y1) / 2, cx = (c.x0 + c.x1) / 2, half = step_px > 0 ? step_px / 2 : (c.y1 - c.y0);
    float off = vertical ? ty - cy : tx - cx;
    if (fabsf(off) <= half) { active = 0; touch_pulse(SDL_GAMEPAD_BUTTON_SOUTH); return; }
    int dir = vertical ? (off > 0 ? DOWN : UP) : (off > 0 ? RIGHT : LEFT);
    if (last_dir && dir != last_dir && ++flips > 2) { active = 0; return; }   /* between two items: leave it */
    if (++steps > 40) { active = 0; return; }
    press(dir);
}
