#!/bin/sh
# GibGob OS host tests: run the real note engine, chord builder and screen
# drawing code on a computer, with the hardware parts faked.
#   ./gibgob-tests/run.sh
set -e
cd "$(dirname "$0")"
CORE=../core
G=$CORE/interface/gibgob
FLAGS="-std=c++17 -Wall -g -fsanitize=address,undefined -I stubs -I $CORE/source -I $CORE/interface -I $G"
mkdir -p build
# PERC: the LXR-02's sound engine (C) and GibGob's voices around it
LXR=""
for f in $CORE/libs/lxr/*.c $CORE/libs/lxr/Soundengine/DSPAudio/*.c; do
    o=build/lxr_$(basename $f .c).o
    # (the LXR shifts negative samples left: fine with gcc, so that check is off for its code)
    gcc -std=gnu11 -Wall -g -O1 -fsanitize=address,undefined -fno-sanitize=shift -I $CORE/libs -c $f -o $o
    LXR="$LXR $o"
done
g++ $FLAGS engine_test.cpp $CORE/source/gibgob/MelodicTrack.cpp $CORE/source/gibgob/Automation.cpp $CORE/source/gibgob/Song.cpp $CORE/source/gibgob/ChordFeel.cpp $CORE/source/gibgob/Offspring.cpp -o build/engine_test
g++ $FLAGS chord_test.cpp -o build/chord_test
g++ $FLAGS impro_test.cpp $CORE/source/gibgob/Impro.cpp -o build/impro_test
g++ $FLAGS automation_test.cpp $CORE/source/gibgob/Automation.cpp -o build/automation_test
g++ $FLAGS library_test.cpp $CORE/source/gibgob/Library.cpp -o build/library_test
g++ $FLAGS screen_test.cpp $G/PianoRollControl.cpp $G/TableControl.cpp $G/ChordCanopy.cpp $G/DrumSeqControl.cpp $G/PerformControl.cpp $G/VisionControl.cpp $G/MainSeqControl.cpp $G/GameMenuControl.cpp $G/SynthEditControl.cpp $G/gibgobUi.cpp $CORE/libs/Audio/AudioProfile.cpp -I $CORE/libs/Audio $CORE/source/gibgob/SynthLayout.cpp \
    $CORE/source/gibgob/MelodicTrack.cpp $CORE/source/gibgob/Automation.cpp $CORE/source/gibgob/ChordFeel.cpp $CORE/source/gibgob/PerformFx.cpp \
    $G/PercEditView.cpp $G/SampleEditView.cpp $G/MasterEditView.cpp $CORE/source/gibgob/MasterFx.cpp $CORE/source/gibgob/perc/Perc.cpp -I $CORE/libs $LXR -o build/screen_test
g++ $FLAGS -std=c++20 perform_test.cpp $CORE/source/gibgob/PerformFx.cpp -o build/perform_test
g++ $FLAGS master_test.cpp $CORE/source/gibgob/MasterFx.cpp -o build/master_test
g++ $FLAGS -O1 whistle_test.cpp $CORE/source/gibgob/Whistle.cpp -o build/whistle_test
g++ $FLAGS -O1 -I $CORE/libs/Audio stretch_test.cpp -o build/stretch_test
g++ $FLAGS -O1 autotune_test.cpp $CORE/source/gibgob/AutotuneFx.cpp -o build/autotune_test
g++ $FLAGS songtake_test.cpp $CORE/source/gibgob/SongTake.cpp -o build/songtake_test
g++ $FLAGS -O1 -I $CORE/libs starter_test.cpp $CORE/source/gibgob/Starter.cpp $CORE/source/gibgob/Library.cpp $CORE/source/gibgob/perc/Perc.cpp $LXR -o build/starter_test
g++ $FLAGS -O1 -I $CORE/libs perc_test.cpp $CORE/source/gibgob/perc/Perc.cpp $LXR -o build/perc_test
# the synth host's MIDI routing (chord locks reach the voices), against the real InstrumentImpl
SYN=../synth
g++ -std=c++20 -includecstdint -DPRODUCT=WAVE -DPRODUCT_WAVE -I $SYN/include -I $SYN/source -I $SYN/config \
    -I ../util/include -I ../util/3rdparty instrument_cc_test.cpp $SYN/source/instrument/InstrumentImpl.cpp \
    $SYN/source/instrument/InstrumentTypeRegistry.cpp -o build/instrument_cc_test
./build/engine_test
./build/chord_test
./build/automation_test
./build/library_test
./build/screen_test
./build/perform_test
./build/master_test
./build/whistle_test
./build/perc_test
./build/starter_test
./build/impro_test
./build/stretch_test
./build/instrument_cc_test
./build/autotune_test
./build/songtake_test
