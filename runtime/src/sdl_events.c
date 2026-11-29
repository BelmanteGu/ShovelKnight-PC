/* The game's SDL2 event queue, keyboard and mouse answered with native SDL3.
 *
 * What it does: sk_events_pump reads SDL3's events and turns each into the 56-byte SDL2 event the game expects
 * (window, keyboard, text, mouse; gamepads through sdl_pad.c), runs the game's event filter and watches (guest
 * callbacks) and appends it to an SDL2-style queue that SDL_PollEvent / SDL_PeepEvents / SDL_PushEvent use. The
 * keyboard state array lives in guest memory and is refreshed at every pump. Scancodes, keycodes and modifier bits
 * have the same values in SDL2 and SDL3.
 * What it does not do: the window itself (sdl_video.c).
 */
#include <SDL3/SDL.h>
#include <pthread.h>
#include <string.h>

#include "hle.h"
#include "sdl2.h"

extern SDL_Window *sk_window;
extern uint32_t sk_window_guest;
volatile int g_quitting;                                        /* the player closed the window (process.c) */

#define QCAP 1024
static uint8_t queue[QCAP][SDL2_EVENT_SIZE];
static int qhead, qlen;
static pthread_mutex_t qlock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t disabled[0x10000 / 8];                           /* SDL_EventState(type, SDL_IGNORE) */
static uint32_t filter_fn, filter_ud, watch_fn[8], watch_ud[8];
static uint32_t keystate;                                       /* guest Uint8[512] */
static CPU *pump_cpu;

#define N(name) uint32_t n_SDL_##name(CPU *c, uint32_t a)
#define IS_DISABLED(t) (disabled[(t) >> 3] & (1u << ((t) & 7)))

static void push_raw(const uint8_t *ev) {
    pthread_mutex_lock(&qlock);
    if (qlen < QCAP) { memcpy(queue[(qhead + qlen) % QCAP], ev, SDL2_EVENT_SIZE); qlen++; }
    pthread_mutex_unlock(&qlock);
}
/* filter and watches see the event first (as SDL2 does on every add); 0 from the filter drops it */
static void deliver(uint8_t *ev) {
    uint32_t type = *(uint32_t *)ev;
    if (IS_DISABLED(type & 0xFFFF)) return;
    if (usf_log_on || getenv("SK_LOG_EVENTS")) fprintf(stderr, "sdl event %04x (%u)\n", type, ev[12]);
    if (pump_cpu && (filter_fn || watch_fn[0])) {
        uint32_t g = gmalloc(SDL2_EVENT_SIZE);
        memcpy(HOST(g), ev, SDL2_EVENT_SIZE);
        int keep = 1;
        if (filter_fn) keep = guest_call(pump_cpu, filter_fn, CONV_CDECL, 2, filter_ud, g) != 0;
        for (int i = 0; i < 8 && watch_fn[i]; i++) guest_call(pump_cpu, watch_fn[i], CONV_CDECL, 2, watch_ud[i], g);
        memcpy(ev, HOST(g), SDL2_EVENT_SIZE);
        gfree(g);
        if (!keep) return;
    }
    push_raw(ev);
}

static void w32(uint8_t *e, int off, uint32_t v) { memcpy(e + off, &v, 4); }

static int convert(const SDL_Event *s, uint8_t *e) {
    memset(e, 0, SDL2_EVENT_SIZE);
    w32(e, 4, (uint32_t)SDL_GetTicks());
    switch (s->type) {
    case SDL_EVENT_QUIT: w32(e, 0, SDL2_QUIT); return 1;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
        w32(e, 0, s->type == SDL_EVENT_KEY_DOWN ? SDL2_KEYDOWN : SDL2_KEYUP);
        w32(e, 8, 1);
        e[12] = s->key.down;
        e[13] = s->key.repeat;
        w32(e, 16, (uint32_t)s->key.scancode);
        w32(e, 20, (uint32_t)s->key.key);
        e[24] = (uint8_t)s->key.mod; e[25] = (uint8_t)(s->key.mod >> 8);
        return 1;
    case SDL_EVENT_TEXT_INPUT:
        w32(e, 0, SDL2_TEXTINPUT);
        w32(e, 8, 1);
        strncpy((char *)e + 12, s->text.text ? s->text.text : "", 31);
        return 1;
    case SDL_EVENT_MOUSE_MOTION:
        w32(e, 0, SDL2_MOUSEMOTION); w32(e, 8, 1); w32(e, 12, 0);
        w32(e, 16, s->motion.state);
        w32(e, 20, (uint32_t)(int)s->motion.x); w32(e, 24, (uint32_t)(int)s->motion.y);
        w32(e, 28, (uint32_t)(int)s->motion.xrel); w32(e, 32, (uint32_t)(int)s->motion.yrel);
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
        w32(e, 0, s->type == SDL_EVENT_MOUSE_BUTTON_DOWN ? SDL2_MOUSEBUTTONDOWN : SDL2_MOUSEBUTTONUP);
        w32(e, 8, 1);
        e[16] = s->button.button; e[17] = s->button.down; e[18] = s->button.clicks;
        w32(e, 20, (uint32_t)(int)s->button.x); w32(e, 24, (uint32_t)(int)s->button.y);
        return 1;
    case SDL_EVENT_MOUSE_WHEEL:
        w32(e, 0, SDL2_MOUSEWHEEL); w32(e, 8, 1);
        w32(e, 16, (uint32_t)(int)s->wheel.x); w32(e, 20, (uint32_t)(int)s->wheel.y);
        w32(e, 24, s->wheel.direction == SDL_MOUSEWHEEL_FLIPPED);
        return 1;
    default: break;
    }
    if (s->type >= SDL_EVENT_WINDOW_FIRST && s->type <= SDL_EVENT_WINDOW_LAST) {
        static const struct { uint32_t t; uint8_t e; } map[] = {
            {SDL_EVENT_WINDOW_SHOWN, SDL2_WE_SHOWN}, {SDL_EVENT_WINDOW_HIDDEN, SDL2_WE_HIDDEN},
            {SDL_EVENT_WINDOW_EXPOSED, SDL2_WE_EXPOSED}, {SDL_EVENT_WINDOW_MOVED, SDL2_WE_MOVED},
            {SDL_EVENT_WINDOW_RESIZED, SDL2_WE_RESIZED}, {SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, SDL2_WE_SIZE_CHANGED},
            {SDL_EVENT_WINDOW_MINIMIZED, SDL2_WE_MINIMIZED}, {SDL_EVENT_WINDOW_MAXIMIZED, SDL2_WE_MAXIMIZED},
            {SDL_EVENT_WINDOW_RESTORED, SDL2_WE_RESTORED}, {SDL_EVENT_WINDOW_MOUSE_ENTER, SDL2_WE_ENTER},
            {SDL_EVENT_WINDOW_MOUSE_LEAVE, SDL2_WE_LEAVE}, {SDL_EVENT_WINDOW_FOCUS_GAINED, SDL2_WE_FOCUS_GAINED},
            {SDL_EVENT_WINDOW_FOCUS_LOST, SDL2_WE_FOCUS_LOST}, {SDL_EVENT_WINDOW_CLOSE_REQUESTED, SDL2_WE_CLOSE},
        };
        for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
            if (map[i].t == s->type) {
                w32(e, 0, SDL2_WINDOWEVENT); w32(e, 8, 1);
                e[12] = map[i].e;
                w32(e, 16, (uint32_t)s->window.data1); w32(e, 20, (uint32_t)s->window.data2);
                return 1;
            }
        return 0;
    }
    return sk_pad_event(s, e);
}

/* SK_KEYS=<frame>:<key>[,...]: scripted key presses for tests (a key is held 6 frames; names as SDL3's
 * SDL_GetKeyFromName: Return, Up, Down, Left, Right, Z, X, Escape...) */
uint32_t sk_frame;                                              /* frames shown (hle_gl.c) */
static uint8_t script_held[512];
static void script_keys(void) {
    const char *spec = getenv("SK_KEYS");
    static uint32_t last;
    if (!spec || sk_frame == last) return;
    last = sk_frame;
    for (const char *p = spec; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
        unsigned f = 0;
        char name[32];
        if (sscanf(p, "%u:%31[^,]", &f, name) != 2) continue;
        if (sk_frame != f && sk_frame != f + 6) continue;
        SDL_Keycode k = SDL_GetKeyFromName(name);
        uint8_t e[SDL2_EVENT_SIZE] = {0};
        uint32_t t = sk_frame == f ? SDL2_KEYDOWN : SDL2_KEYUP;
        w32(e, 0, t); w32(e, 8, 1); e[12] = t == SDL2_KEYDOWN;
        w32(e, 16, (uint32_t)SDL_GetScancodeFromKey(k, NULL)); w32(e, 20, k);
        script_held[SDL_GetScancodeFromKey(k, NULL) & 511] = t == SDL2_KEYDOWN;
        push_raw(e);
        if (getenv("SK_LOG_EVENTS")) fprintf(stderr, "usf: frame %u key %s %s\n", sk_frame, name, t == SDL2_KEYDOWN ? "down" : "up");
    }
}

void sk_events_pump(void) {
    SDL_Event s;
    uint8_t e[SDL2_EVENT_SIZE];
    script_keys();
    SDL_UpdateGamepads();          /* the game turns gamepad events off and polls: SDL3 then updates pads only here */
    int touch_event(const SDL_Event *e);
    while (SDL_PollEvent(&s)) {
        if (touch_event(&s)) continue;                         /* fingers drive the on-screen gamepad (touch.c) */
        if (!convert(&s, e)) continue;
        if (*(uint32_t *)e == SDL2_WINDOWEVENT && e[12] == SDL2_WE_SIZE_CHANGED) {   /* SDL2 sends RESIZED too */
            deliver(e);
            continue;
        }
        deliver(e);
    }
    if (keystate) {
        int n = 0;
        const bool *k = SDL_GetKeyboardState(&n);
        for (int i = 0; i < n && i < 512; i++) W8(keystate + (uint32_t)i, k[i] || script_held[i]);
    }
}

static int pop(uint8_t *out, uint32_t lo, uint32_t hi, int remove) {
    int found = 0;
    pthread_mutex_lock(&qlock);
    for (int i = 0; i < qlen; i++) {
        uint8_t *ev = queue[(qhead + i) % QCAP];
        uint32_t t = *(uint32_t *)ev;
        if (t < lo || t > hi) continue;
        if (out) memcpy(out, ev, SDL2_EVENT_SIZE);
        if (remove) {
            for (int j = i; j + 1 < qlen; j++) memcpy(queue[(qhead + j) % QCAP], queue[(qhead + j + 1) % QCAP], SDL2_EVENT_SIZE);
            qlen--;
        }
        found = 1;
        break;
    }
    pthread_mutex_unlock(&qlock);
    return found;
}

N(PumpEvents) { (void)a; pump_cpu = c; sk_events_pump(); return 0; }
N(PollEvent) {
    pump_cpu = c;
    sk_events_pump();
    uint8_t ev[SDL2_EVENT_SIZE];
    if (!pop(ARG(0) ? ev : NULL, 0, 0xFFFFFFFFu, ARG(0) != 0)) return 0;
    if (ARG(0)) {
        memcpy(HOST(ARG(0)), ev, SDL2_EVENT_SIZE);
        if (*(uint32_t *)ev == SDL2_QUIT) g_quitting = 1;
    }
    return 1;
}
N(WaitEventTimeout) {
    uint32_t t0 = (uint32_t)SDL_GetTicks();
    for (;;) {
        if (n_SDL_PollEvent(c, a)) return 1;
        if ((int)ARG(1) >= 0 && (uint32_t)SDL_GetTicks() - t0 >= ARG(1)) return 0;
        SDL_Delay(1);
    }
}
N(WaitEvent) { (void)a; uint32_t g = c->esp; (void)g; for (;;) { if (n_SDL_PollEvent(c, a)) return 1; SDL_Delay(1); } }
N(PeepEvents) {                                                  /* (events, numevents, action, minType, maxType) */
    pump_cpu = c;
    uint32_t evs = ARG(0), n = ARG(1), action = ARG(2), lo = ARG(3), hi = ARG(4), done = 0;
    if (action == 0) {                                          /* SDL_ADDEVENT */
        for (; done < n; done++) push_raw(HOST(evs + done * SDL2_EVENT_SIZE));
        return done;
    }
    uint8_t ev[SDL2_EVENT_SIZE];
    if (action == 1) {                                          /* SDL_PEEKEVENT: count (and copy) without removing */
        pthread_mutex_lock(&qlock);
        for (int i = 0; i < qlen && done < n; i++) {
            uint8_t *q = queue[(qhead + i) % QCAP];
            uint32_t t = *(uint32_t *)q;
            if (t < lo || t > hi) continue;
            if (evs) memcpy(HOST(evs + done * SDL2_EVENT_SIZE), q, SDL2_EVENT_SIZE);
            done++;
        }
        pthread_mutex_unlock(&qlock);
        return done;
    }
    while (done < n && pop(ev, lo, hi, 1)) {                    /* SDL_GETEVENT */
        if (evs) memcpy(HOST(evs + done * SDL2_EVENT_SIZE), ev, SDL2_EVENT_SIZE);
        done++;
    }
    return done;
}
N(PushEvent) {
    pump_cpu = c;
    uint8_t ev[SDL2_EVENT_SIZE];
    memcpy(ev, HOST(ARG(0)), SDL2_EVENT_SIZE);
    if (!*(uint32_t *)(ev + 4)) w32(ev, 4, (uint32_t)SDL_GetTicks());
    deliver(ev);
    return 1;
}
N(FlushEvent) { (void)c; uint32_t t = ARG(0); while (pop(NULL, t, t, 1)) {} return 0; }
N(FlushEvents) { (void)c; while (pop(NULL, ARG(0), ARG(1), 1)) {} return 0; }
N(HasEvent) { (void)c; return pop(NULL, ARG(0), ARG(0), 0); }
N(HasEvents) { (void)c; return pop(NULL, ARG(0), ARG(1), 0); }
N(EventState) {                                                 /* (type, state): -1 query, 0 ignore, 1 enable */
    (void)c;
    uint32_t t = ARG(0) & 0xFFFF;
    int prev = IS_DISABLED(t) ? 0 : 1;
    int st = (int)ARG(1);
    if (st == 0) { disabled[t >> 3] |= (uint8_t)(1u << (t & 7)); while (pop(NULL, t, t, 1)) {} }
    else if (st == 1) disabled[t >> 3] &= (uint8_t)~(1u << (t & 7));
    return (uint32_t)prev;
}
N(RegisterEvents) { (void)c; static uint32_t next = SDL2_USEREVENT; uint32_t r = next; next += ARG(0); return r; }
N(SetEventFilter) { (void)c; filter_fn = ARG(0); filter_ud = ARG(1); return 0; }
N(GetEventFilter) { (void)c; if (ARG(0)) W32(ARG(0), filter_fn); if (ARG(1)) W32(ARG(1), filter_ud); return filter_fn != 0; }
N(AddEventWatch) {
    (void)c;
    for (int i = 0; i < 8; i++) if (!watch_fn[i]) { watch_fn[i] = ARG(0); watch_ud[i] = ARG(1); break; }
    return 0;
}
N(DelEventWatch) {
    (void)c;
    for (int i = 0; i < 8; i++)
        if (watch_fn[i] == ARG(0) && watch_ud[i] == ARG(1)) {
            for (int j = i; j < 7; j++) { watch_fn[j] = watch_fn[j + 1]; watch_ud[j] = watch_ud[j + 1]; }
            watch_fn[7] = 0;
            break;
        }
    return 0;
}

/* ---- keyboard and mouse ---- */
N(GetKeyboardState) {
    (void)c;
    if (!keystate) keystate = gcalloc(512);
    if (ARG(0)) W32(ARG(0), 512);
    return keystate;
}
N(GetModState) { (void)c; (void)a; return SDL_GetModState(); }
N(GetKeyFromScancode) { (void)c; return SDL_GetKeyFromScancode((SDL_Scancode)ARG(0), SDL_KMOD_NONE, false); }
N(GetScancodeFromKey) { (void)c; return SDL_GetScancodeFromKey(ARG(0), NULL); }
static uint32_t guest_string(const char *s) {                  /* names handed out are kept (a few dozen) */
    static struct { char *host; uint32_t g; } cache[256];
    for (int i = 0; i < 256 && cache[i].host; i++) if (!strcmp(cache[i].host, s)) return cache[i].g;
    uint32_t g = gmalloc((uint32_t)strlen(s) + 1);
    memcpy(HOST(g), s, strlen(s) + 1);
    for (int i = 0; i < 256; i++) if (!cache[i].host) { cache[i].host = SDL_strdup(s); cache[i].g = g; break; }
    return g;
}
N(GetKeyName) { (void)c; return guest_string(SDL_GetKeyName(ARG(0))); }
N(GetScancodeName) { (void)c; return guest_string(SDL_GetScancodeName((SDL_Scancode)ARG(0))); }
N(GetKeyboardFocus) { (void)c; (void)a; return sk_window && SDL_GetKeyboardFocus() == sk_window ? sk_window_guest : 0; }
N(GetMouseFocus) { (void)c; (void)a; return sk_window && SDL_GetMouseFocus() == sk_window ? sk_window_guest : 0; }
N(GetMouseState) {
    (void)c;
    float x = 0, y = 0;
    uint32_t b = SDL_GetMouseState(&x, &y);
    if (ARG(0)) W32(ARG(0), (uint32_t)(int)x);
    if (ARG(1)) W32(ARG(1), (uint32_t)(int)y);
    return b;
}
N(WarpMouseInWindow) { (void)c; if (sk_window) SDL_WarpMouseInWindow(sk_window, (float)(int)ARG(1), (float)(int)ARG(2)); return 0; }
N(StartTextInput) { (void)c; (void)a; if (sk_window) SDL_StartTextInput(sk_window); return 0; }
N(StopTextInput) { (void)c; (void)a; if (sk_window) SDL_StopTextInput(sk_window); return 0; }
N(IsTextInputActive) { (void)c; (void)a; return sk_window && SDL_TextInputActive(sk_window); }
N(SetTextInputRect) { (void)c; (void)a; return 0; }
