# Progress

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
