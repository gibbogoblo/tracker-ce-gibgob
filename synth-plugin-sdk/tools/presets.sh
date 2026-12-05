#!/bin/bash
# Builds the factory presets of every GibGob synth into the card folder:
#   gibgob-synths/card/Patches/<code>/<name>.patch
# from the text lists in synth-plugin-sdk/presets/<code>.txt (see tools/presetgen.cpp).
#   tools/presets.sh [code ...]      (default: all)    WAVS=<dir>: also render a note per preset
set -e
SDK="$(cd "$(dirname "$0")/.." && pwd)"
ROOT="$(cd "$SDK/.." && pwd)"
BUILD="${BUILD_DIR:-$SDK/build}/presetgen"
CARD="$ROOT/gibgob-synths/card"
CXX="${HOSTCXX:-g++}"
CC="${HOSTCC:-gcc}"
mkdir -p "$BUILD"

INC="-I$SDK/include -I$ROOT/synth/include -I$ROOT/synth/config -I$ROOT/util/include -I$ROOT/util/3rdparty \
 -I$ROOT/thirdparty/boost/include -I$ROOT/thirdparty/enum_util/include -I$SDK/engines \
 -I$ROOT/util/3rdparty/nanopb -I$ROOT/synth"

# code  source  type id  sample (under the card)
SYNTHS="MRPH:morphangutan.cpp:60:
LILI:lilitron.cpp:61:SynthSamples/LILI/LILITRON.wav
GORILLA:gorillagrain.cpp:62:SynthSamples/GORILLA/GORILLA.wav
CHILL:chillamang.cpp:63:
GIBB:gibborgan.cpp:64:
HOWL:howler.cpp:65:
MAND:mandrill.cpp:66:
MANX:mandrillx.cpp:67:
MANW:mandrillw.cpp:68:
MONK:monkeep.cpp:69:
GELA:gelada.cpp:70:
MANF:mandrillf.cpp:71:"

# the firmware's own protobuf code, once
if [ ! -f "$BUILD/pb.a" ]; then
  for s in "$ROOT/util/3rdparty/nanopb/pb_encode.c" "$ROOT/util/3rdparty/nanopb/pb_decode.c" \
           "$ROOT/util/3rdparty/nanopb/pb_common.c" "$ROOT/synth/source/patch/Patch.pb.c" \
           "$ROOT/synth/source/sequencer/Sequence.pb.c"; do
    $CC -O2 -c -I"$ROOT/util/3rdparty/nanopb" -I"$ROOT/synth" "$s" -o "$BUILD/$(basename "$s" .c).o"
  done
  ar rcs "$BUILD/pb.a" "$BUILD"/*.o
fi

fails=0
for entry in $SYNTHS; do
  IFS=: read -r code src type sample <<< "$entry"
  if [ $# -gt 0 ] && [[ ! " $* " =~ " $code " ]]; then continue; fi
  list="$SDK/presets/$code.txt"
  [ -f "$list" ] || { echo "== $code: no preset list"; continue; }
  echo "== $code"
  $CXX -std=c++20 -includecstdint -O2 -w -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
    -D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $INC \
    "-DPLUGIN_SRC=\"$SDK/engines/$src\"" "$SDK/tools/presetgen.cpp" "$BUILD/pb.a" -o "$BUILD/presetgen_$code"
  out="$CARD/Patches/$code"
  rm -rf "$out"; mkdir -p "$out"
  wavdir=""
  if [ -n "$WAVS" ]; then wavdir="$WAVS/$code"; mkdir -p "$wavdir"; fi
  smp=""; [ -n "$sample" ] && smp="$CARD/$sample"
  "$BUILD/presetgen_$code" "$type" "$list" "$out" "$smp" $wavdir || fails=$((fails+1))
done
[ $fails -eq 0 ] || { echo "$fails synths with failing presets"; exit 1; }
