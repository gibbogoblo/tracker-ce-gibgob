// GibGob OS - sample overview: a sample track's sound on the synth editor's screen (gibgobSample.h;
// shortcuts: gibgobHelp.h kHelpSample, Shift + Menu).

#include "gibgob/gibgobSample.h"

#include "VoiceStreamManager.h"
#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/songTimer.h"
#include "display.h"
#include "elapsedMillis.h"
#include "fileManager.h"
#include "gibgob/SampleEditView.h"
#include "gibgob/Autotune.h"
#include "gibgob/SynthEditControl.h"
#include "gibgob/SynthLayout.h"
#include "gibgob/TrackKind.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobLibrary.h"
#include "gibgob/gibgobPages.h"
#include "gibgob/gibgobPerc.h"
#include "gibgob/gibgobUi.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "mtSliceManager.h"
#include "mtStructs.h"
#include "ptfx_manager.h"
#include "sampleEditor/sampleEditor.h"
#include "stretch_core.h"

#include "gibgob/perc/PercDevice.h"

#include <math.h>
#include <stdarg.h>
#include <new>
#include <stdio.h>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif

// the fast memory is full: the module object goes into the on-chip RAM, its screen state outside
__BSS(SRAM_OC) cGibGobSample gibgobSample;
static cGibGobSample* GM = &gibgobSample;

using namespace gibgob;
using namespace gibgob::synthui;
using namespace gibgob::sampleui;

static void functPlay(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functShift(uint8_t state);
static void functMiddle(uint8_t state);
static void functDelete(uint8_t state);
static void functTopRow(uint8_t button, uint8_t state);
static void functColour(uint8_t button, uint8_t state);
static void functEncoder(int16_t value);
static void functPattern(uint8_t state);
static void functParams(uint8_t state);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);
static void functPads(uint8_t pad, uint8_t state, int16_t velo);

namespace
{
// the values Revert and Compare bring back (not the sample, its play mode or slices)
struct Sound
{
    uint16_t startPoint, loopPoint1, loopPoint2, endPoint;
    uint32_t stretchSteps;
    envelopeGenerator::strEnv envelope[envMax];
    strInstrument::strEnvBasedLfo lfo[envMax];
    float cutOff, resonance;
    uint8_t filterType, filterEnable;
    int8_t tune, fineTune;
    uint8_t volume;
    uint16_t glide;
    int16_t panning;
    uint8_t delaySend, reverbSend, overdrive, bitDepth, slicePlayThru;
    strInstrument::strGranular granular;
};

struct State
{
    SynthModel model;
    SynthView view;
    Info info;
    Sound opened; // as it was when the overview opened (Compare, Revert)
    Sound edited; // the edited one while comparing
    bool comparing;
    int modelGroup; // the mode group the pages were made for
    int modelStretch; // (and a Stretch sample's style)
    int peaksFor;   // the instrument (and length) the sample's picture was made for
    uint32_t peaksLength;
};
__NOINIT(EXTERNAL_RAM) alignas(8) uint8_t s_stateMemory[sizeof(State)];

__BSS(SRAM_OC) int s_view[kPageCount];
__BSS(SRAM_OC) int s_cursor[kPageCount];
__BSS(SRAM_OC) int s_quickBack[kPageCount];
__BSS(SRAM_OC) int s_lfoTarget; // index in the LFO page's target list
__BSS(SRAM_OC) int s_envTarget; // index in the Env page's target list
__BSS(SRAM_OC) int s_apeAmount;
__BSS(SRAM_OC) int s_editorEffect; // the Sample page's sample editor row: the effect it opens on
__BSS(SRAM_OC) elapsedMillis s_messageAge;
__BSS(SRAM_OC) elapsedMillis s_tuneAge; // the FX page: what the autotune hears, now and then
__BSS(SRAM_OC) uint32_t s_auditionOffAt;
__BSS(SRAM_OC) elapsedMillis s_clock;
__BSS(SRAM_OC) char s_message[64];
__BSS(SRAM_OC) char s_tabNames[8][10];
__BSS(SRAM_OC) char s_kind[12];
__BSS(SRAM_OC) char s_sampleName[32];
__BSS(SRAM_OC) uint32_t s_rand;
__BSS(SRAM_OC) int s_sliceBank;   // the 8 slices Shift + top row previews (bank * 8 ..)
__BSS(SRAM_OC) int s_evenSlices;  // the Slice page's Even row (0: 16)
__BSS(SRAM_OC) bool s_autoSlicing; // auto slice running (found in the background)
__BSS(SRAM_OC) int s_previewHeld; // the top button previewing a slice (-1: none)
void audition(uint8_t pitch, uint8_t velocity);
bool loaded();
int evenSlices()
{
    return s_evenSlices >= 2 ? s_evenSlices : 16;
}
// after the slices change: a streamed sample's slice cache follows
void slicesChanged();
__BSS(SRAM_OC) State* s;

const char* const kLfoShapes[lfoShapeCount] = { "Ramp down", "Saw", "Triangle", "Square", "Random" };
const char* const kRates[ENVELOPE_SPEED_OTHER_COUNT] = {
    "128 st", "96 st", "64 st", "48 st", "32 st", "24 st", "16 st", "12 st", "8 st",  "6 st",
    "4 st",   "3 st",  "2 st",  "3/2 st", "1 st", "3/4 st", "1/2 st", "3/8 st", "1/3 st", "1/4 st",
    "3/16",   "1/6",   "1/8",   "1/12",  "1/16", "1/24",  "1/32",  "1/48",  "1/64",
};
const char* const kWindows[granularTypeCount] = { "Square", "Triangle", "Gauss" };
const char* const kGrainLoops[granularLoopCount] = { "Forward", "Backward", "Ping-pong" };
const char* const kFilterNames[5] = { "Off", "Low pass", "High pass", "Band pass", "Comb" };
constexpr uint32_t kAllRefresh = (BIT_DEPTH_MASK << 1) - 1; // every refresh bit up to the bit depth

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

uint32_t nextRandom()
{
    s_rand ^= s_rand << 13;
    s_rand ^= s_rand >> 17;
    s_rand ^= s_rand << 5;
    return s_rand;
}
// -span .. span
int randomIn(int span)
{
    return span <= 0 ? 0 : (int)(nextRandom() % (uint32_t)(2 * span + 1)) - span;
}

uint8_t instr()
{
    return getSound(current(), GM->track);
}
bool loaded()
{
    const uint8_t i = instr();
    return isSampleInstrument(i) && mtProject.instrument[i].isActive == 1;
}
strInstrument& in()
{
    return mtProject.instrument[instr() < kSampleInstrumentsCount ? instr() : 0];
}

void changed(uint32_t refresh = 0)
{
    if (refresh)
        for (int i = 0; i < 8; i++)
            instrumentPlayer[i].setRefreshBit(refresh);
    newFileManager.setInstrumentStructChanged(instr());
    if (s->comparing)
        s->comparing = false; // a change while comparing: the compared sound is the one edited now
}

// ---- the sound Revert / Compare bring back ----
void readSound(const strInstrument& i, Sound& o)
{
    o.startPoint = i.startPoint;
    o.loopPoint1 = i.loopPoint1;
    o.loopPoint2 = i.loopPoint2;
    o.endPoint = i.endPoint;
    o.stretchSteps = i.wavetableCurrentWindow;
    memcpy(o.envelope, i.envelope, sizeof(o.envelope));
    memcpy(o.lfo, i.lfo, sizeof(o.lfo));
    o.cutOff = i.cutOff;
    o.resonance = i.resonance;
    o.filterType = i.filterType;
    o.filterEnable = i.filterEnable;
    o.tune = i.tune;
    o.fineTune = i.fineTune;
    o.volume = i.volume;
    o.glide = i.glide;
    o.panning = i.panning;
    o.delaySend = i.delaySend;
    o.reverbSend = i.reverbSend;
    o.overdrive = i.overdrive;
    o.bitDepth = i.bitDepth;
    o.slicePlayThru = i.slicePlayThru;
    o.granular = i.granular;
}
void writeSound(strInstrument& i, const Sound& o)
{
    i.startPoint = o.startPoint;
    i.loopPoint1 = o.loopPoint1;
    i.loopPoint2 = o.loopPoint2;
    i.endPoint = o.endPoint;
    if (i.playMode == playModeStretch)
        i.wavetableCurrentWindow = o.stretchSteps;
    memcpy(i.envelope, o.envelope, sizeof(o.envelope));
    memcpy(i.lfo, o.lfo, sizeof(o.lfo));
    i.cutOff = o.cutOff;
    i.resonance = o.resonance;
    i.filterType = o.filterType;
    i.filterEnable = o.filterEnable;
    i.tune = o.tune;
    i.fineTune = o.fineTune;
    i.volume = o.volume;
    i.glide = o.glide;
    i.panning = o.panning;
    i.delaySend = o.delaySend;
    i.reverbSend = o.reverbSend;
    i.overdrive = o.overdrive;
    i.bitDepth = o.bitDepth;
    i.slicePlayThru = o.slicePlayThru;
    i.granular = o.granular;
    for (int k = 0; k < 8; k++)
        instrumentPlayer[k].setRefreshBit(kAllRefresh);
    newFileManager.setInstrumentStructChanged(instr());
}

// ---- the play mode ----
int modeIndex(uint8_t playMode)
{
    if (playMode == playModeSlice)
        return 4; // (the stock per-slice mode shows as Slice)
    for (int k = 0; k < kModeCount; k++)
        if (kModeValues[k] == playMode)
            return k;
    return playMode == playModeSingleShot ? 0 : -1; // (granular, wavetable: no row lit)
}
// a Stretch sample's style (Smooth / Werp / Jungle)
int stretchType(const strInstrument& i)
{
    return i.granular.type < kStretchAlgoCount ? i.granular.type : kStretchSmooth;
}
const char* const kStretchTypes[kStretchAlgoCount] = { "Smooth", "Werp", "Jungle" };
// Werp's segment, as stored (0 = 1/16, 1 = 1/8, 2 = 1/32) and in the order shown (short to long)
const char* const kWerpSegs[3] = { "1/16", "1/8", "1/32" };
const int kWerpSegOrder[3] = { 2, 0, 1 };
const char* const kWerpModes[kSegModeCount] = { "Forward", "Fwd loop", "Reverse", "Rev loop" };

int modeGroup(uint8_t playMode)
{
    switch (playMode)
    {
        case playModeLoopForward:
        case playModeLoopBackward:
        case playModePingpong: return kModeLoop;
        case playModeSlice:
        case playModeBeatSlice: return kModeSlice;
        case playModeStretch: return kModeStretch;
        case playModeGranular: return kModeGranular;
        default: return kModePlain;
    }
}

// ---- the LFO and envelope targets (automation destinations) ----
int lfoTargets(uint8_t* out)
{
    int n = 0;
    out[n++] = autoDestVolume;
    out[n++] = autoDestPanning;
    out[n++] = autoDestCutoff;
    out[n++] = autoDestFinetune;
    if (in().playMode == playModeGranular)
        out[n++] = autoDestGranPos;
    return n;
}
int envTargets(uint8_t* out)
{
    int n = 0;
    out[n++] = autoDestPanning;
    out[n++] = autoDestCutoff;
    out[n++] = autoDestFinetune;
    if (in().playMode == playModeGranular)
    {
        out[n++] = autoDestGranPos;
        out[n++] = autoDestGranLen;
    }
    return n;
}
const char* targetName(int dest)
{
    switch (dest)
    {
        case autoDestVolume: return "Volume";
        case autoDestPanning: return "Pan";
        case autoDestCutoff: return "Cutoff";
        case autoDestFinetune: return "Fine tune";
        case autoDestGranPos: return "Grain pos";
        case autoDestGranLen: return "Grain len";
        default: return "?";
    }
}
int lfoDest()
{
    uint8_t t[8];
    const int n = lfoTargets(t);
    return t[clampi(s_lfoTarget, 0, n - 1)];
}
int envDest()
{
    uint8_t t[8];
    const int n = envTargets(t);
    return t[clampi(s_envTarget, 0, n - 1)];
}
uint32_t lfoMask(int slot)
{
    switch (slot)
    {
        case envAmp: return LFO_AMP_SEND_MASK;
        case envCutoff: return LFO_FILTER_SEND_MASK;
        case envWtPos: return LFO_WT_POS_SEND_MASK;
        case envGranPos: return LFO_GRAN_POS_SEND_MASK;
        case envPan: return LFO_PANNING_SEND_MASK;
        case envFinetune: return LFO_FINETUNE_SEND_MASK;
        default: return 0;
    }
}
// is the target's slot an envelope (loop 0) / an LFO (loop 1)
bool envOn(int dest)
{
    return in().isAutomationDestEnabled((uint8_t)dest) && in().envelope[automationDestToEnvSlot((uint8_t)dest)].loop == 0;
}
bool lfoOn(int dest)
{
    return in().isAutomationDestEnabled((uint8_t)dest) && in().envelope[automationDestToEnvSlot((uint8_t)dest)].loop == 1;
}
void setSlot(int dest, bool on, uint8_t loop)
{
    const int slot = automationDestToEnvSlot((uint8_t)dest);
    strInstrument& i = in();
    if (on)
    {
        i.setAutomationDestEnabled((uint8_t)dest, true);
        i.envelope[slot].loop = loop;
        if (loop == 1)
        {
            if (i.lfo[slot].shape >= lfoShapeCount)
                i.lfo[slot].shape = lfoShapeDefault;
            const int maxSpd = slot == envAmp ? CONSTRAIN_SPEED_AMP_ENVELOPE : CONSTRAIN_SPEED_OTHER_ENVELOPE;
            if (i.lfo[slot].speed > maxSpd)
                i.lfo[slot].speed = 0;
        }
    }
    else if (i.isAutomationDestEnabled((uint8_t)dest) && i.envelope[slot].loop == loop)
        i.setAutomationDestEnabled((uint8_t)dest, false);
    changed(lfoMask(slot));
}

// the LFO page's list box: the target, on / off, the shape, the rate
struct SampleLists : SynthListSource
{
    int values(int id, int* out, int max) override
    {
        int n = 0;
        switch (id)
        {
            case iLfoTarget:
            {
                uint8_t t[8];
                const int c = lfoTargets(t);
                for (; n < c && n < max; n++)
                    out[n] = n;
                return n;
            }
            case iLfoOn: out[0] = 0; out[1] = 1; return 2;
            case iLfoTrig: out[0] = 0; out[1] = 1; return 2;
            case iLfoShape:
                for (; n < lfoShapeCount && n < max; n++)
                    out[n] = n;
                return n;
            case iLfoRate:
            {
                const int slot = automationDestToEnvSlot((uint8_t)lfoDest());
                const int top = slot == envAmp ? CONSTRAIN_SPEED_AMP_ENVELOPE : CONSTRAIN_SPEED_OTHER_ENVELOPE;
                for (; n <= top && n < max; n++)
                    out[n] = n;
                return n;
            }
            default: return 0;
        }
    }
    void name(int id, int value, char* out, int len) override;
    int current(int id) override;
};

// ---- texts ----
void setText(SynthCellText& t, const char* label, int fill, bool bipolar, const char* fmt, ...)
    __attribute__((format(printf, 5, 6)));
void setText(SynthCellText& t, const char* label, int fill, bool bipolar, const char* fmt, ...)
{
    memset(&t, 0, sizeof(t));
    snprintf(t.label, sizeof(t.label), "%s", label);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t.value, sizeof(t.value), fmt, ap);
    va_end(ap);
    t.fill = (int8_t)(fill < 0 ? -1 : clampi(fill, 0, 100));
    t.bipolar = bipolar;
}
int pointFill(uint16_t v)
{
    return (int)((uint32_t)v * 100u / MAX_16BIT);
}
void timeText(char* out, int len, int ms)
{
    if (ms >= 1000)
        snprintf(out, (size_t)len, "%d.%02d s", ms / 1000, (ms % 1000) / 10);
    else
        snprintf(out, (size_t)len, "%d ms", ms);
}
// 0..1 for the envelope pictures (long times squeezed)
float timePos(int ms, int max)
{
    return sqrtf(clampf((float)ms / (float)max, 0, 1));
}

void envTexts(Info& info, const envelopeGenerator::strEnv& e, int first, bool on, const char* onText)
{
    char t[16];
    timeText(t, sizeof(t), e.attack);
    setText(info.item[first], "Attack", (int)(timePos(e.attack, ATTACK_MAX) * 100), false, "%s", t);
    timeText(t, sizeof(t), e.decay);
    setText(info.item[first + 1], "Decay", (int)(timePos(e.decay, DECAY_MAX) * 100), false, "%s", t);
    setText(info.item[first + 2], "Sustain", (int)(e.sustain * 100), false, "%d%%", (int)(e.sustain * 100 + 0.5f));
    timeText(t, sizeof(t), e.release);
    setText(info.item[first + 3], "Release", (int)(timePos(e.release, RELEASE_MAX) * 100), false, "%s", t);
    (void)on;
    (void)onText;
}

void sampleName(char* out, int len)
{
    const strInstrument& i = in();
    int n = 0;
    while (n < len - 1 && n < 31 && i.sample.file_name[n] && i.sample.file_name[n] != '.')
    {
        out[n] = i.sample.file_name[n];
        n++;
    }
    out[n] = 0;
}

// the sample's shape: the loudest point of each of 80 stretches
void makePeaks(Info& info)
{
    memset(info.peaks, 0, sizeof(info.peaks));
    const uint8_t idx = instr();
    if (!loaded() || idx >= kSampleInstrumentsCount)
        return;
    const strInstrument& i = mtProject.instrument[idx];
    const strSampleMemory& mem = mtProject.sampleMemory[idx];
    const int bins = SynthGrainView::kBins;
    if (mem.isStreamed)
    {
        if (!mem.hasWaveformPeaks)
            return;
        const WaveformPeakPoint* pk = voiceStreamManager.getInstrumentWaveformPeaks(idx, 0);
        if (pk == nullptr)
            return;
        for (int b = 0; b < bins; b++)
        {
            int m = 0;
            for (uint32_t k = (uint32_t)b * kWaveformPeakPoints / bins; k < (uint32_t)(b + 1) * kWaveformPeakPoints / bins; k++)
            {
                const int a = pk[k].maxVal > -pk[k].minVal ? pk[k].maxVal : -pk[k].minVal;
                m = a > m ? a : m;
            }
            info.peaks[b] = (uint8_t)clampi(m >> 7, 0, 255);
        }
        return;
    }
    const int16_t* d = mem.address[0] != nullptr ? mem.address[0] : i.sample.address;
    const uint32_t len = i.sample.length;
    if (d == nullptr || len == 0)
        return;
    for (int b = 0; b < bins; b++)
    {
        const uint32_t from = (uint64_t)len * b / bins, to = (uint64_t)len * (b + 1) / bins;
        const uint32_t step = (to - from) / 64 + 1; // (64 looks a stretch: enough for its shape)
        int m = 0;
        for (uint32_t k = from; k < to; k += step)
        {
            const int a = d[k] < 0 ? -d[k] : d[k];
            m = a > m ? a : m;
        }
        info.peaks[b] = (uint8_t)clampi(m >> 7, 0, 255);
    }
}

void SampleLists::name(int id, int value, char* out, int len)
{
    switch (id)
    {
        case iLfoTarget:
        {
            uint8_t t[8];
            const int c = lfoTargets(t);
            snprintf(out, (size_t)len, "%s", targetName(t[clampi(value, 0, c - 1)]));
            break;
        }
        case iLfoOn: snprintf(out, (size_t)len, "%s", value ? "On" : "Off"); break;
        case iLfoTrig: snprintf(out, (size_t)len, "%s", value ? "Hold" : "Free"); break;
        case iLfoShape: snprintf(out, (size_t)len, "%s", kLfoShapes[clampi(value, 0, lfoShapeCount - 1)]); break;
        case iLfoRate:
        {
            const int slot = automationDestToEnvSlot((uint8_t)lfoDest());
            const int offset = slot == envAmp ? ENVELOPE_SPEED_CONSTRAIN_OFFSET : 0;
            snprintf(out, (size_t)len, "%s", kRates[clampi(value + offset, 0, ENVELOPE_SPEED_OTHER_COUNT - 1)]);
            break;
        }
        default: snprintf(out, (size_t)len, "-"); break;
    }
}

int SampleLists::current(int id)
{
    const int slot = automationDestToEnvSlot((uint8_t)lfoDest());
    switch (id)
    {
        case iLfoTarget:
        {
            uint8_t t[8];
            return clampi(s_lfoTarget, 0, lfoTargets(t) - 1);
        }
        case iLfoOn: return lfoOn(lfoDest()) ? 1 : 0;
        case iLfoShape: return in().lfo[slot].shape;
        case iLfoRate: return in().lfo[slot].speed;
        case iLfoTrig: return in().lfo[slot].hold() ? 1 : 0;
        default: return 0;
    }
}

SampleLists s_lists;

// every value's text, and the pictures' numbers
void fillInfo()
{
    Info& info = s->info;
    const strInstrument& i = in();
    const Sequencer::strPattern* p = current();
    const TrackKind kind = trackKind(p, GM->track);
    snprintf(s_kind, sizeof(s_kind), "%s", kTrackKindNames[(int)kind]);
    sampleName(s_sampleName, sizeof(s_sampleName));
    info.track = GM->track;
    info.hasSample = loaded();
    info.sampleName = s_sampleName;
    info.kindName = s_kind;
    switch (kind) // the colour of its row on the main sequencer
    {
        case TrackKind::Drum: info.tint = color::kDrum; break;
        case TrackKind::Slice: info.tint = color::kSlice; break;
        case TrackKind::Stretch: info.tint = color::kStretch; break;
        case TrackKind::Bongo: info.tint = color::kBongo; break;
        default: info.tint = color::kMelodic; break;
    }
    info.modeIndex = modeIndex(i.playMode);
    info.modeGroup = modeGroup(i.playMode);
    if (info.hasSample && (s->peaksFor != instr() || s->peaksLength != i.sample.length))
    {
        makePeaks(info);
        s->peaksFor = instr();
        s->peaksLength = i.sample.length;
    }
    info.markCount = 0;
    info.marks[info.markCount++] = i.startPoint / (float)MAX_16BIT;
    info.marks[info.markCount++] = i.endPoint / (float)MAX_16BIT;
    if (info.modeGroup == kModeLoop)
    {
        info.marks[info.markCount++] = i.loopPoint1 / (float)MAX_16BIT;
        info.marks[info.markCount++] = i.loopPoint2 / (float)MAX_16BIT;
    }

    setText(info.trackType, "Track type", -1, false, "%s", s_kind);
    setText(info.item[iVolume], "Volume", i.volume, false, "%d", i.volume);
    {
        const int pan = i.panning - 50;
        if (pan == 0)
            setText(info.item[iPan], "Pan", 50, true, "C");
        else
            setText(info.item[iPan], "Pan", i.panning, true, "%c%d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
    }
    setText(info.item[iReverb], "Reverb", i.reverbSend, false, "%d", i.reverbSend);
    setText(info.item[iDelay], "Delay", i.delaySend, false, "%d", i.delaySend);
    setText(info.item[iDrive], "Drive", i.overdrive, false, "%d", i.overdrive);
    setText(info.item[iBits], "Bit depth", (i.bitDepth - BIT_DEPTH_MIN) * 100 / (BIT_DEPTH_MAX - BIT_DEPTH_MIN), false,
            "%d bit", i.bitDepth);
    {
        // the track's autotune (right after the sample player: every play mode)
        const autotune::Settings at = autotune::trackSettings(GM->track);
        if (at.on())
            setText(info.item[iTuneAmount], "Autotune", at.amount, false, "%d%%", at.amount);
        else
            setText(info.item[iTuneAmount], "Autotune", 0, false, "Off");
        setText(info.item[iTuneKey], "Key", -1, false, "%s", at.scale == autotune::kChords ? "-" : autotune::kKeyNames[at.key % 12]);
        setText(info.item[iTuneScale], "Scale", -1, false, "%s", autotune::kScaleNames[at.scale % autotune::kScaleCount]);
        if (at.speed == 0)
            setText(info.item[iTuneSpeed], "Retune", 0, false, "Robot");
        else
            setText(info.item[iTuneSpeed], "Retune", at.speed, false, "%d ms", at.speed * 4);
        autotune::hearing(GM->track, info.tuneHearing, sizeof(info.tuneHearing));
    }

    setText(info.item[iStart], "Start", pointFill(i.startPoint), false, "%.1f%%", i.startPoint * 100.0 / MAX_16BIT);
    setText(info.item[iEnd], "End", pointFill(i.endPoint), false, "%.1f%%", i.endPoint * 100.0 / MAX_16BIT);
    setText(info.item[iLoop1], "Loop start", pointFill(i.loopPoint1), false, "%.1f%%", i.loopPoint1 * 100.0 / MAX_16BIT);
    setText(info.item[iLoop2], "Loop end", pointFill(i.loopPoint2), false, "%.1f%%", i.loopPoint2 * 100.0 / MAX_16BIT);
    setText(info.item[iTune], "Tune", (i.tune + 24) * 100 / 48, true, "%+d st", i.tune);
    setText(info.item[iFine], "Fine tune", (i.fineTune + 100) / 2, true, "%+d", i.fineTune);
    {
        char t[16];
        timeText(t, sizeof(t), i.glide);
        setText(info.item[iGlide], "Glide", (int)(timePos(i.glide, GLIDE_MAX) * 100), false, "%s", t);
    }
    setText(info.item[iSlices], "Slices", i.sliceNumber * 100 / MAX_SLICE_NUMBER, false, "%d", i.sliceNumber);
    setText(info.item[iPlayThru], "At next slice", -1, false, "%s", i.slicePlayThru ? "Play on" : "Stop");
    {
        // the Slice page
        const int n = i.sliceNumber;
        const int sel = n > 0 ? clampi(i.selectedSlice, 0, n - 1) : -1;
        setText(info.item[iSliceSel], "Slice", n > 0 ? (sel + 1) * 100 / n : 0, false, n > 0 ? "%d / %d" : "none",
                sel + 1, n);
        if (sel >= 0)
            setText(info.item[iSlicePos], "Position", pointFill(i.slices[sel]), false, "%.2f%%",
                    i.slices[sel] * 100.0 / MAX_16BIT);
        else
            setText(info.item[iSlicePos], "Position", 0, false, "-");
        setText(info.item[iSliceEdit], "Add / remove", -1, false, "+ add  - remove");
        setText(info.item[iSliceEven], "Even slices", -1, false, "%d  (Middle)", evenSlices());
        if (s_autoSlicing)
            setText(info.item[iSliceAuto], "Auto slice", -1, false, "finding %d%%", sliceManager.getAutoSliceProgress());
        else
            setText(info.item[iSliceAuto], "Auto slice", -1, false, "Middle: find");
        const int banks = n > 0 ? (n + 7) / 8 : 1;
        s_sliceBank = clampi(s_sliceBank, 0, banks - 1);
        const int last = s_sliceBank * 8 + 8 < n ? s_sliceBank * 8 + 8 : n;
        setText(info.item[iSliceBank], "Shift previews", -1, false, "%d-%d", s_sliceBank * 8 + 1, last);
        info.sliceCount = (uint8_t)clampi(n, 0, (int)MAX_SLICE_NUMBER);
        for (int k = 0; k < info.sliceCount; k++)
            info.slices[k] = i.slices[k];
        info.sliceSel = sel;
        info.sliceBank = s_sliceBank;
    }
    {
        const int steps = stretchSteps(instr());
        setText(info.item[iStretchSteps], "Length", -1, false, "%d steps", steps > 0 ? steps : guessStretchSteps(instr()));
    }
    if (i.playMode == playModeStretch)
    {
        const int ms = clampi(i.granular.grainLength, 10, 200);
        // Jungle: the cycle the sampler repeats (or skips)
        setText(info.item[iGrain], stretchType(i) == kStretchJungle ? "Cycle" : "Grain", (ms - 10) * 100 / 190, false,
                "%d ms", ms);
    }
    else
    {
        const int len = i.granular.grainLength;
        setText(info.item[iGrain], "Grain", (int)(timePos(len, MAX_GRANULAR_LENGTH) * 100), false, "%d.%d ms",
                len * 10 / 441 / 10, len * 10 / 441 % 10);
    }
    setText(info.item[iStretchType], "Style", -1, false, "%s", kStretchTypes[stretchType(i)]);
    setText(info.item[iWerpSeg], "Segment", -1, false, "%s", kWerpSegs[werpSegSize(i.granular.shape)]);
    setText(info.item[iWerpMode], "Seg mode", -1, false, "%s", kWerpModes[werpSegMode(i.granular.shape)]);
    setText(info.item[iGranShape], "Window", -1, false, "%s", kWindows[clampi(i.granular.shape, 0, granularTypeCount - 1)]);
    setText(info.item[iGranLoop], "Grain loop", -1, false, "%s", kGrainLoops[clampi(i.granular.type, 0, granularLoopCount - 1)]);
    setText(info.item[iGranPos], "Position", pointFill(i.granular.currentPosition), false, "%.1f%%",
            i.granular.currentPosition * 100.0 / MAX_16BIT);

    // the filter
    const int ftype = !i.filterEnable ? 0 : (i.filterType == combFilter ? 4 : clampi(i.filterType, 0, 2) + 1);
    setText(info.item[iFilterType], "Type", -1, false, "%s", kFilterNames[ftype]);
    if (ftype == 4)
        setText(info.item[iCutoff], "Cutoff (pitch)", (int)(i.cutOff * 100), false, "%d Hz",
                (int)(40.0f * powf(2.0f, i.cutOff * 8.0f) + 0.5f));
    else
        setText(info.item[iCutoff], "Cutoff", (int)(i.cutOff * 100), false, "%d%%", (int)(i.cutOff * 100 + 0.5f));
    setText(info.item[iReso], ftype == 4 ? "Resonance (fdbk)" : "Resonance", (int)(i.resonance * 100 / RESONANCE_MAX), false,
            "%d%%", (int)(i.resonance * 100 / RESONANCE_MAX + 0.5f));
    info.filterOn = ftype != 0;
    info.filterType = ftype == 4 ? 3 : (ftype == 0 ? 0 : ftype - 1);
    info.cutoff = ftype == 0 ? 1.0f : i.cutOff;
    info.reso = clampf(i.resonance / RESONANCE_MAX, 0, 1);

    // the amp envelope
    {
        const envelopeGenerator::strEnv& e = i.envelope[envAmp];
        envTexts(info, e, iAttack, true, "");
        const bool lfo = lfoOn(autoDestVolume);
        setText(info.item[iAmpOn], "Envelope", -1, false, "%s",
                lfo ? "Off: an LFO" : (envOn(autoDestVolume) ? "On" : "Off"));
        setText(info.item[iAmpAmount], "Amount", (int)(e.amount * 100), false, "%d%%", (int)(e.amount * 100 + 0.5f));
        info.amp[0] = timePos(e.attack, ATTACK_MAX);
        info.amp[1] = timePos(e.decay, DECAY_MAX);
        info.amp[2] = e.sustain;
        info.amp[3] = timePos(e.release, RELEASE_MAX);
    }
    // the LFO on its target
    {
        const int dest = lfoDest();
        const int slot = automationDestToEnvSlot((uint8_t)dest);
        const auto& l = i.lfo[slot];
        setText(info.item[iLfoTarget], "Target", -1, false, "%s", targetName(dest));
        const bool env = envOn(dest);
        setText(info.item[iLfoOn], "LFO", -1, false, "%s", lfoOn(dest) ? "On" : (env ? "Off: an env" : "Off"));
        setText(info.item[iLfoShape], "Shape", -1, false, "%s", kLfoShapes[clampi(l.shape, 0, lfoShapeCount - 1)]);
        const int offset = slot == envAmp ? ENVELOPE_SPEED_CONSTRAIN_OFFSET : 0;
        const int rate = clampi(l.speed + offset, 0, ENVELOPE_SPEED_OTHER_COUNT - 1);
        setText(info.item[iLfoRate], "Rate", rate * 100 / (ENVELOPE_SPEED_OTHER_COUNT - 1), false, "%s", kRates[rate]);
        setText(info.item[iLfoTrig], "Trig", -1, false, "%s", l.hold() ? "Hold" : "Free");
        setText(info.item[iLfoAmount], "Amount", (int)(l.amount * 100), false, "%d%%", (int)(l.amount * 100 + 0.5f));
        static const float kShape[lfoShapeCount] = { 4, 2, 1, 3, 5 }; // ramp down, saw, triangle, square, S&H
        info.lfoShape = kShape[clampi(l.shape, 0, lfoShapeCount - 1)];
        info.lfoCycles = 1.0f + rate * 5.0f / (ENVELOPE_SPEED_OTHER_COUNT - 1);
    }
    // an envelope on its target
    {
        const int dest = envDest();
        const envelopeGenerator::strEnv& e = i.envelope[automationDestToEnvSlot((uint8_t)dest)];
        envTexts(info, e, iEnvAttack, true, "");
        setText(info.item[iEnvTarget], "Target", -1, false, "%s", targetName(dest));
        setText(info.item[iEnvOn], "Envelope", -1, false, "%s", envOn(dest) ? "On" : (lfoOn(dest) ? "Off: an LFO" : "Off"));
        setText(info.item[iEnvAmount], "Amount", (int)(e.amount * 100), false, "%d%%", (int)(e.amount * 100 + 0.5f));
        info.env[0] = timePos(e.attack, ATTACK_MAX);
        info.env[1] = timePos(e.decay, DECAY_MAX);
        info.env[2] = e.sustain;
        info.env[3] = timePos(e.release, RELEASE_MAX);
    }
    // the Sample page
    setText(info.load, "Load a sample", -1, false, " ");
    setText(info.editor, "Sample editor", -1, false, "%s",
            effectNamesLabels[clampi(s_editorEffect, 0, (int)kBuiltInEffectsCount - 1)]);
    setText(info.revert, "Revert", -1, false, " ");
    setText(info.init, "Init sound", -1, false, " ");
    setText(info.goApe, "Go Ape", -1, false, " ");
    setText(info.apeAmount, "Ape amount", s_apeAmount, false, "%d%%", s_apeAmount);
    info.load.value[0] = info.revert.value[0] = info.init.value[0] = info.goApe.value[0] = 0;
    info.comparing = s->comparing;
    info.shift = shiftActive();
    info.slicePreview = info.modeGroup == kModeSlice && info.hasSample;
    if (info.modeGroup != kModeSlice)
        info.sliceCount = 0; // (no slices on other samples' pictures)
    info.message = s_message;
    info.tabNames = s_tabNames;
    info.lists = &s_lists;
}

// ---- changes ----
void stepPoint(uint16_t& v, int value, int lo, int hi)
{
    const int dir = value > 0 ? 1 : -1;
    const bool big = value >= 10 || value <= -10;
    v = (uint16_t)clampi((int)v + dir * (big ? 3277 : 328), lo, hi); // 5% / 0.5%
}

void changeEnv(envelopeGenerator::strEnv& e, int which, int value)
{
    const int dir = value > 0 ? 1 : -1;
    const bool big = value >= 10 || value <= -10;
    auto time = [&](uint16_t& t, int max)
    {
        const int step = t < 100 ? 2 : (t < 1000 ? 10 : 100);
        t = (uint16_t)clampi((int)t + dir * step * (big ? 10 : 1), 0, max);
    };
    switch (which)
    {
        case 0: time(e.attack, ATTACK_MAX); break;
        case 1: time(e.decay, DECAY_MAX); break;
        case 2: e.sustain = clampf(e.sustain + dir * (big ? 0.1f : 0.01f), 0, SUSTAIN_MAX); break;
        case 3: time(e.release, RELEASE_MAX); break;
        default: e.amount = clampf(e.amount + dir * (big ? 0.1f : 0.01f), 0, AMOUNT_MAX); break;
    }
}

void changeItem(int id, int value)
{
    strInstrument& i = in();
    const int dir = value > 0 ? 1 : -1;
    const bool big = value >= 10 || value <= -10;
    switch (id)
    {
        case iVolume: i.volume = (uint8_t)clampi(i.volume + dir * (big ? 10 : 1), 0, MAX_INSTRUMENT_VOLUME); changed(VOLUME_MASK); break;
        case iPan: i.panning = (int16_t)clampi(i.panning + dir * (big ? 10 : 1), PANNING_MIN, PANNING_MAX); changed(PANNING_MASK); break;
        case iReverb: i.reverbSend = (uint8_t)clampi(i.reverbSend + dir * (big ? 10 : 1), SEND_MIN, SEND_MAX); changed(REVERB_SEND_MASK); break;
        case iDelay: i.delaySend = (uint8_t)clampi(i.delaySend + dir * (big ? 10 : 1), SEND_MIN, SEND_MAX); changed(DELAY_SEND_MASK); break;
        case iDrive: i.overdrive = (uint8_t)clampi(i.overdrive + dir * (big ? 10 : 1), OVERDRIVE_MIN, OVERDRIVE_MAX); changed(OVERDRIVE_MASK); break;
        case iBits: i.bitDepth = (uint8_t)clampi(i.bitDepth + dir, BIT_DEPTH_MIN, BIT_DEPTH_MAX); changed(BIT_DEPTH_MASK); break;
        case iTuneAmount:
        case iTuneKey:
        case iTuneScale:
        case iTuneSpeed:
        {
            autotune::Settings at = autotune::trackSettings(GM->track);
            if (id == iTuneAmount)
                at.amount = (uint8_t)clampi(at.amount + dir * (big ? 10 : 1), 0, 100);
            else if (id == iTuneKey)
                at.key = (uint8_t)((at.key + 12 + dir) % 12);
            else if (id == iTuneScale)
                at.scale = (uint8_t)clampi(at.scale + dir, 0, autotune::kScaleCount - 1);
            else
                at.speed = (uint8_t)clampi(at.speed + dir * (big ? 10 : 1), 0, 100);
            autotune::setTrackSettings(GM->track, at);
            newFileManager.setProjectStructChanged();
            break;
        }
        case iTune: i.tune = (int8_t)clampi(i.tune + dir * (big ? 12 : 1), MIN_INSTRUMENT_TUNE, MAX_INSTRUMENT_TUNE); changed(TUNE_MASK); break;
        case iFine: i.fineTune = (int8_t)clampi(i.fineTune + dir * (big ? 10 : 1), MIN_INSTRUMENT_FINETUNE, MAX_INSTRUMENT_FINETUNE); changed(FINETUNE_MASK); break;
        case iGlide:
        {
            const int step = i.glide < 1000 ? 10 : 100;
            i.glide = (uint16_t)clampi(i.glide + dir * step * (big ? 10 : 1), GLIDE_MIN, GLIDE_MAX);
            changed();
            break;
        }
        case iStart:
            stepPoint(i.startPoint, value, 0, i.endPoint - 2);
            if (modeGroup(i.playMode) == kModeLoop && i.loopPoint1 <= i.startPoint)
            {
                i.loopPoint1 = (uint16_t)(i.startPoint + 1);
                if (i.loopPoint2 <= i.loopPoint1)
                    i.loopPoint2 = (uint16_t)(i.loopPoint1 + 1);
            }
            changed(LP1_MASK | LP2_MASK);
            break;
        case iEnd:
            stepPoint(i.endPoint, value, i.startPoint + 2, MAX_16BIT);
            if (modeGroup(i.playMode) == kModeLoop && i.loopPoint2 >= i.endPoint)
            {
                i.loopPoint2 = (uint16_t)(i.endPoint - 1);
                if (i.loopPoint1 >= i.loopPoint2)
                    i.loopPoint1 = (uint16_t)(i.loopPoint2 - 1);
            }
            changed(LP1_MASK | LP2_MASK);
            break;
        case iLoop1: stepPoint(i.loopPoint1, value, i.startPoint + 1, i.loopPoint2 - 1); changed(LP1_MASK); break;
        case iLoop2: stepPoint(i.loopPoint2, value, i.loopPoint1 + 1, i.endPoint - 1); changed(LP2_MASK); break;
        case iSlices:
        {
            const int n = clampi(i.sliceNumber + dir * (big ? 4 : 1), 1, MAX_SLICE_NUMBER);
            if (n == i.sliceNumber)
                return;
            stopAll();
            sliceManager.equalSlice(&i, (uint8_t)n); // equal slices (Middle: find them again)
            if (mtProject.sampleMemory[instr()].isStreamed)
                voiceStreamManager.refreshInstrumentSliceCache(instr());
            changed();
            break;
        }
        case iPlayThru: i.slicePlayThru = i.slicePlayThru ? 0 : 1; changed(); break;
        case iSliceSel:
            if (i.sliceNumber == 0)
                return;
            i.selectedSlice = (uint8_t)clampi(i.selectedSlice + dir * (big ? 8 : 1), 0, i.sliceNumber - 1);
            s_sliceBank = i.selectedSlice / 8; // the previews follow
            audition((uint8_t)(kFirstSliceNote + i.selectedSlice), 110);
            break;
        case iSlicePos:
            if (i.sliceNumber == 0)
                return;
            stopAll();
            sliceManager.adjustSlice(&i, dir * (big ? 655 : 33)); // 1% / 0.05%
            slicesChanged();
            changed();
            break;
        case iSliceEdit:
            stopAll();
            if (dir > 0)
                sliceManager.addSlice(&i);
            else if (i.sliceNumber > 1)
                sliceManager.removeSlice(&i);
            slicesChanged();
            changed();
            break;
        case iSliceEven: s_evenSlices = clampi(evenSlices() + dir * (big ? 8 : 1), 2, MAX_SLICE_NUMBER); break;
        case iSliceAuto: break;
        case iSliceBank:
        {
            const int banks = i.sliceNumber > 0 ? (i.sliceNumber + 7) / 8 : 1;
            s_sliceBank = (s_sliceBank + dir + banks) % banks;
            break;
        }
        case iStretchSteps:
        {
            int st = stretchSteps(instr());
            st = st > 0 ? st : guessStretchSteps(instr());
            st = big ? (dir > 0 ? st * 2 : st / 2) : st + dir;
            setStretchSteps(instr(), clampi(st, 1, 512));
            changed();
            break;
        }
        case iStretchType:
            i.granular.type = (uint8_t)clampi(stretchType(i) + dir, 0, kStretchAlgoCount - 1);
            changed();
            break;
        case iWerpSeg:
        {
            // in the order shown: 1/32, 1/16, 1/8
            int at = 0;
            for (int k = 0; k < 3; k++)
                if (kWerpSegOrder[k] == werpSegSize(i.granular.shape))
                    at = k;
            at = clampi(at + dir, 0, 2);
            i.granular.shape = werpPack((uint8_t)kWerpSegOrder[at], werpSegMode(i.granular.shape));
            changed();
            break;
        }
        case iWerpMode:
            i.granular.shape = werpPack(werpSegSize(i.granular.shape),
                                        (uint8_t)clampi(werpSegMode(i.granular.shape) + dir, 0, kSegModeCount - 1));
            changed();
            break;
        case iGrain:
            if (i.playMode == playModeStretch)
                i.granular.grainLength = (uint16_t)clampi(clampi(i.granular.grainLength, 10, 200) + dir * (big ? 20 : 5), 10, 200);
            else
            {
                const int maxLen = i.sample.length < MAX_GRANULAR_LENGTH ? (int)i.sample.length : MAX_GRANULAR_LENGTH;
                i.granular.grainLength = (uint16_t)clampi(i.granular.grainLength + dir * (big ? 441 : 44), MIN_GRANULAR_LENGTH,
                                                          maxLen > MIN_GRANULAR_LENGTH ? maxLen : MIN_GRANULAR_LENGTH);
            }
            changed(GRANULAR_LEN_SEND_MASK);
            break;
        case iGranShape: i.granular.shape = (uint8_t)clampi(i.granular.shape + dir, 0, granularTypeCount - 1); changed(GRANULAR_WAVE_SEND_MASK); break;
        case iGranLoop: i.granular.type = (uint8_t)clampi(i.granular.type + dir, 0, granularLoopCount - 1); changed(GRANULAR_LOOP_SEND_MASK); break;
        case iGranPos:
            i.granular.currentPosition = (uint16_t)clampi(i.granular.currentPosition + dir * (big ? 655 : 66), 0, MAX_16BIT);
            changed(GRANULAR_POS_SEND_MASK);
            break;
        case iFilterType:
        {
            const int cur = !i.filterEnable ? 0 : (i.filterType == combFilter ? 4 : clampi(i.filterType, 0, 2) + 1);
            const int next = clampi(cur + dir, 0, 4);
            if (next == cur)
                return;
            i.filterEnable = next != 0;
            i.filterType = (uint8_t)(next == 0 ? (int)lowPass : (next == 4 ? (int)combFilter : next - 1));
            changed(CUTOFF_MASK | RESONANCE_MASK);
            break;
        }
        case iCutoff:
            if (!i.filterEnable)
            {
                GM->say("The filter is off: pick a Type first");
                return;
            }
            i.cutOff = clampf(i.cutOff + dir * (big ? 0.1f : 0.01f), MIN_CUTOFF, MAX_CUTOFF);
            changed(CUTOFF_MASK);
            break;
        case iReso:
            if (!i.filterEnable)
            {
                GM->say("The filter is off: pick a Type first");
                return;
            }
            i.resonance = clampf(i.resonance + dir * RESONANCE_MAX * (big ? 0.1f : 0.01f), RESONANCE_MIN, RESONANCE_MAX);
            changed(RESONANCE_MASK);
            break;
        case iAmpOn: setSlot(autoDestVolume, dir > 0, 0); break;
        case iAttack:
        case iDecay:
        case iSustain:
        case iRelease:
        case iAmpAmount: changeEnv(i.envelope[envAmp], id == iAmpAmount ? 4 : id - iAttack, value); changed(); break;
        case iLfoTarget:
        {
            uint8_t t[8];
            s_lfoTarget = clampi(s_lfoTarget + dir, 0, lfoTargets(t) - 1);
            break;
        }
        case iEnvTarget:
        {
            uint8_t t[8];
            s_envTarget = clampi(s_envTarget + dir, 0, envTargets(t) - 1);
            break;
        }
        case iLfoOn: setSlot(lfoDest(), dir > 0, 1); break;
        case iEnvOn: setSlot(envDest(), dir > 0, 0); break;
        case iLfoShape:
        case iLfoRate:
        case iLfoTrig:
        case iLfoAmount:
        {
            const int slot = automationDestToEnvSlot((uint8_t)lfoDest());
            auto& l = i.lfo[slot];
            if (id == iLfoTrig) // Hold: the value on each note, held until the next
                l.wtSust = (uint8_t)(dir > 0 ? (l.wtSust | l.kLfoHoldBit) : (l.wtSust & ~l.kLfoHoldBit));
            else if (id == iLfoShape)
                l.shape = (uint8_t)clampi(l.shape + dir, 0, lfoShapeCount - 1);
            else if (id == iLfoRate)
                l.speed = (uint8_t)clampi(l.speed + dir * (big ? 4 : 1), 0,
                                          slot == envAmp ? CONSTRAIN_SPEED_AMP_ENVELOPE : CONSTRAIN_SPEED_OTHER_ENVELOPE);
            else
                l.amount = clampf(l.amount + dir * (big ? 0.1f : 0.01f), 0, AMOUNT_MAX);
            changed(lfoMask(slot));
            break;
        }
        case iEnvAttack:
        case iEnvDecay:
        case iEnvSustain:
        case iEnvRelease:
        case iEnvAmount:
            changeEnv(i.envelope[automationDestToEnvSlot((uint8_t)envDest())], id == iEnvAmount ? 4 : id - iEnvAttack, value);
            changed();
            break;
        default: return;
    }
}

// a value back to the default sample's
void defaultItem(int id)
{
    strInstrument& i = in();
    const strInstrument& d = defaultInstrumentParams;
    switch (id)
    {
        case iVolume: i.volume = d.volume; changed(VOLUME_MASK); break;
        case iPan: i.panning = d.panning; changed(PANNING_MASK); break;
        case iReverb: i.reverbSend = 0; changed(REVERB_SEND_MASK); break;
        case iDelay: i.delaySend = 0; changed(DELAY_SEND_MASK); break;
        case iDrive: i.overdrive = 0; changed(OVERDRIVE_MASK); break;
        case iBits: i.bitDepth = BIT_DEPTH_MAX; changed(BIT_DEPTH_MASK); break;
        case iTuneAmount:
        case iTuneKey:
        case iTuneScale:
        case iTuneSpeed:
        {
            autotune::Settings at = autotune::trackSettings(GM->track);
            const autotune::Settings d;
            if (id == iTuneAmount)
                at.amount = d.amount;
            else if (id == iTuneKey)
                at.key = d.key;
            else if (id == iTuneScale)
                at.scale = d.scale;
            else
                at.speed = d.speed;
            autotune::setTrackSettings(GM->track, at);
            newFileManager.setProjectStructChanged();
            break;
        }
        case iTune: i.tune = 0; changed(TUNE_MASK); break;
        case iFine: i.fineTune = 0; changed(FINETUNE_MASK); break;
        case iGlide: i.glide = 0; changed(); break;
        case iStart: i.startPoint = 0; changed(LP1_MASK | LP2_MASK); break;
        case iEnd: i.endPoint = MAX_16BIT; changed(LP1_MASK | LP2_MASK); break;
        case iCutoff: i.cutOff = 1.0f; changed(CUTOFF_MASK); break;
        case iReso: i.resonance = 0; changed(RESONANCE_MASK); break;
        case iFilterType: i.filterEnable = 0; i.filterType = lowPass; changed(CUTOFF_MASK); break;
        case iStretchSteps: setStretchSteps(instr(), guessStretchSteps(instr())); changed(); break;
        case iStretchType: i.granular.type = kStretchSmooth; changed(); break;
        case iWerpSeg: i.granular.shape = werpPack(0, werpSegMode(i.granular.shape)); changed(); break;
        case iWerpMode: i.granular.shape = werpPack(werpSegSize(i.granular.shape), kSegForward); changed(); break;
        default: GM->say("Delete: no default for this one"); return;
    }
}

void initSound()
{
    strInstrument& i = in();
    Sound d;
    readSound(defaultInstrumentParams, d);
    // the sample's own points stay (and the stretch's length)
    d.startPoint = i.startPoint;
    d.endPoint = i.endPoint;
    d.loopPoint1 = i.loopPoint1;
    d.loopPoint2 = i.loopPoint2;
    d.stretchSteps = i.wavetableCurrentWindow;
    d.granular = i.granular;
    writeSound(i, d);
    s->comparing = false;
}

void goApe()
{
    strInstrument& i = in();
    const int a = s_apeAmount;
    if (i.filterEnable || (int)(nextRandom() % 100) < a / 3)
    {
        if (!i.filterEnable)
        {
            i.filterEnable = 1;
            i.filterType = (uint8_t)(nextRandom() % 3); // low, high or band pass
        }
        i.cutOff = clampf(i.cutOff + randomIn(a) / 100.0f, 0.05f, 1.0f);
        i.resonance = clampf(i.resonance + randomIn(a) * RESONANCE_MAX / 200.0f, 0, RESONANCE_MAX * 0.8f);
    }
    i.fineTune = (int8_t)clampi(i.fineTune + randomIn(a / 2), MIN_INSTRUMENT_FINETUNE, MAX_INSTRUMENT_FINETUNE);
    if ((int)(nextRandom() % 100) < a / 4)
        i.tune = (int8_t)clampi(i.tune + randomIn(1) * 12, -12, 12);
    i.overdrive = (uint8_t)clampi(i.overdrive + randomIn(a / 3), 0, OVERDRIVE_MAX * 6 / 10);
    i.reverbSend = (uint8_t)clampi(i.reverbSend + randomIn(a / 2), 0, SEND_MAX);
    i.delaySend = (uint8_t)clampi(i.delaySend + randomIn(a / 2), 0, SEND_MAX);
    envelopeGenerator::strEnv& e = i.envelope[envAmp];
    e.attack = (uint16_t)clampi(e.attack + randomIn(a * 3), 0, 1500);
    e.decay = (uint16_t)clampi(e.decay + randomIn(a * 10), 0, DECAY_MAX);
    e.release = (uint16_t)clampi(e.release + randomIn(a * 10), 0, RELEASE_MAX);
    for (int k = 0; k < 8; k++)
        instrumentPlayer[k].setRefreshBit(kAllRefresh);
    changed();
    GM->say("Gone ape");
}

// Middle on a play mode: the sample plays that way (Slice / Stretch: the track becomes that type)
void setMode(int k)
{
    if (!loaded())
    {
        GM->say("No sample: load one on the Sample page");
        return;
    }
    const uint8_t mode = kModeValues[clampi(k, 0, kModeCount - 1)];
    Sequencer::strPattern* p = current();
    bool ok;
    if (mode == playModeBeatSlice)
        ok = setTrackKind(p, GM->track, TrackKind::Slice);
    else if (mode == playModeStretch)
        ok = setTrackKind(p, GM->track, TrackKind::Stretch);
    else
    {
        ok = setSamplePlayMode(instr(), mode);
        if (ok && mode == playModeGranular && in().granular.grainLength < MIN_GRANULAR_LENGTH)
            in().granular.grainLength = MIN_GRANULAR_LENGTH * 10;
    }
    if (!ok)
    {
        GM->say("Too big for this mode (it needs the memory)");
        return;
    }
    newFileManager.setActualPatternStructChanged();
    char t[48];
    snprintf(t, sizeof(t), "%s  (track: %s)", kModeNames[k], kTrackKindNames[(int)trackKind(p, GM->track)]);
    GM->say(t);
}

void slicesChanged()
{
    if (mtProject.sampleMemory[instr()].isStreamed)
        voiceStreamManager.refreshInstrumentSliceCache(instr());
}

void audition(uint8_t pitch, uint8_t velocity)
{
    if (sequencer.isPlay())
        return;
    auditionOn(GM->track, pitch, velocity);
    s_auditionOffAt = (uint32_t)s_clock + 400;
}
} // namespace

// ---------------------------------------------------------------------------
void cGibGobSample::initDisplayControls()
{
    if (s == nullptr)
    {
        s = new (s_stateMemory) State();
        s->modelGroup = -1;
        s->peaksFor = -1;
        for (int i = 0; i < kPageCount; i++)
            s_quickBack[i] = -1;
        s_apeAmount = 30;
        s_rand = 0x9E3779B9;
    }
    strControlProperties prop;
    prop.x = 0;
    prop.y = 0;
    prop.w = kScreenW;
    prop.h = 480;
    prop.style = controlStyleShow;
    prop.data = &s->view;
    control = display.createControl<SynthEditControl>(&prop);
}

void cGibGobSample::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    track = (int)(options & 7);
    s_message[0] = 0;
    s_auditionOffAt = 0;
    s_previewHeld = -1;
    s->comparing = false;
    s->modelGroup = -1;
    s->peaksFor = -1;
    mtProject.values.lastUsedInstrument = instr();
    readSound(in(), s->opened);

    SynthView& v = s->view;
    v.help.active = false;
    v.help.title = "Sample overview - shortcuts";
    v.help.lines = kHelpSample;
    v.help.count = (int)(sizeof(kHelpSample) / sizeof(kHelpSample[0]));
    v.avatar.names = nullptr;

    songTimer.hide();
    titleBar->hide();
    setDefaultScreenFunct();
    rebuild();
    display.synchronizeRefresh();
}

void cGibGobSample::stop()
{
    if (s != nullptr && s->comparing)
    {
        writeSound(in(), s->edited);
        s->comparing = false;
    }
    auditionOff(track);
    moduleRefresh = 0;
}

void cGibGobSample::setDefaultScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();
    ip->setButtonObj(interfaceButtonPlay, functPlay);
    ip->setButtonObj(interfaceButtonUp, functUp);
    ip->setButtonObj(interfaceButtonDown, functDown);
    ip->setButtonObj(interfaceButtonLeft, functLeft);
    ip->setButtonObj(interfaceButtonRight, functRight);
    ip->setButtonObj(interfaceButtonShift, functShift);
    ip->setButtonObj(interfaceButtonMiniMiddle, functMiddle);
    ip->setButtonObj(interfaceButtonDelete, functDelete);
    ip->setButtonObj(interfaceButtonMiniMenu, functMenu);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, functTopRow);
    ip->setButtonObj(interfaceButtonNote, functColour);
    ip->setButtonObj(interfaceButtonInstr, functColour);
    ip->setButtonObj(interfaceButtonFx1, functColour);
    ip->setButtonObj(interfaceButtonFx2, functColour);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonPattern, functPattern);
    ip->setButtonObj(interfaceButtonParams, functParams);
    ip->setPotObj(interfacePot0, functEncoder, false);
    ip->setPadsGlobal(functPads);
}

void cGibGobSample::update()
{
    if (s_auditionOffAt != 0 && (uint32_t)s_clock >= s_auditionOffAt)
    {
        s_auditionOffAt = 0;
        auditionOff(track);
    }
    if (s_autoSlicing)
    {
        static elapsedMillis s_pollAge;
        if (sliceManager.getAutoSliceState() == 0)
        {
            s_autoSlicing = false;
            slicesChanged();
            char t[40];
            snprintf(t, sizeof(t), "Found %d slices", in().sliceNumber);
            say(t);
            refresh();
        }
        else if (s_pollAge > 150)
        {
            s_pollAge = 0;
            refresh(); // the progress
        }
    }
    if (page == kPageFx && s_tuneAge > 120)
    {
        // what the autotune hears, while it plays
        s_tuneAge = 0;
        char now[sizeof(s->info.tuneHearing)];
        autotune::hearing(track, now, sizeof(now));
        if (strcmp(now, s->info.tuneHearing) != 0)
            refresh();
    }
    if (s_message[0] && s_messageAge > 1600)
    {
        s_message[0] = 0;
        refresh();
    }
}

void cGibGobSample::say(const char* text)
{
    snprintf(s_message, sizeof(s_message), "%s", text);
    s_messageAge = 0;
}

void cGibGobSample::rebuild()
{
    s->modelGroup = modeGroup(in().playMode);
    s->modelStretch = stretchType(in());
    buildModel(s->model, s->modelGroup, s->modelStretch);
    page = clampi(page, 0, kPageCount - 1);
    for (int i = 0; i < kPageCount; i++)
        s_quickBack[i] = -1;
    refresh();
}

void cGibGobSample::refresh()
{
    // BONOBONGO now (the track type changed here): its own overview
    if (perc::playsPerc(track))
    {
        mtInterface.deactivateModule(this);
        mtInterface.activateModule(&gibgobPerc, (uint32_t)track);
        return;
    }
    if (s->modelGroup != modeGroup(in().playMode) ||
        (s->modelGroup == kModeStretch && s->modelStretch != stretchType(in())))
    {
        rebuild(); // the play mode changed (the Play page differs)
        return;
    }
    fillInfo();
    fillView(s->view, s->model, page, s_view[page], s_cursor[page], s->info);
    s_cursor[page] = s->view.cursor;
    display.refreshControl(control);
}

void cGibGobSample::goToPage(int newPage)
{
    if (newPage == page)
    {
        const PageModel& pm = s->model.page[page];
        if (pm.viewCount > 1)
        {
            s_view[page] = (s_view[page] + 1) % pm.viewCount;
            s_cursor[page] = 0;
            s_quickBack[page] = -1;
        }
    }
    else
        page = clampi(newPage, 0, kPageCount - 1);
    refresh();
}

void cGibGobSample::moveCursor(int dx, int dy)
{
    const ViewLayout& l = s->view.layout;
    const int next = navigate(l, s_cursor[page], dx, dy);
    if (next >= 0 && next != s_cursor[page])
    {
        s_cursor[page] = next;
        s_quickBack[page] = -1;
        refresh();
    }
}

void cGibGobSample::colourButton(int k)
{
    const ViewLayout& l = s->view.layout;
    const int target = l.quick[k];
    if (target < 0)
        return;
    if (s_cursor[page] == target && s_quickBack[page] >= 0)
    {
        s_cursor[page] = s_quickBack[page];
        s_quickBack[page] = -1;
    }
    else if (s_cursor[page] != target)
    {
        if (s_quickBack[page] < 0)
            s_quickBack[page] = s_cursor[page];
        s_cursor[page] = target;
    }
    refresh();
}

void cGibGobSample::changeValue(int value)
{
    if (cursorOnLfoList(s->view))
        value = -value; // plus: up the list, as it is drawn
    const ViewLayout& l = s->view.layout;
    if (s_cursor[page] >= l.cellCount)
        return;
    const CellPos& c = l.cell[s_cursor[page]];
    const int dir = value > 0 ? 1 : -1;
    if (!loaded() && c.id != kItemVoices && c.id != kItemApeAmount)
    {
        say("No sample: load one on the Sample page");
        refresh();
        return;
    }
    if (isEngineItem(c.id))
    {
        moveCursor(0, dir); // the play modes: +/- moves, Middle picks
        return;
    }
    switch (c.id)
    {
        case kItemVoices:
            if (setTrackKind(current(), track, nextKind(current(), track, dir)))
            {
                newFileManager.setActualPatternStructChanged();
                newFileManager.setProjectStructChanged();
            }
            break;
        case kItemGain: changeItem(iVolume, value); break;
        case kItemPan: changeItem(iPan, value); break;
        case kItemReverb: changeItem(iReverb, value); break;
        case kItemDelay: changeItem(iDelay, value); break;
        case kItemApeAmount: s_apeAmount = clampi(s_apeAmount + dir * 10, 10, 100); break;
        case kItemSave: // the effect the sample editor opens on (Normalize, Reverse, Fade in ...)
            s_editorEffect = clampi(s_editorEffect + dir, 0, (int)kBuiltInEffectsCount - 1);
            break;
        default:
            if (c.id >= 0 && c.id < kItemCount)
                changeItem(c.id, value);
            else
                return;
    }
    refresh();
}

void cGibGobSample::setDefault()
{
    const ViewLayout& l = s->view.layout;
    if (s_cursor[page] >= l.cellCount || !loaded())
        return;
    const int id = l.cell[s_cursor[page]].id;
    switch (id)
    {
        case kItemGain: defaultItem(iVolume); break;
        case kItemPan: defaultItem(iPan); break;
        case kItemReverb: defaultItem(iReverb); break;
        case kItemDelay: defaultItem(iDelay); break;
        default:
            if (id >= 0 && id < kItemCount)
                defaultItem(id);
            break;
    }
    refresh();
}

void cGibGobSample::middle()
{
    const ViewLayout& l = s->view.layout;
    const int id = s_cursor[page] < l.cellCount ? l.cell[s_cursor[page]].id : 0;
    const uint8_t base = laneNote(current(), track);
    if (isEngineItem(id))
    {
        setMode(id - kItemEngineFirst);
        audition(base, 110);
    }
    else if (isSampleItem(id) || id == kItemLoad)
    {
        // the sample library, for this track (back here afterwards)
        auditionOff(track);
        mtInterface.deactivateModule(this);
        mtInterface.activateModule(&gibgobLibrary, cGibGobLibrary::makeOptions(track, cGibGobPages::kFromSample));
        return;
    }
    else if (id == kItemSave)
    {
        // the stock sample editor (cut, fades, normalize, reverse ...) on this sample
        if (!loaded())
        {
            say("No sample to edit");
            refresh();
            return;
        }
        mtProject.values.lastUsedInstrument = instr();
        sampleEditor.selectedEffectListIdx = (uint16_t)clampi(s_editorEffect, 0, (int)kBuiltInEffectsCount - 1);
        sampleEditor.screenType = cSampleEditor::mainScreen; // (its main screen, on that effect)
        auditionOff(track);
        mtInterface.deactivateModule(this);
        mtInterface.activateModule(&sampleEditor, 0);
        return;
    }
    else if (id == kItemSaveAs)
        tool(5);
    else if (id == kItemInit)
        tool(0);
    else if (id == kItemGoApe)
        tool(1);
    else if (id == iSliceEven && loaded())
    {
        stopAll();
        sliceManager.equalSlice(&in(), (uint8_t)evenSlices());
        slicesChanged();
        changed();
        char t[40];
        snprintf(t, sizeof(t), "%d even slices", evenSlices());
        say(t);
    }
    else if ((id == iSliceSel || id == iSlicePos) && loaded() && in().sliceNumber > 0)
        audition((uint8_t)(kFirstSliceNote + in().selectedSlice), 110);
    else if (id == iSliceEdit && loaded())
    {
        stopAll();
        sliceManager.addSlice(&in());
        slicesChanged();
        changed();
    }
    else if ((id == iSlices || id == iSliceAuto) && loaded())
    {
        stopAll();
        sliceManager.autoSlice(&in()); // (found in the background)
        s_autoSlicing = true;
        slicesChanged();
        changed();
        say("Finding the slices");
    }
    else
        audition(base, 110);
    refresh();
}

void cGibGobSample::tool(int button)
{
    if (!loaded() && button != 7)
    {
        say("No sample: load one on the Sample page");
        refresh();
        return;
    }
    switch (button)
    {
        case 0:
            initSound();
            say("Init");
            break;
        case 1: goApe(); break;
        case 4:
            if (s->comparing)
            {
                writeSound(in(), s->edited);
                s->comparing = false;
            }
            else
            {
                readSound(in(), s->edited);
                writeSound(in(), s->opened);
                s->comparing = true;
            }
            audition(laneNote(current(), track), 110);
            break;
        case 5:
            writeSound(in(), s->opened);
            s->comparing = false;
            say("Back as it was");
            break;
        case 7: back(); return;
        default: return;
    }
    refresh();
}

void cGibGobSample::back()
{
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobHome, homeOptions(track));
}

// button 2 again: the Chord Canopy (melodic and stretch tracks)
void cGibGobSample::chordCanopy()
{
    const TrackKind k = trackKind(current(), track);
    if (k != TrackKind::Melodic && k != TrackKind::Stretch)
    {
        say("Chord Canopy: on melodic tracks");
        refresh();
        return;
    }
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobPages, cGibGobPages::makeOptions(cGibGobPages::kPagePalette,
                                                                       cGibGobPages::kFromInstrumentEditor, track));
}

// ---------------------------------------------------------------------------
static void functPlay(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (sequencer.getSeqState() == Sequencer::SEQ_STATE_STOP && !sequencer.isCountingIn())
        playFromStop();
    else
    {
        sequencer.stop();
        setRecArmed(false);
    }
}
static void functUp(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        GM->moveCursor(0, -1);
}
static void functDown(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        GM->moveCursor(0, 1);
}
static void functLeft(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        GM->moveCursor(-1, 0);
}
static void functRight(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        GM->moveCursor(1, 0);
}
static void functShift(uint8_t state)
{
    if (shiftButton(state))
        GM->refresh();
}
static void functMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (state == buttonPress)
        GM->middle();
}
static void functDelete(uint8_t state)
{
    if (state == buttonPress)
        GM->setDefault();
}
static void functTopRow(uint8_t button, uint8_t state)
{
    const int idx = button - interfaceButton0;
    if (idx < 0 || idx >= 8)
        return;
    // a slice sample, Shift on: the top row plays 8 of its slices (the Slice page's Previews picks which)
    if (state == buttonRelease && s_previewHeld == idx)
    {
        s_previewHeld = -1;
        auditionOff(GM->track);
        return;
    }
    if (state != buttonPress)
        return;
    if (shiftActive() && loaded() && modeGroup(in().playMode) == kModeSlice)
    {
        strInstrument& i = in();
        const int k = s_sliceBank * 8 + idx;
        if (k >= i.sliceNumber)
            return;
        i.selectedSlice = (uint8_t)k; // picked: Position moves it
        auditionOff(GM->track);
        auditionOn(GM->track, (uint8_t)(kFirstSliceNote + k), 110);
        s_previewHeld = idx;
        GM->refresh();
        return;
    }
    if (shiftActive())
        GM->tool(idx);
    else
        GM->goToPage(idx);
}
static void functColour(uint8_t button, uint8_t state)
{
    if (state != buttonPress)
        return;
    int k = -1;
    if (button == interfaceButtonNote)
        k = 0;
    else if (button == interfaceButtonInstr)
        k = 1;
    else if (button == physFx1Button())
        k = 2;
    else if (button == physFx2Button())
        k = 3;
    if (k >= 0)
        GM->colourButton(k);
}
static void functEncoder(int16_t value)
{
    if (value != 0)
        GM->changeValue(value);
}
static void functPads(uint8_t pad, uint8_t state, int16_t velo)
{
    if (state == buttonPress)
    {
        auditionOff(GM->track);
        auditionOn(GM->track, (uint8_t)clampi(36 + pad, 0, 127), (uint8_t)(velo > 0 && velo <= 127 ? velo : 110));
    }
    else if (state == buttonRelease)
        auditionOff(GM->track);
}
static void functPattern(uint8_t state)
{
    if (state == buttonPress)
        GM->back();
}
static void functParams(uint8_t state)
{
    if (state == buttonPress)
        GM->chordCanopy();
}
static void functSwitchModule(uint8_t button)
{
    GM->eventFunct(eventSwitchModule, GM, &button, 0);
}
static void functMenu(uint8_t state)
{
    if (state == buttonPress && !mtMenuPopup.isPopupVisible() && (shiftActive() || s->view.help.active))
    {
        toggleHelp(s->view.help, GM->ip);
        GM->refresh();
        return;
    }
    if (s->view.help.active)
        return;
    if (state == buttonPress)
        mtMenuPopup.showModulePopup(GM);
    else if (state == buttonRelease)
        mtMenuPopup.hideModulePopup(GM);
}
