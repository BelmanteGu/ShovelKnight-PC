# Third-party notices

ShovelKnight-PC is built on the following components. Each one keeps its own license.

| Component | Used for | License | Where |
|---|---|---|---|
| [SDL 3](https://github.com/libsdl-org/SDL) | Window, input, audio output, Android activity and lifecycle | zlib | Not in this repository (an SDL 3.4 source tree, see the build scripts) |
| [Capstone](https://www.capstone-engine.org/) | Disassembly in the analysis tools | BSD-3-Clause | pip, development only |
| [Lucide](https://lucide.dev/) | Icons of the on-screen gamepad (turned into pixel art) | ISC | `tools/lucide` (with its `LICENSE`) |
| [Press Start 2P](https://fonts.google.com/specimen/Press+Start+2P) | Launcher font fallback | SIL OFL 1.1 | `android/assets/PressStart2P.ttf` (with `PressStart2P-OFL.txt`) |
| Station-Z cloud library (`br.com.stationz.cloud`) | Cloud saves and achievements through the Station-Z app | Projeto Belmante | `android/java/br/com/stationz/cloud` |
| **FMOD Ex / FMOD Event** | Game audio | **Proprietary** (Firelight Technologies) | Not in this repository; read from the player's own copy (`fmodex.dll`, `fmod_event.dll`) |

## FMOD

**FMOD Sound System, copyright © Firelight Technologies Pty Ltd.** FMOD isn't open source and is **not** covered by
this project's MIT license. Its DLLs ship with the game and are taken from the player's copy at build time.

## Shovel Knight

Shovel Knight is © Yacht Club Games. **None** of its code or assets are in this repository. The game's executable,
data and audio come from the user's own legally obtained copy (the GOG build). The repository's `docs/media` holds
screenshots and the app icon, for documentation.
