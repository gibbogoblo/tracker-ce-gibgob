#ifndef GIBGOB_SONG_H_
#define GIBGOB_SONG_H_

// GibGob OS song mode: the song as clips, each a pattern played a number of times, played in order
// (on the song screen: left to right, top to bottom). The stock sequencer plays the song from its
// playlist (one pattern number per pass, 0 = the end), so the clips are written into it: a clip of
// pattern 3 played twice is "3, 3". Where a clip starts is kept as well (a bit per playlist place, in
// MIDI instruments 2 .. 6's spare bytes), so two clips of the same pattern stay two clips.
// No hardware here (gibgob-tests/engine_test.cpp).

#include <stdint.h>

namespace gibgob
{
namespace song
{

constexpr int kMaxClips = 64;     // 8 pages of 8 on the screen
constexpr int kMaxRepeats = 16;
constexpr int kPlaylistSize = 255; // SONG_MAX
constexpr int kBoundBytes = 32;    // a bit per playlist place

struct Clip
{
    uint8_t pattern; // 1 .. 255
    uint8_t repeats; // 1 .. kMaxRepeats
};

// the clips in a playlist; bounds: where clips start (nullptr: an older project, every run of the
// same pattern is one clip). A new project's playlist ("1", then the end) is no clips.
int decode(const uint8_t* playlist, const uint8_t* bounds, Clip* out, int maxOut);
// the playlist (and where each clip starts) for the clips; false if they don't fit (254 passes)
bool encode(const Clip* clips, int n, uint8_t* playlist, uint8_t* bounds);
// which clip, and which time through it, a playlist place is (-1: none)
int clipAt(const Clip* clips, int n, int playlistPos, int* repeat);
// the playlist place where a clip starts
int clipStart(const Clip* clips, int n, int clip);

// the project's song (mtProject)
int clips(Clip* out, int maxOut);
bool setClips(const Clip* clips, int n);

// ---- clip launch (Shift + button 1): 8 clips, one under each top button ----
// A clip there is a pattern; pressing its button while playing switches to it on the next step.
// Kept in MIDI instruments 8 and 9's spare bytes.
constexpr int kLaunchClips = 8;
struct Launch
{
    uint8_t pattern[kLaunchClips]; // 0 = empty
    bool restart;                  // a switch starts the clip from its beginning (else it goes on)
};
// the project's (a project without them: patterns 1 .. 8, restart)
Launch launch();
void setLaunch(const Launch& l);

} // namespace song
} // namespace gibgob

#endif
