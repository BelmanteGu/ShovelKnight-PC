/* SDL 2.0.10 constants and 32-bit structure offsets the native SDL layer (sdl_*.c) writes for the game.
 * What it does not do: declare SDL2 functions (the game's own SDL2 is lifted; sdl_*.c replace parts of it).
 */
#ifndef SK_SDL2_H
#define SK_SDL2_H

#include <stdint.h>

/* SDL_Init flags */
#define SDL2_INIT_TIMER 0x1u
#define SDL2_INIT_AUDIO 0x10u
#define SDL2_INIT_VIDEO 0x20u
#define SDL2_INIT_JOYSTICK 0x200u
#define SDL2_INIT_HAPTIC 0x1000u
#define SDL2_INIT_GAMECONTROLLER 0x2000u
#define SDL2_INIT_EVENTS 0x4000u

/* window flags */
#define SDL2_WINDOW_FULLSCREEN 0x1u
#define SDL2_WINDOW_OPENGL 0x2u
#define SDL2_WINDOW_SHOWN 0x4u
#define SDL2_WINDOW_HIDDEN 0x8u
#define SDL2_WINDOW_BORDERLESS 0x10u
#define SDL2_WINDOW_RESIZABLE 0x20u
#define SDL2_WINDOW_MINIMIZED 0x40u
#define SDL2_WINDOW_MAXIMIZED 0x80u
#define SDL2_WINDOW_INPUT_FOCUS 0x200u
#define SDL2_WINDOW_MOUSE_FOCUS 0x400u
#define SDL2_WINDOW_FULLSCREEN_DESKTOP 0x1001u

/* event types */
enum {
    SDL2_QUIT = 0x100, SDL2_WINDOWEVENT = 0x200, SDL2_KEYDOWN = 0x300, SDL2_KEYUP, SDL2_TEXTEDITING, SDL2_TEXTINPUT,
    SDL2_MOUSEMOTION = 0x400, SDL2_MOUSEBUTTONDOWN, SDL2_MOUSEBUTTONUP, SDL2_MOUSEWHEEL,
    SDL2_JOYAXISMOTION = 0x600, SDL2_JOYBALLMOTION, SDL2_JOYHATMOTION, SDL2_JOYBUTTONDOWN, SDL2_JOYBUTTONUP,
    SDL2_JOYDEVICEADDED, SDL2_JOYDEVICEREMOVED,
    SDL2_CONTROLLERAXISMOTION = 0x650, SDL2_CONTROLLERBUTTONDOWN, SDL2_CONTROLLERBUTTONUP, SDL2_CONTROLLERDEVICEADDED,
    SDL2_CONTROLLERDEVICEREMOVED, SDL2_CONTROLLERDEVICEREMAPPED,
    SDL2_USEREVENT = 0x8000, SDL2_LASTEVENT = 0xFFFF,
};
/* SDL_WindowEvent.event */
enum {
    SDL2_WE_SHOWN = 1, SDL2_WE_HIDDEN, SDL2_WE_EXPOSED, SDL2_WE_MOVED, SDL2_WE_RESIZED, SDL2_WE_SIZE_CHANGED,
    SDL2_WE_MINIMIZED, SDL2_WE_MAXIMIZED, SDL2_WE_RESTORED, SDL2_WE_ENTER, SDL2_WE_LEAVE, SDL2_WE_FOCUS_GAINED,
    SDL2_WE_FOCUS_LOST, SDL2_WE_CLOSE,
};
#define SDL2_EVENT_SIZE 56u

/* gamepad (sdl_pad.c) <-> events (sdl_events.c) */
int sk_pad_event(const void *sdl3_event, uint8_t *out56);       /* 1 if it was a gamepad/joystick event (converted) */
int sk_pad_index_of(uint32_t instance_id);
void sk_events_pump(void);                                      /* SDL3 events -> the SDL2 queue */

#endif
