#!/bin/sh
# Builds the Android APK private/android/shovel-knight-pc.apk without Gradle: aapt2 (resources), javac + d8 (our Java
# and SDL3's), the native libraries from tools/android/build_native.sh, zipalign and apksigner (a local debug key).
# The app icon: icon.png (the GOG icon, from the player's copy; not in the repository), as an adaptive icon.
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
# The app icon fills the launcher's shape (an adaptive icon): the GOG icon is a round medallion (a grey ring on
# white), so only the art inside the ring is kept and its edge is stretched outwards to fill the square; it is the
# foreground layer (108 dp, the art's circle a bit larger than the 72 dp the launcher shows), on a black background.
import math, os
from PIL import Image
out = "private/android/apk/res"
def full_bleed(n):
    if not os.path.exists("icon.png"):
        return Image.new("RGBA", (n, n), (60, 188, 252, 255))
    src = Image.open("icon.png").convert("RGBA")
    k = src.size[0] / 256.0
    cx, cy, r = 130 * k, 130 * k, 100 * k                     # the art inside the ring (measured on the 256 px icon)
    D = n * 0.80                                               # the art's circle on the 108 dp canvas
    im = Image.new("RGBA", (n, n))
    px = im.load()
    for y in range(n):
        for x in range(n):
            dx, dy = (x + 0.5 - n / 2) / (D / 2), (y + 0.5 - n / 2) / (D / 2)
            d = math.hypot(dx, dy)
            if d > 0.985:                                      # outside the art: the colour at its edge, outwards
                dx, dy = dx / d * 0.985, dy / d * 0.985
            px[x, y] = src.getpixel((min(src.size[0] - 1, max(0, int(cx + dx * r))), min(src.size[1] - 1, max(0, int(cy + dy * r)))))
    return im
for d, s in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
    os.makedirs(f"{out}/mipmap-{d}", exist_ok=True)
    fg = full_bleed(s * 108 // 48)
    fg.save(f"{out}/mipmap-{d}/ic_launcher_fg.png")
    legacy = fg.crop((fg.size[0] * 18 // 108, fg.size[1] * 18 // 108, fg.size[0] * 90 // 108, fg.size[1] * 90 // 108))
    legacy.resize((s, s), Image.LANCZOS).save(f"{out}/mipmap-{d}/ic_launcher.png")
os.makedirs(f"{out}/mipmap-anydpi-v26", exist_ok=True)
open(f"{out}/mipmap-anydpi-v26/ic_launcher.xml", "w").write(
    '<?xml version="1.0" encoding="utf-8"?>\n<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
    '    <background android:drawable="@android:color/black" />\n'
    '    <foreground android:drawable="@mipmap/ic_launcher_fg" />\n</adaptive-icon>\n')
PY
cp -r android/res/* $W/res/
$BT/aapt2 compile --dir $W/res -o $W/compiled/res.zip
$BT/aapt2 link -o $W/base.apk -I $JAR --manifest android/AndroidManifest.xml --java $W/gen \
  --min-sdk-version 30 --target-sdk-version 34 ${USF_DEBUGGABLE:+--debug-mode} $W/compiled/res.zip
find android/java $SDL3_SRC/android-project/app/src/main/java/org/libsdl $W/gen -name '*.java' > $W/sources.txt
$JDK/bin/javac -nowarn --release 17 -classpath $JAR -d $W/classes @$W/sources.txt 2> $W/javac.log || { cat $W/javac.log; exit 1; }
$BT/d8 --release --min-api 30 --lib $JAR --output $W $(find $W/classes -name '*.class')
cp $W/base.apk $W/unsigned.apk
.venv/bin/python -I - <<'PY'
import glob, os, zipfile
with zipfile.ZipFile("private/android/apk/unsigned.apk", "a", zipfile.ZIP_DEFLATED) as z:
    z.write("private/android/apk/classes.dex", "classes.dex")
    for so in sorted(glob.glob("private/android/lib/arm64-v8a/*.so")):
        z.write(so, "lib/arm64-v8a/" + os.path.basename(so))
    for a in sorted(glob.glob("android/assets/*")):       # the launcher's font (Press Start 2P, OFL)
        z.write(a, "assets/" + os.path.basename(a))
    # personal builds: the launcher's art from the player's own copy (private/launcher, docs/mockups/launcher.html);
    # SK_PUBLIC=1 leaves it out (the launcher then uses its own stand-ins and the logo the runtime cuts out later)
    if not os.environ.get("SK_PUBLIC") and os.path.exists("private/launcher/panel9.png"):
        for n in ("logo.png", "cursor.png", "panel9.png", "brackets.png"):
            z.write("private/launcher/" + n, "assets/game/" + n)
        js = open("private/launcher/font_fnt.js").read()
        z.writestr("assets/game/font.json", js[js.index("=") + 1:].rstrip().rstrip(";"))
        print("personal build: the launcher art from private/launcher")
PY
$BT/zipalign -f -P 16 4 $W/unsigned.apk $W/aligned.apk
KEY=private/android/debug.keystore
[ -f $KEY ] || $JDK/bin/keytool -genkeypair -keystore $KEY -storepass android -keypass android -alias sk \
  -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Shovel Knight PC Recomp" > /dev/null 2>&1
$BT/apksigner sign --ks $KEY --ks-pass pass:android --key-pass pass:android --out private/android/shovel-knight-pc.apk $W/aligned.apk
$BT/apksigner verify private/android/shovel-knight-pc.apk && ls -la private/android/shovel-knight-pc.apk
