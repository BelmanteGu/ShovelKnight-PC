/* The game's SDL2 game controller and joystick API, and SDL_Init / SDL_Quit, answered with native SDL3.
 *
 * What it does: SDL2 device indexes are positions in SDL3's joystick list, SDL2 instance ids are SDL3's joystick ids.
 * An opened controller is a small guest object (its slot number at +0) that also stands for its joystick. Button and
 * axis numbers are the same in SDL2 and SDL3 (A/B/X/Y = south/east/west/north). Gamepad events are converted for the
 * queue in sdl_events.c. Structures returned by value (SDL_JoystickGUID) use MSVC's hidden result pointer.
 * What it does not do: rumble, haptics, sensors.
 */
#include <SDL3/SDL.h>
#include <string.h>

#include "hle.h"
#include "sdl2.h"

#define N(name) uint32_t n_SDL_##name(CPU *c, uint32_t a)
#define MAXPAD 8
static struct { SDL_Gamepad *pad; SDL_JoystickID id; uint32_t guest; } pads[MAXPAD];

static SDL_JoystickID id_of_index(int index) {
    int n = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n), id = ids && index >= 0 && index < n ? ids[index] : 0;
    SDL_free(ids);
    return id;
}
int sk_pad_index_of(uint32_t id) {
    int n = 0, r = -1;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; ids && i < n; i++) if (ids[i] == id) r = i;
    SDL_free(ids);
    return r;
}
static int slot_of(uint32_t g) { for (int i = 0; i < MAXPAD; i++) if (pads[i].pad && pads[i].guest == g) return i; return -1; }
static uint32_t name_string(const char *s) {
    static uint32_t buf[MAXPAD + 1];
    static int next;
    uint32_t *b = &buf[next++ % (MAXPAD + 1)];
    if (!*b) *b = gcalloc(128);
    snprintf((char *)HOST(*b), 128, "%s", s ? s : "Controller");
    return *b;
}

/* ---- subsystems ---- */
N(Init) {
    (void)c;
    uint32_t f = ARG(0);
    SDL_InitFlags g = SDL_INIT_EVENTS;
    if (f & SDL2_INIT_VIDEO) g |= SDL_INIT_VIDEO;
    if (f & (SDL2_INIT_JOYSTICK | SDL2_INIT_GAMECONTROLLER)) g |= SDL_INIT_GAMEPAD;
    if (f & SDL2_INIT_HAPTIC) g |= SDL_INIT_HAPTIC;
#ifdef __ANDROID__
    /* controllers through Android's own input, not SDL's USB/Bluetooth HID drivers: those ask for USB permission
     * when a controller is plugged in (a dialog that pauses the game behind the fullscreen picture) */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
#endif
    if (!SDL_Init(g)) { fprintf(stderr, "usf: SDL_Init(%x): %s\n", f, SDL_GetError()); return 0xFFFFFFFFu; }
    static int touch_ready;
    if (!touch_ready) { void touch_init(void); touch_ready = 1; touch_init(); }   /* the virtual gamepad (touch.c) */
    return 0;
}
N(InitSubSystem) { return n_SDL_Init(c, a); }
N(QuitSubSystem) { (void)c; (void)a; return 0; }
N(WasInit) { (void)c; return ARG(0) ? ARG(0) : 0x7231u; }
N(Quit) { (void)c; (void)a; SDL_Quit(); return 0; }

/* ---- joysticks ---- */
N(NumJoysticks) { (void)c; (void)a; int n = 0; SDL_free(SDL_GetJoysticks(&n)); return (uint32_t)n; }
N(IsGameController) { (void)c; return SDL_IsGamepad(id_of_index((int)ARG(0))); }
N(JoystickGetDeviceInstanceID) { (void)c; SDL_JoystickID id = id_of_index((int)ARG(0)); return id ? id : 0xFFFFFFFFu; }
N(GameControllerNameForIndex) { (void)c; return name_string(SDL_GetGamepadNameForID(id_of_index((int)ARG(0)))); }
N(JoystickNameForIndex) { (void)c; return name_string(SDL_GetJoystickNameForID(id_of_index((int)ARG(0)))); }
N(GameControllerOpen) {
    (void)c;
    SDL_JoystickID id = id_of_index((int)ARG(0));
    for (int i = 0; i < MAXPAD; i++) if (pads[i].pad && pads[i].id == id) return pads[i].guest;
    for (int i = 0; i < MAXPAD; i++)
        if (!pads[i].pad) {
            pads[i].pad = SDL_OpenGamepad(id);
            if (!pads[i].pad) return 0;
            pads[i].id = id;
            if (!pads[i].guest) pads[i].guest = gcalloc(32);
            W32(pads[i].guest, (uint32_t)i);
            fprintf(stderr, "usf: gamepad %d: %s\n", i, SDL_GetGamepadName(pads[i].pad));
            return pads[i].guest;
        }
    return 0;
}
N(GameControllerClose) { (void)c; int s = slot_of(ARG(0)); if (s >= 0) { SDL_CloseGamepad(pads[s].pad); pads[s].pad = NULL; } return 0; }
N(GameControllerGetAttached) { (void)c; int s = slot_of(ARG(0)); return s >= 0 && SDL_GamepadConnected(pads[s].pad); }
N(GameControllerGetAxis) { (void)c; int s = slot_of(ARG(0)); return s >= 0 ? (uint32_t)(int32_t)SDL_GetGamepadAxis(pads[s].pad, (SDL_GamepadAxis)ARG(1)) : 0; }
uint32_t pad_dbg_calls, pad_dbg_on;                                /* SK_LOG_EVENTS: how the game reads pads */
N(GameControllerGetButton) {
    (void)c;
    int s = slot_of(ARG(0)), r = s >= 0 && SDL_GetGamepadButton(pads[s].pad, (SDL_GamepadButton)ARG(1));
    pad_dbg_calls++;
    if (r) pad_dbg_on++;
    return (uint32_t)r;
}
N(GameControllerGetJoystick) { (void)c; return slot_of(ARG(0)) >= 0 ? ARG(0) : 0; }
N(GameControllerName) { (void)c; int s = slot_of(ARG(0)); return name_string(s >= 0 ? SDL_GetGamepadName(pads[s].pad) : NULL); }
N(GameControllerFromInstanceID) { (void)c; for (int i = 0; i < MAXPAD; i++) if (pads[i].pad && pads[i].id == ARG(0)) return pads[i].guest; return 0; }
N(JoystickInstanceID) { (void)c; int s = slot_of(ARG(0)); return s >= 0 ? pads[s].id : 0xFFFFFFFFu; }
N(GameControllerAddMapping) { (void)c; (void)a; return 1; }
N(GameControllerUpdate) { (void)c; (void)a; SDL_UpdateGamepads(); return 0; }
N(GameControllerEventState) { (void)c; if (getenv("SK_LOG_EVENTS")) fprintf(stderr, "usf: GameControllerEventState(%d)\n", (int)ARG(0)); if ((int)ARG(0) >= 0) SDL_SetGamepadEventsEnabled(ARG(0) != 0); return SDL_GamepadEventsEnabled(); }
N(JoystickEventState) { (void)c; if ((int)ARG(0) >= 0) SDL_SetJoystickEventsEnabled(ARG(0) != 0); return SDL_JoystickEventsEnabled(); }
N(LockJoysticks) { (void)c; (void)a; return 0; }
N(UnlockJoysticks) { (void)c; (void)a; return 0; }
N(JoystickGetGUID) {                                            /* (SDL_JoystickGUID *result, joystick) */
    (void)c;
    int s = slot_of(ARG(1));
    SDL_GUID g = {{0}};
    if (s >= 0) g = SDL_GetJoystickGUIDForID(pads[s].id);
    memcpy(HOST(ARG(0)), g.data, 16);
    return ARG(0);
}
N(JoystickGetDeviceGUID) {
    (void)c;
    SDL_GUID g = SDL_GetJoystickGUIDForID(id_of_index((int)ARG(1)));
    memcpy(HOST(ARG(0)), g.data, 16);
    return ARG(0);
}
N(JoystickGetGUIDFromString) {                                  /* (SDL_JoystickGUID *result, const char *) */
    (void)c;
    SDL_GUID g = SDL_StringToGUID(STR(ARG(1)));
    memcpy(HOST(ARG(0)), g.data, 16);
    return ARG(0);
}

/* SDL3 gamepad / joystick events -> SDL2 (the 56-byte event in out) */
int sk_pad_event(const void *ev, uint8_t *e) {
    const SDL_Event *s = ev;
    uint32_t v;
    switch (s->type) {
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        v = SDL2_CONTROLLERAXISMOTION; memcpy(e, &v, 4);
        memcpy(e + 8, &s->gaxis.which, 4);
        e[12] = s->gaxis.axis;
        memcpy(e + 16, &s->gaxis.value, 2);
        return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP:
        v = s->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? SDL2_CONTROLLERBUTTONDOWN : SDL2_CONTROLLERBUTTONUP;
        memcpy(e, &v, 4);
        memcpy(e + 8, &s->gbutton.which, 4);
        e[12] = s->gbutton.button;
        e[13] = s->gbutton.down;
        return 1;
    case SDL_EVENT_GAMEPAD_ADDED: case SDL_EVENT_JOYSTICK_ADDED: {
        v = s->type == SDL_EVENT_GAMEPAD_ADDED ? SDL2_CONTROLLERDEVICEADDED : SDL2_JOYDEVICEADDED;
        memcpy(e, &v, 4);
        int32_t idx = sk_pad_index_of(s->gdevice.which);       /* SDL2: the device index */
        memcpy(e + 8, &idx, 4);
        return idx >= 0;
    }
    case SDL_EVENT_GAMEPAD_REMOVED: case SDL_EVENT_JOYSTICK_REMOVED:
        v = s->type == SDL_EVENT_GAMEPAD_REMOVED ? SDL2_CONTROLLERDEVICEREMOVED : SDL2_JOYDEVICEREMOVED;
        memcpy(e, &v, 4);
        memcpy(e + 8, &s->gdevice.which, 4);                    /* SDL2: the instance id */
        return 1;
    default:
        return 0;
    }
}
