#ifndef AUDIO_PROFILE_H_
#define AUDIO_PROFILE_H_

// GibGob OS: where the audio time goes. While it is switched on (the help window of the main
// sequencer is open), every audio block is split into parts: the time of each node of the audio
// graph goes to the part its object belongs to (the parts are memory ranges given at start-up),
// and the sequencer is timed by the audio callback itself.
//
// The figures are percent of one audio block (128 samples, 2.9 ms): the average over the last
// moment, and the parts of the heaviest single block in it (a crackle is one block too late).

#include <stddef.h>
#include <stdint.h>

namespace audioprof
{

enum Part : uint8_t
{
    kSequencer, // MIDI, the sequencer, the per-voice control updates
    kSamples,   // the sample voices (and their autotune)
    kSynths,    // the synth parts (the .psyn plugins, their FX included)
    kGibGob,    // BONOBONGO, CHIMP OUT, the master FX
    kEffects,   // the project reverb and delay
    kOther,     // mixers, limiter, output, recorders
    kPartCount
};

// the GibGob node in detail
enum Sub : uint8_t
{
    kSubPerc,
    kSubChimp,
    kSubMaster,
    kSubCount
};

struct Snapshot
{
    bool valid;
    uint8_t avgTotal, peakTotal;   // percent of a block
    uint8_t avg[kPartCount];       // average per part
    uint8_t peak[kPartCount];      // the parts of the heaviest block
    uint8_t subAvg[kSubCount];     // the GibGob node split
    uint16_t late;                 // blocks over 100 % since the last read
    uint16_t shed;                 // blocks the synths were held back to keep up
};

// start-up: the cycle counter (cycles per microsecond) and the memory of each part
void init(uint32_t cyclesPerUs);
void addRange(const void* begin, size_t bytes, Part p);

// the UI: switch the measuring on/off, read (and restart) the figures
void enable(bool on);
bool enabled();
void read(Snapshot& out);
// the figures the screen shows: refresh() takes the latest (and restarts the window)
void refresh();
const Snapshot& shown();

// the audio interrupt (cheap no-ops while off)
uint32_t now();
void blockStart();
void sequencerDone(); // after MIDI + the sequencer + the control updates
Part partOf(const void* node);
void addCycles(Part p, uint32_t cycles);
void addSub(Sub s, uint32_t cycles);
void blockEnd(uint32_t blockCycles);
void countShed(int part = -1);

// Normal playback immediately before opening Help, without per-node timing.
struct History
{
    uint16_t blocks, late, skipped[3];
    uint8_t peak;
};
History liveHistory();
const History& beforeHelp();

// the start of this audio block in cycles (for budgets relative to the whole block), and the
// length of a block in cycles; 0 when not known
uint32_t blockStartCycles();
uint32_t blockCycles();

} // namespace audioprof

#endif
