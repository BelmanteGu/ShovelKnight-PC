/* The game's static SDL2 (2.0.10) video API answered with native SDL3: the window, displays and modes, the cursor,
 * the clipboard and message boxes.
 *
 * What it does: each n_SDL_<name> replaces the lifted SDL2 function of that name (tools/lift/natives.txt; the lifter
 * calls it when it exists). The game has one window: SDL_CreateWindow makes an SDL3 window with an OpenGL ES 2
 * profile (hle_gl.c answers the game's EGL calls on it) and hands the game a small guest object standing for it.
 * Fullscreen is always the desktop's (no mode change). SDL2 structures are written with their 32-bit layouts.
 * What it does not do: events and input (sdl_events.c), gamepads (sdl_pad.c), the SDL render API (not used).
 */
#include <SDL3/SDL.h>
#include <string.h>

#include "game.h"
#include "hle.h"
#include "sdl2.h"

SDL_Window *sk_window;                                          /* the game's window (hle_gl.c, sdl_events.c) */
uint32_t sk_window_guest;                                       /* the guest object the game holds for it */
static uint32_t window_data[8][2];                              /* SDL_SetWindowData: (name hash, value) */

#define N(name) uint32_t n_SDL_##name(CPU *c, uint32_t a)
#define W2H(g) ((g) && (g) == sk_window_guest ? sk_window : NULL)

static SDL_DisplayID display_of(int index) {
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    SDL_DisplayID id = ids && index >= 0 && index < n ? ids[index] : SDL_GetPrimaryDisplay();
    SDL_free(ids);
    return id;
}
/* Android: the "display" the game sees is the window's own pixel size. SDL's display mode there is the app area
 * Android reports, which can leave out the camera cutout (a Galaxy A32: about 2200 of 2400): the game centred its
 * picture in that narrower area, so it sat off centre on the real screen. */
static int android_size(int *w, int *h) {
#ifdef __ANDROID__
    if (sk_window && SDL_GetWindowSizeInPixels(sk_window, w, h) && *w > 0 && *h > 0) return 1;
#endif
    (void)w; (void)h;
    return 0;
}
static void put_mode(uint32_t g, const SDL_DisplayMode *m) {    /* SDL2: format, w, h, refresh_rate, driverdata */
    int aw = 0, ah = 0, an = android_size(&aw, &ah);
    W32(g, 0x16362004u);                                        /* SDL_PIXELFORMAT_RGB888 */
    W32(g + 4, (uint32_t)(an ? aw : m ? m->w : 1920));
    W32(g + 8, (uint32_t)(an ? ah : m ? m->h : 1080));
    W32(g + 12, (uint32_t)(m && m->refresh_rate > 0 ? (int)(m->refresh_rate + 0.5f) : 60));
    W32(g + 16, 0);
}

N(CreateWindow) {                                               /* (title, x, y, w, h, flags) */
    (void)c;
    uint32_t flags = ARG(5);
    int w = (int)ARG(3), h = (int)ARG(4);
    const char *res = getenv("SK_RES");                         /* SK_RES=WxH: the window size, whatever the game asks */
    if (res) sscanf(res, "%dx%d", &w, &h);
    if (sk_window) { usf_log("SDL_CreateWindow: a second window (ignored)\n"); return sk_window_guest; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_WindowFlags f = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
    if (flags & SDL2_WINDOW_FULLSCREEN) f |= SDL_WINDOW_FULLSCREEN;
#ifdef __ANDROID__
    f |= SDL_WINDOW_FULLSCREEN;                                 /* a phone has no windowed mode */
#endif
    if (flags & SDL2_WINDOW_BORDERLESS) f |= SDL_WINDOW_BORDERLESS;
    if ((flags & SDL2_WINDOW_HIDDEN) || g_headless) f |= SDL_WINDOW_HIDDEN;
    if (getenv("SK_WINDOWED")) f &= ~(SDL_WindowFlags)SDL_WINDOW_FULLSCREEN;
    sk_window = SDL_CreateWindow(GAME_TITLE, w > 0 ? w : 1280, h > 0 ? h : 720, f);
    if (!sk_window) { fprintf(stderr, "usf: SDL_CreateWindow: %s\n", SDL_GetError()); return 0; }
#ifdef __ANDROID__
    {   /* the surface starts at the app area (a Galaxy A32: 2194x1017, without the navigation bar and the camera
         * cutout) and grows to the whole screen a moment later, once fullscreen applies. The game reads the size
         * once, here, and lays its picture out in it (off centre and short otherwise): wait for the full screen
         * (the display's own mode), up to 1.5 s */
        const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(sk_window));
        int pw = 0, ph = 0, waited = 0;
        for (; waited < 1500; waited += 10) {
            SDL_PumpEvents();
            SDL_GetWindowSizeInPixels(sk_window, &pw, &ph);
            if (dm && pw >= dm->w && ph >= dm->h) break;
            SDL_Delay(10);
        }
        fprintf(stderr, "usf: surface %dx%d after %d ms (display %dx%d)\n", pw, ph, waited, dm ? dm->w : 0, dm ? dm->h : 0);
    }
#endif
    sk_window_guest = gcalloc(256);
    fprintf(stderr, "usf: window %dx%d flags %08x (%s)\n", w, h, flags, ARG(0) ? STR(ARG(0)) : "");
    return sk_window_guest;
}
N(DestroyWindow) {
    (void)c;
#ifdef __ANDROID__
    (void)a;                       /* kept: the game makes a new one when the screen mode changes; it gets this one back */
#else
    if (W2H(ARG(0))) { SDL_DestroyWindow(sk_window); sk_window = NULL; }
#endif
    return 0;
}
N(GetWindowID) { (void)c; return W2H(ARG(0)) ? 1 : 0; }
N(GetWindowFromID) { (void)c; return ARG(0) == 1 ? sk_window_guest : 0; }
N(GetWindowFlags) {
    (void)c;
    if (!W2H(ARG(0))) return 0;
    SDL_WindowFlags f = SDL_GetWindowFlags(sk_window);
    uint32_t r = SDL2_WINDOW_OPENGL;
    if (f & SDL_WINDOW_FULLSCREEN) r |= SDL2_WINDOW_FULLSCREEN_DESKTOP;
    r |= (f & SDL_WINDOW_HIDDEN) ? SDL2_WINDOW_HIDDEN : SDL2_WINDOW_SHOWN;
    if (f & SDL_WINDOW_BORDERLESS) r |= SDL2_WINDOW_BORDERLESS;
    if (f & SDL_WINDOW_RESIZABLE) r |= SDL2_WINDOW_RESIZABLE;
    if (f & SDL_WINDOW_MINIMIZED) r |= SDL2_WINDOW_MINIMIZED;
    if (f & SDL_WINDOW_MAXIMIZED) r |= SDL2_WINDOW_MAXIMIZED;
    if (f & SDL_WINDOW_INPUT_FOCUS) r |= SDL2_WINDOW_INPUT_FOCUS;
    if (f & SDL_WINDOW_MOUSE_FOCUS) r |= SDL2_WINDOW_MOUSE_FOCUS;
    return r;
}
N(GetWindowSize) {
    (void)c;
    int w = 0, h = 0;
    if (W2H(ARG(0))) SDL_GetWindowSize(sk_window, &w, &h);
    static int lw, lh;
    if (w != lw || h != lh) { lw = w; lh = h; fprintf(stderr, "usf: SDL_GetWindowSize -> %dx%d\n", w, h); }
    if (ARG(1)) W32(ARG(1), (uint32_t)w);
    if (ARG(2)) W32(ARG(2), (uint32_t)h);
    return 0;
}
N(GL_GetDrawableSize) {
    (void)c;
    int w = 0, h = 0;
    if (W2H(ARG(0))) SDL_GetWindowSizeInPixels(sk_window, &w, &h);
    static int lw, lh;
    if (w != lw || h != lh) { lw = w; lh = h; fprintf(stderr, "usf: SDL_GL_GetDrawableSize -> %dx%d\n", w, h); }
    if (ARG(1)) W32(ARG(1), (uint32_t)w);
    if (ARG(2)) W32(ARG(2), (uint32_t)h);
    return 0;
}
N(SetWindowSize) { (void)c; if (W2H(ARG(0))) SDL_SetWindowSize(sk_window, (int)ARG(1), (int)ARG(2)); return 0; }
N(GetWindowPosition) {
    (void)c;
    int x = 0, y = 0;
    if (W2H(ARG(0))) SDL_GetWindowPosition(sk_window, &x, &y);
    if (ARG(1)) W32(ARG(1), (uint32_t)x);
    if (ARG(2)) W32(ARG(2), (uint32_t)y);
    return 0;
}
N(SetWindowPosition) {
    (void)c;
    if (!W2H(ARG(0))) return 0;
    int x = (int)ARG(1), y = (int)ARG(2);
    if ((ARG(1) & 0xFFFF0000u) == 0x2FFF0000u || (ARG(1) & 0xFFFF0000u) == 0x1FFF0000u) x = SDL_WINDOWPOS_CENTERED;
    if ((ARG(2) & 0xFFFF0000u) == 0x2FFF0000u || (ARG(2) & 0xFFFF0000u) == 0x1FFF0000u) y = SDL_WINDOWPOS_CENTERED;
    SDL_SetWindowPosition(sk_window, x, y);
    return 0;
}
N(SetWindowFullscreen) {                                        /* (window, flags): always the desktop's fullscreen */
    (void)c;
    if (!W2H(ARG(0)) || getenv("SK_WINDOWED")) return 0;
#ifdef __ANDROID__
    return 0;                                                   /* always fullscreen on a phone */
#endif
    SDL_SetWindowFullscreenMode(sk_window, NULL);
    return SDL_SetWindowFullscreen(sk_window, ARG(1) != 0) ? 0 : 0xFFFFFFFFu;
}
N(SetWindowBordered) { (void)c; if (W2H(ARG(0))) SDL_SetWindowBordered(sk_window, ARG(1) != 0); return 0; }
N(SetWindowMinimumSize) { (void)c; if (W2H(ARG(0))) SDL_SetWindowMinimumSize(sk_window, (int)ARG(1), (int)ARG(2)); return 0; }
N(GetWindowMinimumSize) {
    (void)c;
    int w = 0, h = 0;
    if (W2H(ARG(0))) SDL_GetWindowMinimumSize(sk_window, &w, &h);
    if (ARG(1)) W32(ARG(1), (uint32_t)w);
    if (ARG(2)) W32(ARG(2), (uint32_t)h);
    return 0;
}
N(GetWindowMaximumSize) { (void)c; if (ARG(1)) W32(ARG(1), 0); if (ARG(2)) W32(ARG(2), 0); return 0; }
N(SetWindowTitle) { (void)c; (void)a; return 0; }
N(SetWindowIcon) { (void)c; (void)a; return 0; }
N(ShowWindow) { (void)c; if (W2H(ARG(0)) && !g_headless) SDL_ShowWindow(sk_window); return 0; }
N(HideWindow) { (void)c; if (W2H(ARG(0))) SDL_HideWindow(sk_window); return 0; }
N(RaiseWindow) { (void)c; if (W2H(ARG(0))) SDL_RaiseWindow(sk_window); return 0; }
N(MinimizeWindow) { (void)c; if (W2H(ARG(0))) SDL_MinimizeWindow(sk_window); return 0; }
N(MaximizeWindow) { (void)c; if (W2H(ARG(0))) SDL_MaximizeWindow(sk_window); return 0; }
N(RestoreWindow) { (void)c; if (W2H(ARG(0))) SDL_RestoreWindow(sk_window); return 0; }
N(SetWindowGrab) { (void)c; (void)a; return 0; }
N(IsShapedWindow) { (void)c; (void)a; return 0; }
N(GetWindowSurface) { (void)c; (void)a; usf_log("SDL_GetWindowSurface: not supported\n"); return 0; }
N(UpdateWindowSurface) { (void)c; (void)a; return 0xFFFFFFFFu; }
N(SetWindowData) {                                              /* (window, name, userdata) -> old userdata */
    (void)c;
    uint32_t h = 5381;
    for (const char *s = STR(ARG(1)); *s; s++) h = h * 33 + (uint8_t)*s;
    for (int i = 0; i < 8; i++)
        if (!window_data[i][0] || window_data[i][0] == h) {
            uint32_t old = window_data[i][0] == h ? window_data[i][1] : 0;
            window_data[i][0] = h;
            window_data[i][1] = ARG(2);
            return old;
        }
    return 0;
}
N(GetWindowData) {
    (void)c;
    uint32_t h = 5381;
    for (const char *s = STR(ARG(1)); *s; s++) h = h * 33 + (uint8_t)*s;
    for (int i = 0; i < 8; i++) if (window_data[i][0] == h) return window_data[i][1];
    return 0;
}
N(GetWindowWMInfo) {                     /* SDL_SysWMinfo: version (3 bytes), subsystem (WINDOWS), HWND, HDC, HINSTANCE */
    (void)c;
    if (!W2H(ARG(0)) || !ARG(1)) return 0;
    W32(ARG(1) + 4, 1);
    W32(ARG(1) + 8, 0x00010010u);                               /* a made-up HWND: the game only passes it to EGL */
    W32(ARG(1) + 12, 0x00020020u);
    W32(ARG(1) + 16, 0x00400000u);
    return 1;
}

/* ---- displays ---- */
N(GetNumVideoDisplays) { (void)c; (void)a; int n = 0; SDL_free(SDL_GetDisplays(&n)); return (uint32_t)(n ? n : 1); }
N(GetNumVideoDrivers) { (void)c; (void)a; return 1; }
N(GetWindowDisplayIndex) { (void)c; (void)a; return 0; }
N(GetDisplayBounds) {                                           /* (index, SDL_Rect *) */
    (void)c;
    SDL_Rect r = {0, 0, 1920, 1080};
    SDL_GetDisplayBounds(display_of((int)ARG(0)), &r);
    int aw = 0, ah = 0;
    if (android_size(&aw, &ah)) { r.x = r.y = 0; r.w = aw; r.h = ah; }
    W32(ARG(1), (uint32_t)r.x); W32(ARG(1) + 4, (uint32_t)r.y); W32(ARG(1) + 8, (uint32_t)r.w); W32(ARG(1) + 12, (uint32_t)r.h);
    return 0;
}
N(GetDesktopDisplayMode) { (void)c; put_mode(ARG(1), SDL_GetDesktopDisplayMode(display_of((int)ARG(0)))); return 0; }
N(GetCurrentDisplayMode) { (void)c; put_mode(ARG(1), SDL_GetCurrentDisplayMode(display_of((int)ARG(0)))); return 0; }
N(GetNumDisplayModes) { (void)c; (void)a; return 1; }          /* the desktop's: fullscreen never changes mode */
N(GetDisplayMode) { (void)c; put_mode(ARG(2), SDL_GetDesktopDisplayMode(display_of((int)ARG(0)))); return 0; }
N(GetWindowDisplayMode) { (void)c; put_mode(ARG(1), SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())); return 0; }
N(SetWindowDisplayMode) { (void)c; (void)a; return 0; }
N(DisableScreenSaver) { (void)c; (void)a; SDL_DisableScreenSaver(); return 0; }
N(GL_SetSwapInterval) { (void)c; return SDL_GL_SetSwapInterval((int)ARG(0)) ? 0 : 0xFFFFFFFFu; }
N(GL_GetSwapInterval) { (void)c; (void)a; int v = 0; SDL_GL_GetSwapInterval(&v); return (uint32_t)v; }

/* ---- cursor, clipboard, message boxes ---- */
N(ShowCursor) {                                                 /* (toggle): 1 show, 0 hide, -1 query */
    (void)c;
    int t = (int)ARG(0);
    if (t == 1) SDL_ShowCursor(); else if (t == 0) SDL_HideCursor();
    return SDL_CursorVisible() ? 1 : 0;
}
N(SetCursor) { (void)c; (void)a; return 0; }
N(SetClipboardText) { (void)c; return SDL_SetClipboardText(STR(ARG(0))) ? 0 : 0xFFFFFFFFu; }
N(HasClipboardText) { (void)c; (void)a; return SDL_HasClipboardText(); }
N(GetClipboardText) {
    (void)c; (void)a;
    char *t = SDL_GetClipboardText();
    size_t n = t ? strlen(t) : 0;
    uint32_t g = gmalloc((uint32_t)n + 1);                      /* freed by the game with SDL_free (lifted: free) */
    memcpy(HOST(g), t ? t : "", n + 1);
    SDL_free(t);
    return g;
}
N(ShowSimpleMessageBox) {                                       /* (flags, title, message, window) */
    (void)c;
    fprintf(stderr, "usf: message box \"%s\": %s\n", ARG(1) ? STR(ARG(1)) : "", ARG(2) ? STR(ARG(2)) : "");
    return 0;
}
N(ShowMessageBox) {                                             /* (const SDL_MessageBoxData *, int *buttonid) */
    (void)c;
    uint32_t d = ARG(0);
    fprintf(stderr, "usf: message box \"%s\": %s\n", R32(d + 8) ? STR(R32(d + 8)) : "", R32(d + 12) ? STR(R32(d + 12)) : "");
    if (ARG(1)) W32(ARG(1), R32(d + 16) ? R32(R32(d + 20) + 4) : 0);   /* the first button's id */
    return 0;
}
