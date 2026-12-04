# Progress

## 2026-11-29: the Station-Z library hardened (security review) and checked against the official Station-Z

- The library (`android/java/br/com/stationz/cloud`, copied unchanged from StationZ `sdk/android`) now talks only to the real Station-Z (the provider's package and signing certificate), refuses a restore zip whose names leave the save folder ("zip slip"), remembers what it delivered per Station-Z session (a new login or the official app after the test one gets everything again), and carries `StationOnline` (the online room's addresses).
- Verified on the Galaxy S23 with the official Station-Z 1.1 against its production server: the save and the achievements reached the cloud after leaving the game.

## 2026-11-28 — M1: discovery, lift and compile

Base: the GOG offline installer 4.1a (arbys) build 45311, extracted with `innoextract` into `game/` (not committed).
The tools came over from the Rayman Origins PC port; only the paths and the Rayman widescreen patch list changed.

![M1](media/m1-discover-lift.jpg)

- `tools/funcs/discover.py`: **22,841 functions**, 2.38 M instructions, 96.5 % of `.text` claimed as code
  (1.2 % jump tables, 1.8 % padding, 0.5 % unclaimed), 1,880 switch tables, 35 noreturn functions. 287 s.
- `tools/funcs/callsites.py`: 10,775 indirect call sites measured.
- `tools/lift/lift.py`: every function lifted (125 files), 172 s.
- `tools/lift/build_check.sh` (x86-64, 4 jobs): 125/125 objects, **0 failures**, 92 MB of x86-64 code, 325 s.

Open from the census: SSE2/MMX **integer** instructions the Rayman lifter never needed (`packuswb`, `psraw`,
`punpck*`, `pmullw`, `psrlw`/`psllw`, MMX `paddw`/`pmulhw`…), a few hundred functions each. They compile as traps
today; they have to be emitted before those functions run. `push 16-bit`, segment moves and `les` are a handful
(likely CRT/SDL code that never runs).

Found on the way: the exe **exports 673 symbols, nearly all `SDL_*` by name** (SDL2 linked statically with
`DECLSPEC` exports). That gives the address of every SDL entry point, so M2 can answer them natively with SDL3
instead of running SDL's Win32 backend.

Before this, the game was tried under Proton Experimental (`play-linux.sh`) on GNOME/Wayland: a black fullscreen
window that only drew after losing focus, with or without Proton's Wayland driver. That is what started the native
port.

## 2026-11-28 — M2 (part 1): the native runtime boots to a window and a GLES context

![first boot](media/m2-first-boot.jpg)

- **Runtime** (`runtime/src`) brought over from the Rayman Origins PC port: loader, guest heap, dispatcher, threads,
  kernel32, the C runtime (now `msvcr100.dll`, 9 functions added in `hle_crt_extra.c`). The Rayman-only parts
  (D3D9/Vulkan, XAudio2, DirectInput, Bink, touch, the compressed archive) were left out.
- **SDL2 → SDL3.** The lifter now wraps every exported `SDL_*` function (`tools/lift/natives.txt`, 665 found): the
  wrapper calls `n_SDL_<name>` when the runtime defines it, the lifted SDL2 code otherwise. Native so far:
  window and displays (`sdl_video.c`), the event queue, keyboard and mouse with SDL2's 56-byte events
  (`sdl_events.c`), game controllers and `SDL_Init` (`sdl_pad.c`), base and pref paths (`sdl_paths.c`). Threads,
  mutexes, timers and files stay lifted: SDL2 builds them on kernel32, which the runtime answers.
- **EGL / GLES** (`hle_gl.c`): the 13 EGL and 55 GLES functions ANGLE exported, by ordinal, answered with SDL3's GL
  context (ES 2 profile) and the system's `libGLESv2`. First run: `OpenGL ES 3.2 Mesa`, context made.
- `SetCurrentDirectory` is real now (the game changes to `data\` and opens its `.pak` files relative to it).
- The game then stops in its sound manager: it calls **virtual** methods of FMOD Event objects
  (`EventProject::getGroupByIndex`, `EventGroup::getInfo`), so dummy FMOD answers are not enough.

Change of plan for FMOD: instead of the native FMOD Ex library (whose objects the game would still reach through
guest vtables), **`fmodex.dll` and `fmod_event.dll` get lifted too** (0.9 + 0.3 MB of code, the C runtime linked in,
imports only kernel32 / winmm / a few stubs). FMOD then runs exactly as on Windows and only its audio output
(`waveOut`) needs a bridge to SDL3. Both DLLs want base 0x10000000: `fmod_event.dll` is lifted rebased, and the
loader applies its relocations.

## 2026-11-28 — M2/M3: FMOD lifted, the title screen drawn natively at 60 fps

![title screen, native Linux build](media/m3-title-native.png)

*Frame 900 of a hidden test run (`SK_SHOT`), the GLES back buffer read back: Linux x86-64, no Wine, Mesa GLES 3.2.*

- **FMOD lifted with the game.** `fmodex.dll` (3,803 functions) and `fmod_event.dll` (2,188) go through the same
  discovery and lifter (`private/lifted_fmodex`, `private/lifted_fmod_event`, each with its own address table, merged
  at startup in `dispatch.c`). `fmod_event.dll` is lifted rebased to 0x11000000 (a rebased copy in `private/modules`
  only for analysis); the loader loads the original and applies its `.reloc`. Their `DllMain`s run before the game's
  entry point; the heap arena now starts above them (0x11100000).
- **Integer SIMD** (`tools/lift/emit_simdint.py`): unpacks, saturating packs and adds, 16-bit multiplies,
  `pmaddwd`, averages, word shifts, `pshuflw/hw/w`, `cvtpi2ps`/`cvtps2pi`, non-temporal stores, for MMX and SSE2
  with one lane engine. The game and FMOD now lift with only 3DNow! (never taken: no 3DNow! in our cpuid) and
  16-bit/segment oddities left.
- **winmm `waveOut` on SDL3** (`hle_winmm.c`) for FMOD's output, with the registry / ACM / sockets answering "not
  available".
- The game boots, loads its data and runs the title screen at 62 fps. FMOD asks for DirectSound first and reports no
  device, so the game continues **without sound** (next: DirectSound for FMOD). `SK_FPS=1` prints the frame rate.

## 2026-11-28 — sound, clean exit: playable on Linux

- **Sound.** FMOD's Windows output is DirectSound: `hle_dsound.c` (from the Rayman Origins port) mixes its buffers
  with SDL3. `DirectSoundEnumerateW` must list a real device with a GUID after the primary driver: FMOD counts only
  those, and with zero drivers the game picks `FMOD_OUTPUTTYPE_NOSOUND`. A 30 s capture of the title screen
  (`USF_AUDIO_DUMP`): peak 0.64, RMS 0.12, the title music.
- `_fmode` / `_commode` (CRT data) and the wsock32 ordinals FMOD imports are bound.
- **Exit.** The game ends with its own "Force Exit"; its atexit handlers wait on threads already gone, so the runtime
  now exits without running them (`USF_RUN_ATEXIT=1` to run them).
- `play-native.sh` starts the native build (the desktop entry points to it now).

## 2026-11-28 — touch mock-up (Android), second round

[docs/mockups/touchpad.html](mockups/touchpad.html), after the user's choices: the virtual gamepad appears **only in
game**; menus are touched directly (a tap moves the game's cursor to the item and confirms); on the name screen a tap
types the letter and Enter confirms. Buttons are round, white, pixel art: each one is drawn on a 32x32 grid (a pixel
ring + a Lucide icon rasterised without smoothing) and scaled up. The d-pad is one ring with the same arrow turned to
its four sides; its input is 8-way (a diagonal presses two directions, e.g. down + side during the shovel drop).

| In game, side bars | In game, ultrawide | Name screen (stand-in) |
|---|---|---|
| ![](media/mock-touch2-side_play.jpg) | ![](media/mock-touch2-wide_play.jpg) | ![](media/mock-touch2-side_named.jpg) |

## 2026-11-28 — first look at 21:9

`SK_RES=2560x1080` forces the window size; `SK_KEYS=<frame>:<key>,...` presses keys at given frames (tests; the game
confirms with K on keyboard). At 2560x1080 the game draws its picture centred at its own aspect with black sides: no
stretching, and no wider view (menus, profile select and the story intro checked; a stage not reached yet in a
60 s run).

![21:9 window, profile select](media/m3-uw-2560x1080-profile.jpg)

## 2026-11-29 — M5 (part 1): Android arm64, the title screen on a Galaxy S23

![Galaxy S23, native arm64](media/m5-android-s23-title.jpg)

*Screenshot from the phone (`adb exec-out screencap`): Snapdragon 8 Gen 2, Adreno 740, OpenGL ES 3.2.*

- The lifted game and FMOD compile for arm64 with no failures (125 + 15 + 5 files, NDK r28, 4 jobs).
- `tools/android/build_native.sh` links `libmain.so` (89 MB: runtime + game + FMOD + address and call-site tables)
  against SDL3 3.4 and the phone's GLES; `tools/android/build_apk.sh` makes the APK without Gradle (38 MB).
- `GameActivity` (an `SDLActivity`) passes the game folder (`<external files>/game`) and the data folder.
  `tools/android/push_game.sh` copies the player's copy there by adb (and opens its permissions: adb's files belong
  to the shell user, and the app could not read `fmodex.dll` at first). A launcher that imports the copy comes later.
- It boots like on Linux: FMOD with SDL3's audio (low-latency output), the title screen. No touch controls yet: for
  now it needs a gamepad.

## 2026-11-29 — the on-screen gamepad

![the touch controls drawn over the game (PC test, SK_TOUCH=1)](media/m5-touch-pad-pc.png)

`runtime/src/touch.c`: an SDL3 **virtual gamepad** is attached at `SDL_Init`, so the game sees a normal controller
and its own bindings apply (A jump, X attack, Y relic, L/R switch relics, Start pause, Back items). Fingers (SDL3
finger events, every touch device) press its buttons; the d-pad takes 8 directions from the finger's angle (a
diagonal presses two) and follows the finger. The controls are drawn before each swap with their own GLES program,
in the agreed look: round white pixel-art buttons (32x32 grids: a ring + a Lucide icon from
`tools/touch_icons.py` → `runtime/src/touch_icons.h`, nearest filtering), the d-pad's arrow turned to its four sides.
The game's GL state is saved and put back around it. On Android it is always on (`SK_NO_TOUCH` to hide); on the PC
`SK_TOUCH=1` turns it on with the mouse as a finger. Still to do: hide it in menus, tap menu items, the name screen.

## 2026-11-29 — tablet, clean borders, adaptive icon

![Galaxy Tab S6 Lite (Adreno 618), the first stage with the touch controls](media/m5-tablet-plains.jpg)

- Installed on a Galaxy Tab S6 Lite (SM-P613, Adreno 618, Android 14): a 5:3 screen, the game's own shape.
- The back buffer is cleared whole after every swap (`hle_gl.c`): the game clears only its viewport, so the borders
  kept old frames and the touch buttons smeared there. Borders are black now.
- The APK icon is an adaptive icon that fills the launcher's shape: the art inside the GOG medallion's ring, its edge
  stretched to the square, on black (`tools/android/build_apk.sh`).

## 2026-11-29 — ultrawide in a stage

![2340x1080, virtual screen 520x240, the first stage (paused)](media/m6-ultrawide-plains-520.jpg)

With the virtual screen at 520x240 the stage is drawn across the whole 20:9 picture: the camera shows more of the
level on both sides, the pause menu stays centred. Seen so far: the HUD's black band stays 400 wide (centred, the sky
shows at its ends); a black strip on the far left at the stage start (to check: the level's left end or a clip).
Reached with `SK_KEYS` spamming K through the profile select and Return through the intro.

## 2026-11-29 — the launcher (import only)

The app's first screen only puts the player's own files in (nothing of the game ships in the APK):
- `LauncherActivity` / `LauncherView`: the game's title-screen look drawn on a Canvas (black, the logo or the name in
  gold, a menu in Press Start 2P — the face of the game's menu font, OFL, `android/assets` — with a pixel shovel as
  the cursor, grass and dirt along the bottom). Without the files: one item, IMPORTAR ARQUIVOS, with a big shovel
  digging; then PASTA DO JOGO or .ZIP DO JOGO (system pickers); a bar fills with dirt while copying; then JOGAR.
  Once the files are in, the app opens straight into the game.
- `Importer`: copies ShovelKnight.exe, the two FMOD DLLs and data/ from a folder (the game folder or one above it)
  or a .zip (at its root or under a top folder) into files/game, and checks ShovelKnight.exe's SHA-256: only the GOG
  4.1a executable matches the recompiled code.
- The logo comes from the player's copy: the first time the title screen has been up 90 frames the runtime cuts the
  bright upper part out at the game's pixel size (`hle_gl.c`, `files/launcher/logo.rgba`, 264x113).
- Saves and the port's settings go in the game's own Options menu (next); `Saves.java` holds the import/export
  logic for it (the PC's `%APPDATA%\Yacht Club Games\Shovel Knight` files, same format).

## 2026-11-29 — launcher mock-up with the game's real assets

[docs/mockups/launcher.html](mockups/launcher.html) draws the launcher as the game's own title screen, at the game's
virtual 520x240 (a 20:9 phone), with assets taken from the player's copy into `private/launcher/` (not in git):
the logo, the shovel cursor and the copyright line from the title screen of the native build captured at 2080x960
(an exact 4x, sampled down to the game's pixels); the window frame (9-sliced, 14-pixel ornamented corners) and the
blue [ ] cursor from the Options window; the menu font: `fonts/pressStart_8` (BMFont) from `data/global_vram.pak`
(the `.pak` lists its files by name: a count, a table of 64-bit offsets, a table of name offsets). The game shades its
menu text (white, grey last row, dark pixels above); the mock-up imitates that. States: home (IMPORTAR ARQUIVOS),
pick (folder / .zip in an Options-style window), copying (a dirt bar, the shovel cursor riding it), ready (JOGAR).

| Home / pick | Copying / ready |
|---|---|
| ![](media/mock-launcher-home-pick.jpg) | ![](media/mock-launcher-copy-ready.jpg) |

## 2026-11-29 — the launcher in the game's look, on the tablet

![launcher on the Galaxy Tab S6 Lite (personal build)](media/m5-launcher-tablet.jpg)

`LauncherView` now draws the mock-up's look at the game's pixel size (240 lines, the screen's width) into a small
bitmap scaled up without smoothing: the logo, the shovel cursor, Options-style windows (9-sliced frame, blue [ ]),
the game's menu font with its shading, "PROJETO BELMANTE 2026" at the bottom. The art comes from the runtime's cut of
the player's own title screen (logo), from a personal build's `assets/game/` (packed by `build_apk.sh` from
`private/launcher`), or from our stand-ins (`SK_PUBLIC=1`: nothing of the game in the APK).

## Feats (achievements) and Station-Z cloud saves (2026-11-29)

The game has its own achievements, the **feats**: 105 in use (Shovel 45, Plague 20, Specter 20, King 20; 33 more
slots unused), with no Steam or GOG Galaxy behind them in the GOG 4.1a build. What was found in the executable:

| What | Where |
|---|---|
| Unlock (`AchievementDefines.cpp`): sets the flag, shows "FEAT ACCOMPLISHED" when the option is on | `0x470190` (cdecl: index, 0, delay) |
| Is unlocked | `0x46FFC0`: `[0xCDCC80 + 0x14 + 4*i] != 0` (manager singleton `0xCEEC38` → `0xCDCC80`; `+0x10` = show the toast) |
| Definitions, 24 bytes each | `0xBCA640`: `+8` icon sheet (`menus/featsIcons*.anb`), `+12` internal name, `+20` campaign (0 Shovel, 1 Plague, 2 Specter, 3 King, 6 unused) |
| Texts | `loctext/menus.stb`, keys `achievement_name_<i+1>` / `achievement_description_<i+1>` (open `0x405720` + `0x405780`, look up `0x405a30`; keys hashed with lookup3 `0x418ca0`, seed 123456789) |
| Icons | `menus/featsIcons*.anb` in `data/global_vram.pak`, frames compressed with wfLZ (cut by `feats_icons.c`, below) |

`runtime/src/feats.c` (called from the swap) keeps `conquistas.json` in the Station-Z format: ids
`<campaign>_<name>` (e.g. `shovel_masterAngler`), titles and descriptions read with the game's own functions from the
player's copy (in the game's language; markup dropped), `desbloqueada_em` = when the runtime first saw the flag
(kept in `estado.txt`; a feat never locks again). Folder: Android `files/export`, PC
`~/Documentos/Stationz/shovel-knight-treasure-trove` (XDG Documents), or `SK_EXPORT_DIR`; `SK_EXPORT=0` off.
`SK_FEAT_TEST=<i>` calls the game's unlock for feat i after the title (test). Verified on PC: 105 titles read; the
test unlock showed the game's own toast and wrote the date.

![The game's toast after SK_FEAT_TEST=2](media/feat-toast-master-angler.jpg)

Android: the Station-Z library `br.com.stationz.cloud` (copied unchanged from StationZ `sdk/android/stationz-cloud`,
as in USFIV-PC) in `android/java/br/com/stationz/cloud`; manifest: the provider queries, `StationCloudInit`,
`StationCloudGate`, and the meta-data — save = `files:drive_c/Users/player/AppData/Roaming/Yacht Club Games/Shovel
Knight` with `saveData.bin;session.bin` (render.bin and input.bin stay per device), feats =
`files:export/conquistas.json`. `LauncherActivity.play()` opens the gate first, then the game. No merge after a
restore is needed: `estado.txt` is outside the save, so feats are never lost. Publishing (portal): package
`io.github.belmantegu.shovelknightpc`, "Save na nuvem" on, the APK certificate's SHA-256
(`apksigner verify --print-certs private/android/shovel-knight-pc.apk`; today's build, signed with the debug key: `179513925707ce4ce3cffc91183342b4e61934e3f01b4294f6c1d9476c929401`). Not yet checked on a phone (the S23
disconnected before the install).

### Feat icons

Station-Z keeps only the texts in the cloud; the icons stay on the phone, so the APK cuts them from the player's
copy: `runtime/src/feats_icons.c`, from a low-priority thread at start, writes `<export>/icones/<id>.png` (105
files, 28x28 to 44x44, skipped when already there) and `conquistas.json` then names each one in `imagem_local`
(the library's `AchievementIcons` zips them for the app, never uploaded). What was learned of the formats:

- `.anb`: after the animation records, the marker `ff ff ff 00`, a byte count and the animations' name hashes
  (lookup3 `hashlittle(name, 123456789)`, the same hash as the text keys); 0x18 bytes after a hash in its record is
  the frame index; frame records `(w, h, 32, 0, u64 offset)`, pixels RGBA at offset + 0x28, wfLZ-compressed. Each
  sheet also has an `empty` animation (the grey locked box).
- wfLZ: `"WFLZ"`, packed size, unpacked size, then blocks `(u16 distance, u8 length, u8 literals)`: a match of
  length + 4 bytes, then the literals.

The PNG files are written with stored deflate blocks (no zlib). Verified on PC: 105 icons, pixel-identical to an
independent Python cut, the JSON names all 105.

![Some of the cut icons (Shovel, Plague, Specter, King)](media/feat-icons-cut.jpg)

On the S23 the APK installs and opens (the launcher asks for the game files: that phone has no imported copy yet),
so the phone test with Station-Z waits for an import.

### On the Galaxy S23 (same day)

The game imported from the .zip through the launcher; the Station-Z gate ran first and answered
`SecurityException: game not allowed` (the game is not registered in the portal yet), then the game opened. The
runtime cut the 105 icons and read the 105 titles. Test from adb (the launcher forwards it to `GameActivity`, which
sets `SK_FEAT_TEST`): `adb shell am start -n io.github.belmantegu.shovelknightpc/.LauncherActivity --es feat_test 2`.
The game's own toast showed; after closing (5 s later) and opening again, the log said "1 unlocked in the game's
save": the game writes the feat into saveData.bin by itself.

![The game's toast on the S23](media/feat-toast-s23.jpg)

### Landscape only (same day)

The game could turn portrait: SDL sets the activity's orientation from the window (`setOrientationBis`), overriding
the manifest's `sensorLandscape`. `GameActivity` now overrides it to always ask for sensor landscape (either way
up). Checked on the S23 with the system rotation locked to portrait: the game stayed 2340x1080.

### Ultrawide off by default (same day)

The user's call: the ultrawide doesn't look good enough (the HUD band, the strip at a level's start), so the game
keeps its own 400x240 with side bars. `wide_screen` now runs only with `SK_WIDE=1`. Checked on the S23: no
"virtual screen" change in the log.

## 2026-12-04 — tools to chase "the game closes after a boss"

Players report the game closing right after a boss is beaten. To get there without playing, `runtime/src/devtools.c`
(test tools, all off unless asked):

| Variable | What it does |
|---|---|
| `SK_STATE=<index>` | At the title, asks the game for that state with its own request (`0x404390` on the state manager `0xD34070`: index, transition out, transition in). Indices are the state table's (`private/analysis/gamestates.txt`): 13 Plains, 116 level map, 205 the Black Knight boss challenge. Plains starts fine from the title. |
| `SK_PAD=<from>-<to>:<button>,...` | Holds a virtual-gamepad button between two frames (PC needs `SK_TOUCH=1`); scripted keyboard keys do not move the player. |
| `SK_FINDHP=<frame>` | Notes every heap float of 8.0, reports the first that becomes 7.0 (a hit) and watches it. Found: the player is `[0xD072CC]`, its life component at `+0xBD0`, life a float at `+0x20`; written by `0x73BD40`. |
| `SK_CHEAT=1` | `0x73BD40` (the life component's "take a hit", thiscall, 2 arguments, one vtable slot at `0xBF31BC`) goes through a thunk: hits on the player are dropped; anyone else's life is set near zero first, so the game's own code kills them. A build with `SK_CFLAGS=-DSK_CHEAT_BUILD` has it on (the test APK `private/android/shovel-knight-pc-TESTE-cheat.apk`, never released). |

Checked on PC: from the title to the Plains (state 13) with the cheat: a beeto dies at the first hit and the life
stays full. The Black Knight boss challenge (205) is a variant with its own rules ("MISS!") and is not where the
reports come from. The memory watch now takes the exact address (`usf_watch_addr`).

The Android build no longer depends on other projects' folders (moved since): SDL3 source, `libSDL3.so` and the JDK
are copied under `private/deps` (ignored by git).

### The boss crash found and fixed (same day)

With the test APK on a Galaxy A32 (Android 13), the Black Knight died at one hit and the game closed; logcat:
`usf: STOP at 00a5bc08: indirect call to an address with no lifted function` (ecx = the state manager). `0xA5BC08`
is a case of a switch in `0xA5B990` (a colour for each game state, called after the boss with state 121): a
two-level MSVC switch (`movzx eax, byte [eax + 0xA5BF80]; jmp [eax*4 + 0xA5BED4]`) whose bound (`cmp eax, 0x151`) is
not in the jump's own block (the block is a loop target). `jumptables.py` gave up on it, so the lifter emitted an
unchecked indirect jump and every case was untranslated. Fix: `_bound_before` reads the nearest `cmp reg, N` in the
0x40 bytes before the block. Discovery now finds 1882 switch tables (1880 before; the other one is in `0x761330`);
the 61 "gap" functions that were in fact case bodies of those two switches are inside them now. No table-shaped
jump (`jmp [R*4 + T]`) is left without a table. Callsites unchanged; 3 lifted files changed.

## 2026-12-04 — names from the Linux build (a map, not a new base)

The player's GOG installer also has the Linux build (`shovel_knight_treasure_trove_4_1_36252.sh`, 4.1 of Feb 2020;
ours is the Windows 4.1a). Its executables are **not stripped**: ~22,600 named functions (`nm`). They stay a
reference only (copied to `private/linux-ref/`, ignored by git); the APK is still the Windows build lifted (GLES via
ANGLE, saves and imports unchanged).

`tools/funcs/linux_names.py` names the Windows functions from the 32-bit Linux one: (1) the same set of referenced
strings, unique on both sides (paths reduced to the file name: MSVC and GCC keep different ones; the Linux code is
PIC, strings are `[ebx + offset]` from `.got.plt`); (2) the best near match of the string sets; (3) callees in order,
aligned on the ones already matched; (4) vtables: a Windows vtable (3+ function pointers in `.rdata`) pairs with the
`_ZTV` that holds its matched methods at a constant slot shift, and its other slots follow. First result: **4081
named (17.9%)**, `private/analysis/names.json`; `--lookup <address>` prints one. Checked against what was found by
hand: `0x470190` `Achievements::AchievementUnlockEvent`, `0x404390` `ycGameFlow::ChangeState`, `0x97ECE0`
`SaveManager::GetSaveData`, `0x405780` `ycLocalizer::Load`.

## 2026-12-04 — the picture off centre on a Galaxy A32

On the A32 the picture sat to the left and short. The log showed why: right after `SDL_CreateWindow` the surface is
still the app area, **2194x1017** (without the navigation bar and the camera cutout); the game reads the drawable
size once there and lays its picture out in it (`viewport 193 0 1808 1017`), and the surface becomes 2400x1080 a
moment later without the game noticing. `CreateWindow` on Android now pumps events until the surface reaches the
display's mode (30 ms on the A32, at most 1.5 s): the game then gets 2400x1080 and centres at `240 0 1920 1080`.
The display modes and bounds the game reads are the window's own size on Android as well.

| Before | After |
|---|---|
| ![](media/a32-before-centering.jpg) | ![](media/a32-after-centering.jpg) |

## 2026-12-04 — a real controller hides the on-screen pad

When a USB or Bluetooth gamepad is connected (`SDL_GetGamepads`, our own virtual pad left out; gamepads only, since
some phones list sensors as joysticks), the on-screen pad is neither drawn nor held. A touch on the screen brings it
back; plugging in a controller again hides it. Counted on connection events and every 60 frames. Test on PC:
`SK_FAKE_PAD=1` attaches a second virtual gamepad that stands for a real one.

![Left: no controller. Right: a controller connected](media/touch-hidden-with-controller.jpg)

Verified by the user on the Galaxy A32 (test APK, cheat on): the Black Knight beaten, the game goes on. The normal
APK (no cheat: no "cheat on" in the log, the surface 2400x1080, the touch pad) is installed there.

## 2026-12-04 — the eye button; controllers on Android

- An eye button beside the pause (Lucide `eye` / `eye-off`) hides and shows the rest of the pad; hidden, only the
  eye is drawn and answers. A controller plugged in hides the pad, unplugging the last one shows it again (replaces
  "a touch brings it back", which hid the pad by mistake). Pictures: no controller; one at start; one plugged in
  while running (`SK_FAKE_PAD`, `SK_FAKE_PAD_AT=<frame>`): the game kept 60 fps on PC.
- Plugging a controller in froze the game on the A32 (no log kept). Two likely causes, both changed: SDL's own
  USB/Bluetooth HID drivers ask for USB permission when a controller is plugged in (a dialog that pauses the game
  behind the fullscreen picture), so on Android controllers go through Android's input (`SDL_HINT_JOYSTICK_HIDAPI`
  0); and the activities now handle `touchscreen|density|fontScale|colorMode|uiMode` changes themselves instead of
  being recreated. To be checked with a controller on the phone.

![No controller / a controller at start / plugged in while running](media/touch-eye-button.jpg)

## 2026-12-04 — release 1.0

`conquistas.json` checked against the Station-Z rules (105 feats, ids `[A-Za-z0-9_.:-]{1,64}` and unique, titles
without the game's markup, a local icon under 256 KB each, ISO dates). The adb feat test (`feat_test`) is gone from
the Android app (it could unlock feats for Station-Z); `SK_FEAT_TEST` stays for PC tests. Version 1.0 (code 2),
signed with the same key as 0.1 (it installs over it; the certificate registered in Station-Z is unchanged). Built
with `SK_PUBLIC=1`: unlike 0.1, no art from the game in the APK (the launcher uses its own until the game's logo is
cut from the player's copy at the first title screen).
