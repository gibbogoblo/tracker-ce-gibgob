#ifndef GIBGOB_OFFSPRING_H_
#define GIBGOB_OFFSPRING_H_

// Offspring: a slight variation of a pattern (song mode, Middle on a clip > Offspring).
// The groove stays: downbeats stay put, chords stay chords. Around them a few hits drop out
// or move, ghost hits appear, a few melody notes take another note of the same pattern, a
// slice swaps with another slice the track already plays, velocities breathe.

#include "gibgob/MelodicTrack.h"

namespace gibgob
{
namespace offspring
{

// how much changes: 1 = a touch, 2 = clear, 3 = wild
void make(Sequencer::strPattern* p, const TrackKind kinds[kTracks], uint32_t seed, int amount = 2);

} // namespace offspring
} // namespace gibgob

#endif
