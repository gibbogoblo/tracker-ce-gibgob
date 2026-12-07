#ifndef GIBGOB_AUTOTUNE_H_
#define GIBGOB_AUTOTUNE_H_

// GibGob OS autotune on the device: per-track settings and one tuner per sample voice
// (AutotuneFx.h does the sound). It sits right after the sample player, so it works on every
// sample track type: one shot, loops, Slice and Stretch.
//
// Settings live in spare bytes the project file already reserves (MIDI instrument slots
// 8..15, one per track): no new files, older projects open with autotune off.

#include "gibgob/AutotuneFx.h"

namespace gibgob
{
namespace autotune
{

// the tuners' memory (once, at start)
void init();

Settings trackSettings(int track);
void setTrackSettings(int track, const Settings& s); // (the caller marks the project changed)

// audio interrupt: one block of a sample voice, in place (r may be nullptr). input: false when the
// player sent nothing and this is silence fed in to let the tuner's delay ring out
void processVoice(int voice, int16_t* l, int16_t* r, int n, bool input);
// whether the track playing on the voice has its autotune on
bool voiceWants(int voice);
// whether the voice's tuner still holds sound after its input stopped (feed it silence)
bool voiceRinging(int voice);

// what the track's tuner hears now and the note it goes to, e.g. "A4+12>A4" (12 cents sharp) ("" when quiet or off)
void hearing(int track, char* out, int size);

} // namespace autotune
} // namespace gibgob

#endif
