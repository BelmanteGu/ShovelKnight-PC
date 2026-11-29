# Plan

**Goal:** Shovel Knight: Treasure Trove, the PC (Windows) build from GOG (4.1a "arbys", build 45311), running natively:
the game's x86 code recompiled ahead of time to C, built for Linux x86-64 first and Android arm64 next. No CPU
emulation, no Wine or Proton in the result. Every player brings their own copy; nothing from the game is in this repo.

## What the executable is

| | |
|---|---|
| `ShovelKnight.exe` | PE32 i386, MSVC 10 (2021-02-06), image base 0x00400000, relocations, no DRM wrapper, no `steam_api` (GOG build) |
| `.text` | 8.1 MB: the game (Yacht Club's engine) plus **SDL2 linked statically** |
| Exports | 673, almost all `SDL_*` by name: every SDL2 entry point's address is known |
| Imports | 443 functions from 15 DLLs (below) |
| Render | OpenGL ES 2 through ANGLE (`libGLESv2.dll` 61 by ordinal, `libEGL.dll` 13), GLSL shaders (`YC_GLSL`) |
| Audio | FMOD Ex 4.44.31 (`fmodex.dll` 18) + FMOD Designer events (`fmod_event.dll` 19); `data/*.fev` + 14 FSB5 (MPEG) banks |
| Data | 430 `.pak` files in `data/` |

## Architecture

```
 ShovelKnight.exe (x86-32, read in place)        our code
 ───────────────────────────────────────────     ──────────────────────────────────────────────────────
 .text ──(lifter, ahead of time)──▶ C per function ──▶ clang ──▶ x86-64 (PC) and arm64 (Android)
 .rdata/.data ──(mapped at runtime)──▶ guest memory at 0x00400000.. (32-bit pointers stay valid)
 SDL2 (static, exported by name) ───▶ native SDL3: window, events, gamepads, threads, timers
 libGLESv2 / libEGL (ANGLE) ────────▶ native GLES 2 / EGL (Mesa on Linux, the phone's driver on Android);
                                      guest pointers (client arrays, buffer data, textures) translated
 fmodex / fmod_event ───────────────▶ the official FMOD Ex 4.44 native library (Linux, then Android),
                                      thunks from the MSVC C++ methods to its C API
 KERNEL32 / MSVCR100 / USER32 ... ──▶ runtime HLE (from the Rayman Origins PC port), most of USER32/GDI32/IMM32/
                                      SETUPAPI only reached from SDL's Win32 code, which is replaced
```

Render decision (user, 2026-11-28): **native GLES**, not DXVK. The game never calls Direct3D; ANGLE does, and
recompiling ANGLE to reach DXVK would be GLES → D3D11 → Vulkan for no gain.

## Reused, and from where

| From | What |
|---|---|
| RaymanOriginsPCRecomp | `tools/funcs` (discovery), `tools/lift` (x86 → C), runtime (loader, heap, HLE tables, kernel32, msvcr) |
| CelesteAndroid | Android: SDL3 build (NDK, 16 KB pages), touch on every touch device, FMOD for Android, launcher importing the user's copy |

## Milestones

1. **M1 — Discovery and lift.** Every function found, lifted to C, compiling. *Done (see PROGRESS.md).*
2. **M2 — Boot.** Loader + runtime, MSVCR100 shim, SDL2 exports → SDL3; the game reaches its main loop with a window.
3. **M3 — Picture.** GLES/EGL bridge with pointer translation; title screen drawn.
4. **M4 — Playable.** FMOD audio, gamepad and keyboard, saves in our own folder, a full stage.
5. **M5 — Android.** arm64 build, APK, launcher, touch controls.
