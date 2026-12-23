#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
sdk="$ANDROID_HOME"
bt="$sdk/build-tools/35.0.0"
lib="$sdk/platforms/android-35/android.jar"
if [[ ! -x "$bt/d8" || ! -f "$lib" ]]; then
  "$sdk/cmdline-tools/latest/bin/sdkmanager" "platforms;android-35" "build-tools;35.0.0"
fi
mkdir -p classes dex tests
javac -d tests Wire.java WireTest.java
java -ea -cp tests music.gibgob.link.WireTest
javac -encoding UTF-8 -source 8 -target 8 -classpath "$lib" -d classes Wire.java Link.java Card.java Direct.java
jar cf classes.jar -C classes .
"$bt/d8" --min-api 29 --lib "$lib" --output dex classes.jar
test -s ../package/TrackerMini_GibGobOS_0.72f_Link.ptf
test -s ../package/Synths/CHILL.psyn
"$bt/aapt" package -f -M AndroidManifest.xml -I "$lib" -S res -A ../package -F base.apk
zip -j base.apk dex/classes.dex
"$bt/zipalign" -f 4 base.apk aligned.apk
export SIGN_PASS="$(openssl rand -hex 24)"
keytool -genkeypair -keystore test.jks -storepass:env SIGN_PASS -keypass:env SIGN_PASS -alias link -keyalg RSA -keysize 3072 -validity 3650 -dname "CN=GibGob Link test"
"$bt/apksigner" sign --ks test.jks --ks-pass env:SIGN_PASS --out GibGob-Link.apk aligned.apk
rm test.jks
"$bt/apksigner" verify --verbose GibGob-Link.apk
unzip -tq GibGob-Link.apk
sha256sum GibGob-Link.apk
