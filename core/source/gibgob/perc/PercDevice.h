// SPDX-License-Identifier: GPL-3.0-only
#ifndef GIBGOB_PERC_DEVICE_H_
#define GIBGOB_PERC_DEVICE_H_

// The Mini side of BONOBONGO (Perc.h): the one engine, which tracks play it, the project's file
// (perc.bin, next to the synth patches) and the audio.
//
// BONOBONGO is a track type (TrackType::Bongo, per pattern like the others): a BONOBONGO track's
// steps play its voice. Each of the 8 tracks has its own voice and sound for the whole project.

#include "gibgob/perc/Perc.h"
#include "mtSequencer.h"

#include <stdint.h>

namespace gibgob
{
namespace perc
{

// once, when the UI starts (the hook into the note engine)
void init();

// a track just became a BONOBONGO track: the first time, it gets kick, snare, hat or cowbell
void becameBongo(int track);
// a project from before BONOBONGO was a track type: the pattern's drum tracks become BONOBONGO
// tracks (true: something changed; call when a pattern is opened)
bool migratePattern(Sequencer::strPattern* p);
// does this track play BONOBONGO (its type is BONOBONGO)
bool playsPerc(int track);

// the track's sound (UI thread; the audio interrupt is held off while it changes)
const Sound& sound(int track);
void setSound(int track, const Sound& s);
void setValue(int track, int param, int value);
void setHatOpen(int track, bool open);
// a whole kit onto the PERC tracks: the drum tracks in order take D1, SN, CH, D2, D3, OH, CY
void loadKit(int kit);
// a hit from the UI (pads, editor preview): 60 = the sound's own pitch
// locks: the hit's parameter locks (kind, value, kind, value; Perc.h LockKind) or nullptr
void play(int track, uint8_t velocity, int note = 60, const uint8_t* locks = nullptr);
float level(int track);
bool sounding(int track);

// the audio node: adds PERC into the block (n: a multiple of 64)
void render(float* left, float* right, int n);
// with the master duck (see Engine::render): every track but exemptTrack ducked, what it takes into awayL / R
void render(float* left, float* right, int n, float duckFrom, float duckTo, int exemptTrack, float* awayL,
            float* awayR);

// the project's file
void loadWorkspace();                 // after a project was opened into the workspace
void saveWorkspace();                 // when the workspace project is saved
void newProject();                    // a new project: PERC off, the default sounds
void copyProjectFile(const char* fromFolder, const char* toFolder); // project <-> workspace
void markChanged();
// the editor's look (SynthEditControl.h: kLookBlast, kLookClub, kLookRed), saved with the project
int look();
void setLook(int look);

} // namespace perc
} // namespace gibgob

#endif
