# Shovel Knight PC Recomp

Shovel Knight: Treasure Trove (PC, GOG build) recompiled ahead of time from x86 to C, to run natively on Linux and
then on Android. No emulator, no Wine. **No game files are included**: you need your own copy.

- [docs/PLAN.md](docs/PLAN.md): what the executable is, the architecture and the milestones
- [docs/PROGRESS.md](docs/PROGRESS.md): what was done, step by step, with screenshots

## Pipeline

```sh
python3 -m venv .venv && .venv/bin/pip install capstone==5.0.7 pefile pillow
# the GOG install goes in game/ (innoextract setup_shovel_knight_treasure_trove_*.exe -d game)
.venv/bin/python -I tools/funcs/discover.py      # functions -> private/analysis/functions.json
.venv/bin/python -I tools/funcs/callsites.py     # indirect call argument sizes
.venv/bin/python -I tools/lift/lift.py           # C -> private/lifted/
SKIP_A64=1 sh tools/lift/build_check.sh 4        # compile check
```

Everything derived from the game stays in `private/` (ignored by git).
