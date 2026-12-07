#ifndef GIBGOB_SAMPLEEDITVIEW_H_
#define GIBGOB_SAMPLEEDITVIEW_H_

// GibGob OS sample overview: a sample track's sound on the synth editor's screen (SynthEditControl),
// button 2 on a sample track. The stock Sample Playback and instrument parameter pages in one place.
// No hardware here: the module (fGibGobSample.cpp) fills a SampleInfo with every value's text and
// the pictures' numbers; gibgob-tests/screen_test.cpp draws every page from a made-up one.
//
// The pages (top buttons): Main (the play modes | track type, volume, pan, sends), Play (the sample
// with its points, tune; the mode's own: slices, stretch, grains), Filter (off, low, high, band
// pass, comb), Amp (the amp envelope), LFO (on a target), Env (an envelope on a target), FX (sends,
// drive, bit depth), Sample (load, the sample editor, init, Go Ape).

#include "gibgob/SynthEditControl.h"
#include "gibgob/SynthLayout.h"

namespace gibgob
{
namespace sampleui
{

// the values (parameter ids on the pages)
enum Item : int16_t
{
    iStart = 0,
    iEnd,
    iLoop1,
    iLoop2,
    iTune,
    iFine,
    iGlide,
    iSlices,
    iPlayThru,
    iStretchSteps,
    iStretchType, // Style: Smooth / Werp / Jungle
    iWerpSeg,     // Werp: the segment (1/32, 1/16, 1/8)
    iWerpMode,    // Werp: Forward / Fwd loop / Reverse / Rev loop
    iGrain,
    iGranShape,
    iGranLoop,
    iGranPos,
    iFilterType,
    iCutoff,
    iReso,
    iAmpOn,
    iAttack,
    iDecay,
    iSustain,
    iRelease,
    iAmpAmount,
    iLfoTarget,
    iLfoOn,
    iLfoShape,
    iLfoRate,
    iLfoTrig, // Free / Hold (the value taken on each note and held)
    iLfoAmount,
    iEnvTarget,
    iEnvOn,
    iEnvAttack,
    iEnvDecay,
    iEnvSustain,
    iEnvRelease,
    iEnvAmount,
    iReverb,
    iDelay,
    iDrive,
    iBits,
    iVolume,
    iPan,
    // the Slice page (slice samples: in place of Env)
    iSliceSel,  // the selected slice
    iSlicePos,  // its point
    iSliceEdit, // + add a slice after it, - remove it
    iSliceEven, // even slices: how many (Middle: do it)
    iSliceAuto, // find them (Middle)
    iSliceBank, // the 8 Shift + top row previews
    // the FX page's autotune (the track's: gibgob/Autotune.h)
    iTuneAmount, // 0 = off
    iTuneKey,
    iTuneScale,
    iTuneSpeed, // "Retune": 0 = at once (robot) .. glide
    kItemCount
};

// the play modes on the Main page, in list order
constexpr int kModeCount = 6; // (granular is GORILLAGRAIN's now: a granular sample keeps its settings)
extern const char* const kModeNames[kModeCount];
extern const uint8_t kModeValues[kModeCount]; // their instrumentPlayMode values

// a mode's own values (Play page): which ones
enum ModeGroup : uint8_t
{
    kModePlain = 0, // one shot
    kModeLoop,      // loops: the loop points
    kModeSlice,
    kModeStretch,
    kModeGranular,
};

// the pages for a mode (the Play page differs)
// stretchType: a Stretch sample's way (StretchAlgo): its Play page differs
void buildModel(synthui::SynthModel& m, int modeGroup, int stretchType = 0);

struct Info
{
    int track = 0;
    int modeGroup = kModePlain;
    int modeIndex = 0; // the play mode in kModeNames (-1: none of them, e.g. an older granular sample)
    const char* sampleName = "";
    const char* kindName = ""; // "Drum", "Stretch" ...
    uint32_t tint = 0xB85548;  // the track type's colour (its row on the main sequencer): the look's colour
    // every value: label, text, bar (the module's own wording)
    SynthCellText item[kItemCount];
    // Main page: the track type; Sample page: load, the sample editor, revert, init, Go Ape, its amount
    SynthCellText trackType, load, editor, revert, init, goApe, apeAmount;
    char tuneHearing[24] = ""; // what the autotune hears now and its note ("A4+12>A4")
    // the pictures
    float amp[4] = { 0, 0, 1, 0 }; // attack, decay, release lengths 0..1, sustain level
    float env[4] = { 0, 0, 1, 0 };
    float cutoff = 1, reso = 0;
    int filterType = 0; // 0 low, 1 high, 2 band, 3 comb
    bool filterOn = false;
    float lfoShape = 1, lfoCycles = 2;
    bool hasSample = false;
    uint8_t peaks[SynthGrainView::kBins] = { 0 };
    float marks[SynthGrainView::kMaxHeads] = { 0 }; // start, end (loop points)
    int markCount = 0;
    // a slice sample: the slices on the picture, Shift + top row previews them
    uint8_t sliceCount = 0;
    uint16_t slices[SynthGrainView::kMaxSlices] = { 0 };
    int sliceSel = -1;
    int sliceBank = 0;
    bool slicePreview = false; // Shift: the top row plays slices (tabs: their numbers)
    bool shift = false;
    bool comparing = false;
    const char* message = "";
    char (*tabNames)[10] = nullptr; // where the tab names are kept (8)
    SynthListSource* lists = nullptr; // the LFO page's list box (nullptr: amounts only)
};

void fillView(SynthView& v, const synthui::SynthModel& m, int page, int view, int cursor, const Info& info);

extern const char* const kTools[8];

} // namespace sampleui
} // namespace gibgob

#endif
