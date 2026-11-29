#!/bin/sh
# Copies the player's game folder (game/: the GOG install) to the phone, into the app's external files folder, where
# GameActivity looks for it. Only the files the game reads: the executable, FMOD's DLLs and data/.
# usage: sh tools/android/push_game.sh [game folder]
set -e
G=${1:-game}
PKG=io.github.belmantegu.shovelknightpc
D=/sdcard/Android/data/$PKG/files/game
adb shell mkdir -p $D
for f in ShovelKnight.exe fmodex.dll fmod_event.dll; do adb push "$G/$f" $D/; done
adb push "$G/data" $D/
adb shell chmod -R 777 $D        # adb's files are the shell user's: the app could not open them
adb shell ls $D | head
