#!/bin/sh
# Builds KorikiMirror.apk without gradle. Java only (no native code), so the same APK runs
# on 32-bit (armeabi-v7a) and 64-bit (arm64-v8a) devices, Android 5.1 (Fire OS 5) and later.
#   ANDROID_HOME  SDK with build-tools 36.0.0 and platforms/android-36 (default ~/Android/Sdk)
#   JAVA_HOME     JDK 17+ (default /opt/android-studio/jbr)
#   KEYSTORE      signing keystore. Default: ~/.android/koriki-mirror.jks (the release key: every
#                 published version must be signed with it, or users have to uninstall to update)
#                 with its password in ~/.android/koriki-mirror.pass; without it, the debug keystore.
set -e
cd "$(dirname "$0")"
SDK=${ANDROID_HOME:-$HOME/Android/Sdk}
BT=$SDK/build-tools/36.0.0
JAR=$SDK/platforms/android-36/android.jar
JDK=${JAVA_HOME:-/opt/android-studio/jbr}
REL=$HOME/.android/koriki-mirror.jks
if [ -z "$KEYSTORE" ] && [ -f "$REL" ]; then
    KS=$REL; KS_PASS=${KS_PASS:-$(cat "$HOME/.android/koriki-mirror.pass")}; KEY_PASS=${KEY_PASS:-$KS_PASS}
    echo "signing with the release key $REL"
else
    KS=${KEYSTORE:-$HOME/.android/debug.keystore}
fi
rm -rf build && mkdir -p build/gen build/classes build/dex
$BT/aapt2 compile --dir res -o build/res.zip
$BT/aapt2 link -o build/base.apk --manifest AndroidManifest.xml -I $JAR --java build/gen build/res.zip
$JDK/bin/javac -nowarn -Xlint:none --release 8 -cp $JAR -d build/classes $(find src build/gen -name '*.java') 2>&1 \
    | grep -v "^warning: \[options\]\|^Note:\|^[0-9]* warning" || true
$BT/d8 --release --min-api 22 --lib $JAR --output build/dex $(find build/classes -name '*.class')
cp build/base.apk build/unsigned.apk
(cd build/dex && zip -q ../unsigned.apk classes.dex)
$BT/zipalign -f 4 build/unsigned.apk build/aligned.apk
if [ ! -f "$KS" ]; then
    mkdir -p "$(dirname "$KS")"
    $JDK/bin/keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias androiddebugkey \
        -dname "CN=Android Debug,O=Android,C=US" -keyalg RSA -validity 10000
fi
$BT/apksigner sign --ks "$KS" --ks-pass pass:${KS_PASS:-android} --key-pass pass:${KEY_PASS:-android} \
    --out KorikiMirror.apk build/aligned.apk 2>&1 | grep -v "^WARNING" || true
$BT/apksigner verify --print-certs KorikiMirror.apk 2>/dev/null | grep -m1 "certificate DN"
ls -l KorikiMirror.apk
