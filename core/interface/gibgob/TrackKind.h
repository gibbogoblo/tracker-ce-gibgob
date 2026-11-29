#ifndef GIBGOB_TRACKKIND_H_
#define GIBGOB_TRACKKIND_H_

// GibGob OS: changing what a track is (Drum, BONOBONGO, Slice, Stretch, Melodic: TrackKind in
// MelodicTrack.h). The main sequencer cycles them (hold a top button + +/- or Up/Down); the sample
// overview's play mode sets them too. Slice and Stretch are the track's sample's play mode, so every
// track playing that sample follows.

#include "gibgob/MelodicTrack.h"

namespace gibgob
{

// can this track be that kind (Slice and Stretch need a loaded sample)
bool kindPossible(const Sequencer::strPattern* p, int track, TrackKind kind);
// the next / previous kind it can be (dir +1 / -1)
TrackKind nextKind(const Sequencer::strPattern* p, int track, int dir);
// makes the track that kind; false (and nothing changed) if it can't be
bool setTrackKind(Sequencer::strPattern* p, int track, TrackKind kind);

// a sample's play mode, changed as the stock sample screen does it (a streamed sample comes into the
// memory for the modes that need it: false if it doesn't fit, nothing changed)
bool setSamplePlayMode(uint8_t instrument, uint8_t playMode);
// Stretch: how many steps the whole sample lasts (kept in the instrument), and a first guess from its
// length at the current tempo (the nearest power of two)
int stretchSteps(uint8_t instrument);
void setStretchSteps(uint8_t instrument, int steps);
int guessStretchSteps(uint8_t instrument);

} // namespace gibgob

#endif
