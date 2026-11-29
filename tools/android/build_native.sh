#!/bin/sh
# Builds the Android arm64 native library private/android/lib/arm64-v8a/libmain.so: the runtime (runtime/src) + the
# lifted game and FMOD (private/obj*/a64, from tools/lift/build_check.sh without SKIP_A64) + their address tables +
# the call-site table linked in, against SDL3 (libSDL3.so, copied next to it) and the phone's GLES.
# Everything derived from the game stays in private/.
# usage: sh tools/android/build_native.sh
# needs: NDK r28, an SDL3 3.4 Android build (SDL3_ANDROID=dir with libSDL3.so, SDL3_SRC=its source tree)
set -e
cd "$(dirname "$0")/../.."
NDK=${NDK:-$HOME/Android/Sdk/ndk/28.2.13676358}
TC=$(ls -d $NDK/toolchains/llvm/prebuilt/*/bin | head -1)
SDL3_SRC=${SDL3_SRC:-$HOME/Documentos/Projetos/Recomps/Castlevania/private/third_party/SDL3-3.4.0}
SDL3_ANDROID=${SDL3_ANDROID:-$HOME/Documentos/Projetos/Recomps/Castlevania/private/build-android/sdl3}
OUT=private/android/lib/arm64-v8a
OBJ=private/android/obj
CC="$TC/clang --target=aarch64-linux-android30"
rm -rf $OBJ; mkdir -p $OBJ $OUT
CFLAGS="-O2 -g -fPIC -Wall -Wno-unused-parameter -ffp-contract=off -fwrapv -fno-strict-aliasing -Iruntime/include -Iruntime/src -I$SDL3_SRC/include"
export CC CFLAGS OBJ                                            # four at a time (a light load on the machine)
ls runtime/src/*.c | xargs -P 4 -I{} sh -c 'nice -n 19 $CC $CFLAGS -c "{}" -o "$OBJ/$(basename "{}" .c).o"'
[ "$(ls $OBJ/*.o | wc -l)" -eq "$(ls runtime/src/*.c | wc -l)" ] || { echo "error: a runtime file did not compile"; exit 1; }
for m in "" _fmodex _fmod_event; do
  $CC -O2 -fPIC -Iruntime/include -Iprivate/lifted$m -c private/lifted$m/lifted_table.c -o $OBJ/lifted_table$m.o
done
cat > $OBJ/callsites_blob.S <<EOS
  .section .rodata
  .global usf_callsites_blob, usf_callsites_blob_end
  .balign 8
usf_callsites_blob:
  .incbin "$PWD/private/analysis/callsite_args.bin"
usf_callsites_blob_end:
EOS
$CC -c $OBJ/callsites_blob.S -o $OBJ/callsites_blob.o
nice -n 19 $CC -shared -o $OUT/libmain.so $OBJ/*.o private/obj/a64/lifted_[0-9]*.o \
  private/obj_fmodex/a64/lifted_[0-9]*.o private/obj_fmod_event/a64/lifted_[0-9]*.o \
  -L$SDL3_ANDROID -lSDL3 -lGLESv2 -lEGL -landroid -llog -lm -Wl,--gc-sections -Wl,-z,max-page-size=16384
cp $SDL3_ANDROID/libSDL3.so $OUT/
[ -n "${USF_KEEP_SYMBOLS:-}" ] || $TC/llvm-strip --strip-debug $OUT/libmain.so
ls -la $OUT
