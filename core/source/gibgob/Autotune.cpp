#include "gibgob/Autotune.h"

#include "gibgob/MelodicTrack.h"
#include "mtStructs.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif
#ifndef __NOINIT
#define __NOINIT(x)
#endif
#ifndef __BSS
#define __BSS(x)
#endif

namespace gibgob
{
namespace autotune
{

namespace
{
constexpr int kVoices = 8;
constexpr int kFirstSlot = 8; // MIDI instrument slot of track 0's settings (8..15)
constexpr uint8_t kMagic = 0xA5;
constexpr int kRingBlocks = (Tuner::kDelay + 127) / 128 + 2; // blocks a tuner rings on after its input stops

struct Voice
{
    Tuner tuner;
    bool on;
    int8_t track;
    uint8_t ring; // blocks of tail left
};
struct State
{
    Voice voice[kVoices];
    Tuner::Memory memory[kVoices];
    bool ready;
};
// (~100 KB: outside the fast memory)
__NOINIT(EXTERNAL_RAM) alignas(32) uint8_t s_stateMemory[sizeof(State)];
// (the fast memory is full: the pointer lives in the on-chip RAM, zeroed at start)
__BSS(SRAM_OC) State* s;

strMtValues::strMidiInstr* slot(int track)
{
    if (track < 0 || track >= kVoices)
        return nullptr;
    static_assert(kFirstSlot + kVoices <= kMidiInstrumentsCount, "room for the tracks' settings");
    static_assert(sizeof(((strMtValues*)0)->midiInstrument[0].reserved) >= 4, "4 bytes per track");
    return &mtProject.values.midiInstrument[kFirstSlot + track];
}
} // namespace

void init()
{
    s = reinterpret_cast<State*>(s_stateMemory);
    memset(s, 0, sizeof(State));
    for (int v = 0; v < kVoices; v++)
    {
        s->voice[v].tuner.init(&s->memory[v]);
        s->voice[v].track = -1;
    }
    s->ready = true;
}

Settings trackSettings(int track)
{
    Settings out;
    const strMtValues::strMidiInstr* m = slot(track);
    if (m == nullptr || m->reserved[0] != kMagic)
        return out; // an older project: off
    out.amount = m->reserved[1] > 100 ? 100 : m->reserved[1];
    out.key = (uint8_t)((m->reserved[2] & 0x0F) % 12);
    out.scale = (uint8_t)(m->reserved[2] >> 4);
    if (out.scale >= kScaleCount)
        out.scale = kChromatic;
    out.speed = m->reserved[3] > 100 ? 100 : m->reserved[3];
    return out;
}

void setTrackSettings(int track, const Settings& st)
{
    strMtValues::strMidiInstr* m = slot(track);
    if (m == nullptr)
        return;
    m->reserved[0] = kMagic;
    m->reserved[1] = st.amount > 100 ? 100 : st.amount;
    m->reserved[2] = (uint8_t)((st.key % 12) | ((st.scale < kScaleCount ? st.scale : 0) << 4));
    m->reserved[3] = st.speed > 100 ? 100 : st.speed;
}

void processVoice(int voice, int16_t* l, int16_t* r, int n, bool input)
{
    if (s == nullptr || !s->ready || voice < 0 || voice >= kVoices)
        return;
    Voice& v = s->voice[voice];
    const int track = voiceOwner(voice);
    const Settings st = trackSettings(track);
    if (!st.on())
    {
        v.on = false;
        v.ring = 0;
        return;
    }
    if (!v.on || v.track != track)
    {
        // switched on, or another track took the voice: start clean
        v.tuner.reset();
        v.on = true;
        v.track = (int8_t)track;
    }
    if (l == nullptr)
        return;
    if (input)
        v.ring = kRingBlocks;
    else if (v.ring > 0)
        v.ring--;
    const uint16_t harmony = st.scale == kChords ? soundingPitchClasses() : 0;
    v.tuner.process(l, r, n, st, harmony);
}

bool voiceWants(int voice)
{
    if (s == nullptr || !s->ready || voice < 0 || voice >= kVoices)
        return false;
    return trackSettings(voiceOwner(voice)).on();
}

bool voiceRinging(int voice)
{
    if (s == nullptr || !s->ready || voice < 0 || voice >= kVoices)
        return false;
    return s->voice[voice].on && s->voice[voice].ring > 0;
}

void hearing(int track, char* out, int size)
{
    if (size <= 0)
        return;
    out[0] = 0;
    if (s == nullptr || !s->ready)
        return;
    for (int v = 0; v < kVoices; v++)
    {
        const Voice& vc = s->voice[v];
        if (!vc.on || vc.track != track || !vc.tuner.voiced())
            continue;
        const float hz = vc.tuner.pitchHz();
        const int target = vc.tuner.targetNote();
        if (hz <= 0.0f || target < 0)
            continue;
        const float note = 69.0f + 12.0f * log2f(hz / 440.0f);
        const int near = (int)lrintf(note);
        const int cents = (int)lrintf((note - (float)near) * 100.0f);
        snprintf(out, size, "%s%d%+d>%s%d", kKeyNames[((near % 12) + 12) % 12], near / 12 - 1, cents,
                 kKeyNames[target % 12], target / 12 - 1);
        return;
    }
}

} // namespace autotune
} // namespace gibgob
