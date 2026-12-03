#ifndef GIBGOB_IMPRO_H_
#define GIBGOB_IMPRO_H_

// GibGob OS Impro (the riff machine): a random but musical line over the chords in a piano roll.
// The chords are read beat by beat and the key from all of them; the line comes in phrases of two
// bars built from a motif that comes back varied (A A' B A''). Strong beats land on chord tones,
// the notes between move by scale steps (and, in a lick, approach the next chord tone by a half
// step); each phrase breathes at its end and lands on the root or the third.
// No hardware here: notes in, notes out (MelodicTrack.h's Note).

#include "gibgob/MelodicTrack.h"

#include <stdint.h>

namespace gibgob
{
namespace impro
{

enum Style : uint8_t
{
    kRiff = 0,     // short, repeated, the pentatonic: a hook
    kLick,         // busy 16ths, half-step approaches: a solo
    kMelody,       // few long notes, chord tones: a topline
    kCallResponse, // a phrase, then its answer lower down
    kStyleCount
};
extern const char* const kStyleNames[kStyleCount];

struct Options
{
    uint8_t style = kMelody;
    uint8_t density = 5; // 1..10
    uint8_t range = 2;   // octaves the line moves in, 1..3
    int8_t octave = 0;   // -2..+2: lower or higher than just above the chords
};

// the line over `harmony` (the chords: any notes) for a track of `steps` steps.
// out: up to maxOut notes, in time order; returns how many. Each seed gives another take.
int improvise(const Note* harmony, int harmonyCount, int steps, const Options& o, uint32_t seed, Note* out,
              int maxOut);

// the key the chords are in: the 7 pitch classes of the best-fitting major scale (or its modes)
// as a 12-bit mask; 0 when there is nothing to go by
uint16_t keyOf(const Note* harmony, int harmonyCount);

} // namespace impro
} // namespace gibgob

#endif
