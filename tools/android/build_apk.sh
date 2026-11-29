#!/bin/sh
# Builds the Android APK private/android/shovel-knight-pc.apk without Gradle: aapt2 (resources), javac + d8 (our Java
# and SDL3's), the native libraries from tools/android/build_native.sh, zipalign and apksigner (a local debug key).
# The app icon: icon.png (the GOG icon, from the player's copy; not in the repository) when present.
# usage: sh tools/android/build_apk.sh            (run tools/android/build_native.sh first)
set -e
cd "$(dirname "$0")/../.."
SDK=${SDK:-$HOME/Android/Sdk}
BT=$SDK/build-tools/35.0.0
JAR=$SDK/platforms/android-35/android.jar
JDK=${JDK:-$HOME/Documentos/Projetos/Recomps/Skullgirls/deps/jdk}
SDL3_SRC=${SDL3_SRC:-$HOME/Documentos/Projetos/Recomps/Castlevania/private/third_party/SDL3-3.4.0}
W=private/android/apk
export PATH="$JDK/bin:$PATH"
rm -rf $W; mkdir -p $W/res $W/gen $W/classes $W/compiled
.venv/bin/python -I - <<'PY'
import os
from PIL import Image
out = "private/android/apk/res"
for d, s in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
    os.makedirs(f"{out}/mipmap-{d}", exist_ok=True)
    img = Image.open("icon.png").convert("RGBA") if os.path.exists("icon.png") else Image.new("RGBA", (s, s), (60, 188, 252, 255))
    img.resize((s, s), Image.LANCZOS).save(f"{out}/mipmap-{d}/ic_launcher.png")
PY
cp -r android/res/* $W/res/
$BT/aapt2 compile --dir $W/res -o $W/compiled/res.zip
$BT/aapt2 link -o $W/base.apk -I $JAR --manifest android/AndroidManifest.xml --java $W/gen \
  --min-sdk-version 30 --target-sdk-version 34 ${USF_DEBUGGABLE:+--debug-mode} $W/compiled/res.zip
find android/java $SDL3_SRC/android-project/app/src/main/java/org/libsdl $W/gen -name '*.java' > $W/sources.txt
$JDK/bin/javac -nowarn --release 17 -classpath $JAR -d $W/classes @$W/sources.txt 2>&1 | grep -v "^Note:" || true
$BT/d8 --release --min-api 30 --lib $JAR --output $W $(find $W/classes -name '*.class')
cp $W/base.apk $W/unsigned.apk
.venv/bin/python -I - <<'PY'
import glob, os, zipfile
with zipfile.ZipFile("private/android/apk/unsigned.apk", "a", zipfile.ZIP_DEFLATED) as z:
    z.write("private/android/apk/classes.dex", "classes.dex")
    for so in sorted(glob.glob("private/android/lib/arm64-v8a/*.so")):
        z.write(so, "lib/arm64-v8a/" + os.path.basename(so))
PY
$BT/zipalign -f -P 16 4 $W/unsigned.apk $W/aligned.apk
KEY=private/android/debug.keystore
[ -f $KEY ] || $JDK/bin/keytool -genkeypair -keystore $KEY -storepass android -keypass android -alias sk \
  -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Shovel Knight PC Recomp" > /dev/null 2>&1
$BT/apksigner sign --ks $KEY --ks-pass pass:android --key-pass pass:android --out private/android/shovel-knight-pc.apk $W/aligned.apk
$BT/apksigner verify private/android/shovel-knight-pc.apk && ls -la private/android/shovel-knight-pc.apk
