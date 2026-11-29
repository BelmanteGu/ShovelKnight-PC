#!/bin/sh
# Builds the PC (Linux x86-64) executable: the runtime (runtime/src) linked with the lifted game code
# (private/obj/x64, from tools/lift/build_check.sh) into private/build/shovelknight. Run it with the game folder:
#   private/build/shovelknight [<game folder>]        (USF_LOG=1 logs every Windows call; SK_WINDOWED=1 no fullscreen)
set -e
cd "$(dirname "$0")/.."
rm -rf private/build/obj   # no objects of removed sources
mkdir -p private/build/obj
CFLAGS="-O2 -g -Wall -Wno-unused-parameter -ffp-contract=off -fwrapv -fno-strict-aliasing -Iruntime/include -Iruntime/src $(pkg-config --cflags sdl3)"
for f in runtime/src/*.c; do
  nice -n 19 clang $CFLAGS -c "$f" -o "private/build/obj/$(basename "$f" .c).o" || touch private/build/obj/FAILED &
done
wait
[ ! -e private/build/obj/FAILED ] || { echo "runtime: compile errors above"; exit 1; }
for m in "" _fmodex _fmod_event; do         # the game's and FMOD's address tables (tools/lift/lift.py --table)
  nice -n 19 clang -O2 -Iruntime/include -Iprivate/lifted$m -c private/lifted$m/lifted_table.c -o private/build/obj/lifted_table$m.o
done
nice -n 19 clang -rdynamic -o private/build/shovelknight private/build/obj/*.o private/obj/x64/lifted_[0-9]*.o \
  private/obj_fmodex/x64/lifted_[0-9]*.o private/obj_fmod_event/x64/lifted_[0-9]*.o -lm -lpthread -lGLESv2 $(pkg-config --libs sdl3)
echo "built private/build/shovelknight"
