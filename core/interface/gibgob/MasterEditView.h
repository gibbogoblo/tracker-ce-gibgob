#ifndef GIBGOB_MASTEREDITVIEW_H_
#define GIBGOB_MASTEREDITVIEW_H_

// GibGob OS master screen: the whole master on the synth editor's screen (SynthEditControl),
// laid out like the synth and sample pages. The top buttons are its 8 pages, in the order the
// sound goes through them:
//
//   1 MASTER  the output: volume, saturation | the limiter | bass boost, stereo width
//   2 COLOUR  the two colour slots (Cassette, Vinyl, Lo-fi, Width)
//   3 GLUE    the glue compressor | the duck (it acts last, after the glue)
//   4 EQ      the 5 bands
//   5 SPACE   reverb + its volume | delay + its volume
//   6 MIXER   the 8 track volumes
//   7 LEVELS  dry mix | the line input: volume, its sends | the synths' gains
//   8 SCENE   song FX or this pattern's own: edit which, copy, back to the song's, init
//
// No hardware here: the module (fGibGobMaster.cpp) fills an Info with every value's text;
// gibgob-tests/screen_test.cpp draws every page from a made-up one.

#include "gibgob/SynthEditControl.h"
#include "gibgob/SynthLayout.h"

namespace gibgob
{
namespace masterui
{

enum Item : int16_t
{
    // 1 MASTER
    mVolume = 0,
    mSaturation,
    mLimThreshold,
    mLimAttack,
    mLimRelease,
    mLimKey,
    mBass,
    mStereo,
    // 2 COLOUR
    mC1Type,
    mC1P0,
    mC1P1,
    mC1P2,
    mC1P3,
    mC2Type,
    mC2P0,
    mC2P1,
    mC2P2,
    mC2P3,
    // 3 GLUE
    mGlue,
    mGlueStyle,
    mDuckOn,
    mDuckTrack,
    mDuckDepth,
    mDuckRelease,
    mDuckShape,
    mDuckNoise,
    // 4 EQ
    mEq0,
    mEq1,
    mEq2,
    mEq3,
    mEq4,
    // 5 SPACE
    mRevSize,
    mRevDamp,
    mRevPredelay,
    mRevDiffusion,
    mRevVolume,
    mDlyPingPong,
    mDlySync,
    mDlyTime,
    mDlyFeedback,
    mDlyFilter,
    mDlyVolume,
    mInRevSend,
    mInDlySend,
    // 6 MIXER
    mTrack0,
    mTrack7 = mTrack0 + 7,
    // 7 LEVELS
    mDryMix,
    mLineIn,
    mSynth0,
    mSynth2 = mSynth0 + 2,
    // 8 SCENE
    mScope,
    mCopyToPattern,
    mBackToSong,
    mInitFx,
    kItemCount
};

constexpr int kSynthGains = 3;

inline bool isAction(int id)
{
    return id == mCopyToPattern || id == mBackToSong || id == mInitFx;
}

struct Info
{
    SynthCellText item[kItemCount];
    const char* scopeText = "SONG FX"; // the header: whose colour / glue / duck the pages show
    float reverbAmount = 0.5f;          // the reverb picture's length (0..1)
    float delayAmount = 0.3f;           // the delay picture's feedback (0..1)
    bool shift = false;
    const char* message = "";
    char (*tabNames)[10] = nullptr; // where the tab names are kept (8)
};

// the model: names, groups (the colour slots' rows are named by their effect's own names)
void buildModel(synthui::SynthModel& m, const char* const colourNames[2][4]);
void fillView(SynthView& v, const synthui::SynthModel& m, int page, int view, int cursor, const Info& info);

extern const char* const kTools[8];
extern const char* const kTabs[8];

} // namespace masterui
} // namespace gibgob

#endif
