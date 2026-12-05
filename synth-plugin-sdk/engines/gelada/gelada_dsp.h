// GELADA - GibGob OS chord synth: the DSP core (no SDK here: also used by the tests and previews).
//
// One voice is a whole chord, the way Elektron's chord machines work (Model:Cycles CHORD,
// Syntakt SY CHORD): a single note plays up to six oscillators at once, all reading the same
// wavetable, each at its own interval above the note. Nothing polyphonic is needed to play a
// chord, and a sequencer step can carry the chord it plays (a lock).
//   Type      what the oscillators play when the note has no lock: Unison x2 / x3 / x4 (detuned
//             copies), then 4-note chords (minor, Major, sus2, ... Fourths, Fifths).
//   Balance   the voicing: from the root alone (0), fading the other notes in, root position
//             (0.25), then each inversion in turn (the lowest note goes up an octave), then open
//             voicings (drop 2, wide spread). A slow LFO on Balance walks through them: a
//             pseudo arpeggio. With a Unison type, Balance fades the copies in.
//   Wave      the wavetable position: Sine, Triangle, Organ, Saw, Square, Pulse, Vox, Glass,
//             crossfaded. Wave spread gives each oscillator a slightly different position.
//   Detune    the oscillators apart (cents; the spread of a unison).
//   Lock      a chord sent with the note (MIDI CCs 14..19, just before the note on): GibGob's
//             Chord Canopy places one note per chord and the chord's shape travels with it.
// The tables are band limited at 8 levels (one per octave: 128 .. 1 harmonics), so a note
// reads the two levels that fit its pitch; "Raw" reads the full table at any pitch instead: the
// gritty, aliasing sound of the original machines.
// Then: a stereo state-variable filter (low, band, high pass) with drive and its own envelope,
// the amp envelope, two LFOs, and for the instrument MONKEE P's tape and ensemble and
// MORPHANGUTAN's delay and reverb.
// Memory: the tables (8 waves x 8 levels x 1027 int16 = 131 KB) are made once when the synth
// loads and shared by every voice.
// MIT License, part of GibGob OS.

#pragma once

#include "monkeep/monkeep_dsp.h"
#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <new>
#include <stdint.h>
#include <string.h>

namespace gelada
{

using morph::clampf;
using morph::finiteBits;
using morph::kInvSampleRate;
using morph::kSampleRate;
using morph::pow2;
using morph::sinTurns;

static constexpr int kControl = 16;
static constexpr int kMaxOsc = 6;

// ---------------------------------------------------------------- the chords

static constexpr int kUnisonTypes = 3;
static constexpr int kChordTypes = 30;
static constexpr int kTypeCount = kUnisonTypes + kChordTypes;
struct ChordShape
{
    const char* name;
    int8_t notes[4]; // semitones above the root
};
// (the unison types use none of these)
inline const ChordShape* chordShapes()
{
    static const ChordShape s[kTypeCount] = {
        { "Unison x2", { 0, 0, 0, 0 } },  { "Unison x3", { 0, 0, 0, 0 } },  { "Unison x4", { 0, 0, 0, 0 } },
        { "minor", { 0, 3, 7, 12 } },     { "Major", { 0, 4, 7, 12 } },     { "sus2", { 0, 2, 7, 12 } },
        { "sus4", { 0, 5, 7, 12 } },      { "m7", { 0, 3, 7, 10 } },        { "M7", { 0, 4, 7, 11 } },
        { "7", { 0, 4, 7, 10 } },         { "mM7", { 0, 3, 7, 11 } },       { "6", { 0, 4, 7, 9 } },
        { "m6", { 0, 3, 7, 9 } },         { "add9", { 0, 4, 7, 14 } },      { "madd9", { 0, 3, 7, 14 } },
        { "9", { 0, 4, 10, 14 } },        { "m9", { 0, 3, 10, 14 } },       { "M9", { 0, 4, 11, 14 } },
        { "6/9", { 0, 4, 9, 14 } },       { "7sus4", { 0, 5, 7, 10 } },     { "11", { 0, 7, 10, 17 } },
        { "m11", { 0, 3, 10, 17 } },      { "13", { 0, 4, 10, 21 } },       { "dim", { 0, 3, 6, 12 } },
        { "dim7", { 0, 3, 6, 9 } },       { "m7b5", { 0, 3, 6, 10 } },      { "aug", { 0, 4, 8, 12 } },
        { "7#5", { 0, 4, 8, 10 } },       { "7b9", { 0, 4, 10, 13 } },      { "Mu", { 0, 2, 4, 7 } },
        { "Fourths", { 0, 5, 10, 15 } },  { "Fifths", { 0, 7, 14, 21 } },   { "Octaves", { 0, 12, 24, 36 } },
    };
    return s;
}

// the lock: a chord sent with a note (GibGob's Chord Canopy)
static constexpr uint8_t kLockCountCC = 14;    // notes in the chord (0: no lock, the Type plays)
static constexpr uint8_t kLockIntervalCC = 15; // .. 19: semitones above the note of notes 2..6

struct Lock
{
    uint8_t count = 0;
    uint8_t interval[kMaxOsc - 1] = {};
};

// ---------------------------------------------------------------- the tables

static constexpr int kWaves = 8;
static constexpr int kLevels = 8; // 128, 64, .. 1 harmonics
static constexpr int kMaxHarmonics = 128;
static constexpr int kLen = 1024;
static constexpr int kStride = kLen + 3; // a guard after: the first sample again (+2 spare)
static constexpr int kTableSamples = kWaves * kLevels * kStride;
static constexpr float kTableScale = 30000.0f;
// the highest harmonic allowed to sound (above: the next level, with fewer)
static constexpr float kTopHz = 19000.0f;

// a wave's harmonic h (1..128): sine amplitude (cos parts are not needed)
inline float harmonic(int wave, int h)
{
    const float fh = (float)h;
    switch (wave)
    {
        case 0: return h == 1 ? 1.0f : 0.0f; // Sine
        case 1: // Triangle
            return (h & 1) ? ((((h - 1) / 2) & 1) ? -1.0f : 1.0f) * 0.8106f / (fh * fh) : 0.0f;
        case 2: // Organ: drawbars 8', 4', 2 2/3', 2', 1 3/5', 1'
            switch (h)
            {
                case 1: return 0.8f;
                case 2: return 0.55f;
                case 3: return 0.45f;
                case 4: return 0.35f;
                case 5: return 0.18f;
                case 6: return 0.12f;
                case 8: return 0.22f;
                default: return 0.0f;
            }
        case 3: return 0.6366f / fh; // Saw
        case 4: return (h & 1) ? 1.2732f / fh * 0.7f : 0.0f; // Square
        case 5: // Pulse, 20 %
        {
            const float s = sinTurns(0.2f * fh * 0.5f);
            return 1.2732f * (s < 0 ? -s : s) / fh * 0.7f;
        }
        case 6: // Vox: a saw through "ah" formants (700 Hz, 1220 Hz, 2600 Hz at 130 Hz)
        {
            const float f = fh * 130.0f;
            auto bump = [](float f, float c, float w) {
                const float d = (f - c) / w;
                return 1.0f / (1.0f + d * d);
            };
            const float g = 0.15f + bump(f, 700.0f, 130.0f) + 0.7f * bump(f, 1220.0f, 140.0f) +
                            0.35f * bump(f, 2600.0f, 220.0f);
            return 0.6366f / fh * g * 0.9f;
        }
        default: // Glass: bell-like partials, odd ones strong, falling slowly
            if (h == 1)
                return 0.7f;
            if (h == 3 || h == 5 || h == 9 || h == 13 || h == 17)
                return 0.45f / sqrtf(fh);
            return 0.0f;
    }
}

// makes every wave at every level (a few M float operations, once)
inline void buildTables(int16_t* out)
{
    static float acc[kLen];
    for (int w = 0; w < kWaves; ++w)
    {
        float norm = 0.0f;
        for (int lvl = 0; lvl < kLevels; ++lvl)
        {
            const int top = kMaxHarmonics >> lvl;
            for (int i = 0; i < kLen; ++i)
                acc[i] = 0.0f;
            for (int h = 1; h <= top; ++h)
            {
                const float a = harmonic(w, h);
                if (a == 0.0f)
                    continue;
                // the top quarter of a level's harmonics fades out (no step when levels cross)
                const float fade = h > top * 3 / 4 && top >= 8 ? (float)(top - h + 1) / (float)(top / 4 + 1) : 1.0f;
                const float g = a * fade;
                for (int i = 0; i < kLen; ++i)
                    acc[i] += g * sinTurns((float)((h * i) & (kLen - 1)) * (1.0f / kLen));
            }
            // one scale for every level of a wave (the full one's peak): levels match in loudness
            if (lvl == 0)
            {
                float peak = 0.0f;
                for (int i = 0; i < kLen; ++i)
                    peak = acc[i] > peak ? acc[i] : (-acc[i] > peak ? -acc[i] : peak);
                norm = peak > 0.0f ? 1.0f / peak : 1.0f;
            }
            int16_t* t = out + (w * kLevels + lvl) * kStride;
            for (int i = 0; i < kLen; ++i)
            {
                const float v = clampf(acc[i] * norm, -1.0f, 1.0f) * kTableScale;
                t[i] = (int16_t)(v < 0 ? v - 0.5f : v + 0.5f);
            }
            t[kLen] = t[0];
            t[kLen + 1] = t[1];
            t[kLen + 2] = t[2];
        }
    }
}

struct Tables
{
    static inline int16_t* data = nullptr;
    static inline int users = 0;
    static bool acquire()
    {
        users++;
        if (data != nullptr)
            return true;
        int16_t* d = new (std::nothrow) int16_t[kTableSamples];
        if (d == nullptr)
            return false;
        buildTables(d);
        data = d;
        return true;
    }
    static void release()
    {
        if (users > 0 && --users == 0)
        {
            delete[] data;
            data = nullptr;
        }
    }
    static const int16_t* at(int wave, int lvl) { return data + (wave * kLevels + lvl) * kStride; }
};

// ---------------------------------------------------------------- parameters

enum Dest : uint8_t
{
    kDestOff = 0,
    kDestPitch,   // +-1 semitone
    kDestWave,    // +-0.5 of the table
    kDestBalance, // +-0.5: walks the voicings
    kDestCutoff,  // +-3 octaves
    kDestDetune,
    kDestTremolo,
    kDestPan,
    kDestCount
};

enum FilterMode : uint8_t
{
    kFilterLow = 0,
    kFilterBand,
    kFilterHigh,
    kFilterModeCount
};

struct LfoParams
{
    uint8_t shape = morph::kLfoSine;
    float rateHz = 2.0f;
    uint8_t sync = 0;
    uint8_t trig = morph::kLfoTrigFree;
    uint8_t dest = kDestOff;
    float amount = 0.0f;
};

struct Params
{
    // chord
    uint8_t type = kUnisonTypes + 1; // Major
    float balance = 0.25f;           // root position
    float detune = 0.12f;            // 0..1: 0 .. 50 cents (unison) / 0 .. 12 cents (chords)
    float tune = 0.0f;               // semitones
    float fine = 0.0f;               // cents
    float glide = 0.0f;              // seconds
    // wave
    float wave = 0.375f; // 0..1 over the 8 waves (Saw)
    float waveSpread = 0.1f;
    float waveEnv = 0.0f; // -1..1, falls back over the filter envelope's decay
    uint8_t raw = 0;      // 1: no band limiting (gritty)
    float stereo = 0.6f;  // the oscillators spread left and right
    // filter
    uint8_t filterMode = kFilterLow;
    float cutoff = 3200.0f;
    float reso = 0.2f;
    float drive = 0.15f;
    float keyTrack = 0.5f;
    float filterEnv = 0.35f;
    float filterAttack = 0.003f;
    float filterDecay = 0.45f;
    // amp
    float attack = 0.004f;
    float decay = 0.6f;
    float sustain = 0.75f;
    float release = 0.35f;
    float velocity = 0.6f;
    float volume = 0.8f;
    float pan = 0.0f;
    LfoParams lfo[2];
    // instrument effects
    float chorus = 0.25f;     // MONKEE P's ensemble
    float chorusRate = 0.6f;
    float chorusDepth = 0.5f;
    float tape = 0.0f;
    float width = 0.7f;
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 7;
    float delayFeedback = 0.35f;
    float delayMix = 0.2f;
    uint8_t reverbType = morph::kReverbPlate;
    float reverbDecay = 0.6f;
    float reverbTone = 0.5f;
    float reverbMix = 0.2f;
    // the next note's chord (CCs 14..19)
    Lock lock;

    Params()
    {
        lfo[0] = LfoParams{ morph::kLfoSine, 0.35f, 0, morph::kLfoTrigFree, kDestWave, 0.15f };
        lfo[1] = LfoParams{ morph::kLfoTriangle, 4.0f, 0, morph::kLfoTrigFree, kDestOff, 0.0f };
    }

    void fillFx(morph::Params& f) const
    {
        f.delayType = delayType;
        f.delayTime = delayTime;
        f.delayFeedback = delayFeedback;
        f.delayMix = delayMix;
        f.reverbType = reverbType;
        f.reverbDecay = reverbDecay;
        f.reverbTone = reverbTone;
        f.reverbMix = reverbMix;
    }
    void fillMod(monk::Params& m) const
    {
        m.tape = tape;
        m.tapeRate = 0.5f;
        m.ensemble = chorus;
        m.ensembleRate = chorusRate;
        m.ensembleDepth = chorusDepth;
        m.width = width;
    }
    bool wantsModFx() const { return tape > 0.001f || chorus > 0.001f; }
    bool wantsSpaceFx() const { return delayType != morph::kDelayOff || reverbType != morph::kReverbOff; }
};

// ---------------------------------------------------------------- the voicing

// the notes a voice plays: semitones above the note, and each one's level (0..1)
struct Voicing
{
    int count = 1;
    float semis[kMaxOsc] = {};
    float level[kMaxOsc] = { 1.0f };
    float detune[kMaxOsc] = {}; // -1..1: how far this one is pushed by Detune
};

// what Balance does to a chord (notes sorted low to high, n of them, the first is the root):
//   0 .. 0.25   the others fade in (root alone at 0)
//   0.25 .. 0.75   inversions: the lowest goes up an octave, one after another (at each change
//                  the moving note dips and comes back an octave up: no pitch jump is heard)
//   0.75 .. 1   open: drop 2 (the second highest an octave down), then wider (every other
//                  note above the root an octave up)
inline void voice(const float* chord, int n, float balance, Voicing& v)
{
    v.count = n;
    balance = clampf(balance, 0.0f, 1.0f);
    for (int i = 0; i < n; ++i)
    {
        v.semis[i] = chord[i];
        v.level[i] = 1.0f;
        v.detune[i] = n > 1 ? (float)(2 * i - (n - 1)) / (float)(n - 1) : 0.0f;
    }
    if (n <= 1)
        return;
    if (balance < 0.25f)
    {
        const float f = balance * 4.0f;
        for (int i = 1; i < n; ++i)
            v.level[i] = f * f;
        return;
    }
    // inversions: n - 1 of them over 0.25 .. 0.75 (the last one stays for the open voicings)
    const float pos = clampf((balance - 0.25f) * 2.0f * (float)(n - 1), 0.0f, (float)(n - 1));
    const int k = (int)pos;
    const float frac = pos - (float)k;
    for (int i = 0; i < k; ++i)
        v.semis[i] += 12.0f;
    if (k < n - 1)
    {
        // the moving one: down to nothing over the first half, back an octave up after
        const float dip = frac < 0.5f ? 1.0f - frac * 2.0f : frac * 2.0f - 1.0f;
        v.level[k] = dip * dip * (3.0f - 2.0f * dip);
        if (frac >= 0.5f)
            v.semis[k] += 12.0f;
    }
    if (balance <= 0.75f || n < 3)
        return;
    // open voicings, on the last inversion: by rank low to high (the oscillators keep their notes)
    int rank[kMaxOsc];
    for (int i = 0; i < n; ++i)
        rank[i] = i;
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && v.semis[rank[j]] < v.semis[rank[j - 1]]; --j)
        {
            const int t = rank[j];
            rank[j] = rank[j - 1];
            rank[j - 1] = t;
        }
    const float o = (balance - 0.75f) * 4.0f; // 0..1
    auto move = [&](int i, float frac, float by) {
        const float dip = frac < 0.5f ? 1.0f - frac * 2.0f : frac * 2.0f - 1.0f;
        v.level[i] = dip * dip * (3.0f - 2.0f * dip);
        if (frac >= 0.5f)
            v.semis[i] += by;
    };
    const int d2 = rank[n - 2]; // drop 2: the second highest an octave down
    const int top = rank[n - 1];
    if (o < 0.5f)
    {
        move(d2, o * 2.0f, -12.0f);
        return;
    }
    v.semis[d2] -= 12.0f;
    // wider: the top an octave up too
    move(top, (o - 0.5f) * 2.0f, 12.0f);
}

// the chord of a note: its lock, or the Type (with Balance)
inline void chordFor(const Params& p, const Lock& lock, float balance, Voicing& v)
{
    float chord[kMaxOsc];
    int n;
    if (lock.count > 0)
    {
        n = lock.count < kMaxOsc ? lock.count : kMaxOsc;
        chord[0] = 0.0f;
        for (int i = 1; i < n; ++i)
            chord[i] = (float)lock.interval[i - 1];
        // low to high (the lock comes sorted, but be sure)
        for (int i = 1; i < n; ++i)
            for (int j = i; j > 0 && chord[j] < chord[j - 1]; --j)
            {
                const float t = chord[j];
                chord[j] = chord[j - 1];
                chord[j - 1] = t;
            }
        voice(chord, n, balance, v);
        return;
    }
    const int type = p.type < kTypeCount ? p.type : 0;
    if (type < kUnisonTypes)
    {
        // unison: copies of the note, Balance fades the copies in (full from 0.25)
        n = type + 2;
        const float f = clampf(balance * 4.0f, 0.0f, 1.0f);
        v.count = n;
        for (int i = 0; i < n; ++i)
        {
            v.semis[i] = 0.0f;
            v.level[i] = i == 0 ? 1.0f : f * f;
            v.detune[i] = (float)(2 * i - (n - 1)) / (float)(n - 1);
        }
        return;
    }
    const ChordShape& s = chordShapes()[type];
    n = 4;
    for (int i = 0; i < n; ++i)
        chord[i] = (float)s.notes[i];
    voice(chord, n, balance, v);
}

// ---------------------------------------------------------------- a voice

// the LFOs' shared phase in Free (a chord's voices move together)
struct SharedLfo
{
    static float* phase()
    {
        static float p[2] = { 0.0f, 0.0f };
        return p;
    }
};

// the output's safety: straight up to 0.6 (nothing added below), then a soft knee towards 1
inline float safety(float x)
{
    const float a = x < 0.0f ? -x : x;
    if (a <= 0.6f)
        return x;
    const float t = (a - 0.6f) * 2.5f;
    const float y = 0.6f + 0.4f * t / (1.0f + t);
    return x < 0.0f ? -y : y;
}

inline float absDiff(float a, float b)
{
    return a > b ? a - b : b - a;
}

class Voice
{
  public:
    void init(uint32_t seed)
    {
        rng.state = seed * 2654435761u + 0x51EDu;
        if (!rng.state)
            rng.state = 1;
        for (int k = 0; k < 2; ++k)
            lfo[k].seed(seed * 2246822519u + 11u * (uint32_t)k + 5u);
        amp.restartFromZero = true;
        playing = false;
    }

    bool active() const { return playing; }

    // the chord this note plays (set before noteOn: the lock, or none)
    void noteOn(const Params& p, float note, float velocity)
    {
        const bool wasPlaying = playing && amp.level > 0.001f;
        vel = clampf(velocity, 0.0f, 1.0f);
        const float prevNote = baseNote;
        baseNote = note;
        lock = p.lock;
        playing = true;
        gate = true;
        quietBlocks = 0;
        // a free-running start phase per oscillator (no click: the amp starts from zero)
        if (!wasPlaying)
        {
            for (int i = 0; i < kMaxOsc; ++i)
            {
                phase[i] = rng.unipolar();
                lev[i] = 0.0f;
            }
            svf[0].reset();
            svf[1].reset();
            glideNote = note;
        }
        else if (p.glide <= 0.0005f)
            glideNote = note;
        else
            glideNote = prevNote;
        morph::EnvParams e{ p.attack, p.decay, p.sustain, p.release };
        amp.set(e);
        amp.gate(true, true);
        morph::EnvParams fe{ p.filterAttack, p.filterDecay, 0.0f, p.filterDecay };
        fenv.set(fe);
        fenv.reset();
        fenv.gate(true, true);
        for (int k = 0; k < 2; ++k)
        {
            if (p.lfo[k].trig == morph::kLfoTrigFree)
                lfo[k].phase = SharedLfo::phase()[k];
            lfo[k].noteOn(p.lfo[k].trig);
        }
        lastPitch = -1000.0f;
    }

    void noteOff(const Params& p)
    {
        gate = false;
        morph::EnvParams e{ p.attack, p.decay, p.sustain, p.release };
        amp.set(e);
        amp.gate(false, false);
        fenv.gate(false, false);
    }

    void render(const Params& p, float pitchBend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing || Tables::data == nullptr)
            return;
        float peak = 0.0f;
        for (int s = 0; s < n; s += kControl)
        {
            const int len = n - s < kControl ? n - s : kControl;
            control(p, pitchBend, tempo, len);
            peak = renderChunk(p, outL + s, outR + s, len, peak);
        }
        quietBlocks = peak < 0.00012f ? quietBlocks + 1 : 0;
        if (amp.stage == morph::Envelope::kIdle || (!gate && quietBlocks > 40))
            playing = false;
    }

    // what is sounding (tests)
    const Voicing& voicing() const { return vc; }

  private:
    void control(const Params& p, float pitchBend, float tempo, int len)
    {
        float mod[kDestCount] = {};
        for (int k = 0; k < 2; ++k)
        {
            morph::LfoParams lp;
            lp.shape = p.lfo[k].shape;
            lp.rateHz = p.lfo[k].rateHz;
            lp.sync = p.lfo[k].sync;
            lp.trig = p.lfo[k].trig;
            const float v = lfo[k].advance(lp, tempo, 0.0f, len);
            if (p.lfo[k].trig == morph::kLfoTrigFree)
                SharedLfo::phase()[k] = lfo[k].phase;
            const uint8_t d = p.lfo[k].dest < kDestCount ? p.lfo[k].dest : 0;
            mod[d] += v * p.lfo[k].amount;
        }
        const float fe = fenv.processBlock(len);
        // glide
        if (p.glide > 0.0005f)
        {
            const float c = 1.0f - monk::decayCoef(p.glide * 0.35f);
            for (int i = 0; i < len; ++i)
                glideNote += (baseNote - glideNote) * c;
        }
        else
            glideNote = baseNote;

        // the chord, voiced
        const float bal = clampf(p.balance + mod[kDestBalance] * 0.5f, 0.0f, 1.0f);
        chordFor(p, lock, bal, vc);
        const bool unison = lock.count == 0 && p.type < kUnisonTypes;
        const float det = clampf(p.detune + mod[kDestDetune], 0.0f, 1.0f);
        const float detCents = unison ? det * det * 50.0f : det * 12.0f;
        const float pitch = glideNote + p.tune + p.fine * 0.01f + pitchBend + mod[kDestPitch];
        const float wave = clampf(p.wave + mod[kDestWave] * 0.5f + p.waveEnv * fe, 0.0f, 1.0f);
        const float stereo = clampf(p.stereo + mod[kDestPan] * 0.5f, 0.0f, 1.0f);
        // the more oscillators sound, the quieter each (equal loudness for 1..6)
        float sumLev = 0.0f;
        for (int i = 0; i < vc.count; ++i)
            sumLev += vc.level[i];
        const float each = 1.0f / sqrtf(sumLev > 1.0f ? sumLev : 1.0f);
        for (int i = 0; i < kMaxOsc; ++i)
        {
            if (i >= vc.count)
            {
                levTarget[i] = 0.0f;
                continue;
            }
            const float semis = pitch + vc.semis[i] + vc.detune[i] * detCents * 0.01f;
            const float f = 440.0f * pow2((semis - 69.0f) * (1.0f / 12.0f));
            inc[i] = clampf(f * kInvSampleRate, 0.0f, 0.45f);
            // the level: the most harmonics that stay under kTopHz
            float lvl = 0.0f;
            if (!p.raw)
            {
                const float ratio = f * (float)kMaxHarmonics / kTopHz;
                lvl = ratio > 1.0f ? log2Fast(ratio) : 0.0f;
                lvl = clampf(lvl, 0.0f, (float)(kLevels - 1) - 0.001f);
            }
            level0[i] = (int)lvl;
            levelMix[i] = lvl - (float)level0[i];
            // the wave, spread per oscillator
            const float w = clampf(wave + p.waveSpread * 0.25f * vc.detune[i], 0.0f, 1.0f) * (float)(kWaves - 1);
            wave0[i] = (int)w < kWaves - 1 ? (int)w : kWaves - 2;
            waveMix[i] = w - (float)wave0[i];
            // the stereo spot: spread from left to right in the order of the voicing
            const float pan = clampf(p.pan + stereo * vc.detune[i] * 0.8f, -1.0f, 1.0f);
            panL[i] = sqrtf(0.5f * (1.0f - pan));
            panR[i] = sqrtf(0.5f * (1.0f + pan));
            levTarget[i] = vc.level[i] * each;
        }
        // the filter
        const float key = glideNote - 60.0f;
        float cutoff = p.cutoff * pow2(p.keyTrack * key * (1.0f / 12.0f) + p.filterEnv * fe * 5.0f +
                                       mod[kDestCutoff] * 3.0f + (vel - 0.7f) * p.velocity * 1.5f);
        cutoff = clampf(cutoff, 25.0f, 19000.0f);
        const float g = morph::prewarp(cutoff);
        const float k = 2.0f - 1.88f * clampf(p.reso, 0.0f, 1.0f);
        svf[0].setup(g, k);
        svf[1].setup(g, k);
        driveIn = 1.0f + p.drive * 4.0f;
        driveNorm = 1.0f / morph::softClip(driveIn * 0.5f) * 0.5f;
        driven = p.drive > 0.001f;
        mode = p.filterMode < kFilterModeCount ? p.filterMode : kFilterLow;
        // amp
        float gain = (1.0f - p.velocity) + p.velocity * vel * (0.4f + 0.6f * vel);
        gain *= p.volume * 1.6f * clampf(1.0f + mod[kDestTremolo], 0.0f, 2.0f);
        gainStep = (gain - gainNow) / (float)len;
        for (int i = 0; i < kMaxOsc; ++i)
            levStep[i] = (levTarget[i] - lev[i]) / (float)len;
    }

    // one oscillator, one sample: two waves x two levels
    inline float read(int i)
    {
        const float pos = phase[i] * (float)kLen;
        const int i0 = (int)pos;
        const float fr = pos - (float)i0;
        const int16_t* a0 = Tables::at(wave0[i], level0[i]) + i0;
        const int16_t* b0 = Tables::at(wave0[i] + 1, level0[i]) + i0;
        float a = (float)a0[0] + ((float)a0[1] - (float)a0[0]) * fr;
        float b = (float)b0[0] + ((float)b0[1] - (float)b0[0]) * fr;
        float v = a + (b - a) * waveMix[i];
        if (levelMix[i] > 0.0f)
        {
            const int16_t* a1 = Tables::at(wave0[i], level0[i] + 1) + i0;
            const int16_t* b1 = Tables::at(wave0[i] + 1, level0[i] + 1) + i0;
            const float c = (float)a1[0] + ((float)a1[1] - (float)a1[0]) * fr;
            const float d = (float)b1[0] + ((float)b1[1] - (float)b1[0]) * fr;
            const float u = c + (d - c) * waveMix[i];
            v += (u - v) * levelMix[i];
        }
        phase[i] += inc[i];
        if (phase[i] >= 1.0f)
            phase[i] -= 1.0f;
        return v * (1.0f / kTableScale);
    }

    float renderChunk(const Params& p, float* l, float* r, int len, float peak)
    {
        (void)p;
        for (int s = 0; s < len; ++s)
        {
            float xl = 0.0f, xr = 0.0f;
            for (int i = 0; i < kMaxOsc; ++i)
            {
                lev[i] += levStep[i];
                if (lev[i] <= 0.00001f && levTarget[i] <= 0.0f)
                {
                    lev[i] = 0.0f;
                    continue;
                }
                const float o = read(i) * lev[i];
                xl += o * panL[i];
                xr += o * panR[i];
            }
            // drive into the filter (none at 0: nothing added that could fold back)
            if (driven)
            {
                xl = morph::softClip(xl * driveIn * 0.5f) * driveNorm;
                xr = morph::softClip(xr * driveIn * 0.5f) * driveNorm;
            }
            float lo, bp, hp, outL, outR;
            svf[0].process(xl, lo, bp, hp);
            outL = mode == kFilterLow ? lo : (mode == kFilterBand ? bp : hp);
            svf[1].process(xr, lo, bp, hp);
            outR = mode == kFilterLow ? lo : (mode == kFilterBand ? bp : hp);
            const float a = amp.process();
            gainNow += gainStep;
            const float g = a * gainNow;
            // the output's safety (resonance at full): straight up to ~0.6, then a soft knee
            outL = safety(outL * g);
            outR = safety(outR * g);
            l[s] += outL;
            r[s] += outR;
            const float m = (outL < 0 ? -outL : outL) + (outR < 0 ? -outR : outR);
            if (m > peak)
                peak = m;
        }
        if (!finiteBits(svf[0].ic1) || !finiteBits(svf[1].ic1))
        {
            svf[0].reset();
            svf[1].reset();
        }
        return peak;
    }

    // log2 (about 0.01 off)
    static float log2Fast(float x)
    {
        union
        {
            float f;
            uint32_t u;
        } v{ x };
        const float e = (float)((int)((v.u >> 23) & 0xFF) - 127);
        v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
        const float m = v.f; // 1..2
        return e + (m - 1.0f) * (1.3466f - 0.3466f * (m - 1.0f));
    }

    morph::Rng rng;
    morph::Lfo lfo[2];
    morph::Envelope amp, fenv;
    morph::Svf svf[2];
    Lock lock;
    Voicing vc;
    float phase[kMaxOsc] = {}, inc[kMaxOsc] = {};
    float lev[kMaxOsc] = {}, levTarget[kMaxOsc] = {}, levStep[kMaxOsc] = {};
    float panL[kMaxOsc] = {}, panR[kMaxOsc] = {};
    int wave0[kMaxOsc] = {}, level0[kMaxOsc] = {};
    float waveMix[kMaxOsc] = {}, levelMix[kMaxOsc] = {};
    float vel = 0.8f, baseNote = 60.0f, glideNote = 60.0f, lastPitch = -1000.0f;
    float driveIn = 1.0f, driveNorm = 1.0f, gainNow = 0.0f, gainStep = 0.0f;
    uint8_t mode = kFilterLow;
    int quietBlocks = 0;
    bool gate = false, playing = false, driven = false;
};

// ---------------------------------------------------------------- the lock from CCs

// a CC for the lock: true when it was one (the plugin then keeps it for the next note)
inline bool lockCC(Lock& lock, uint8_t cc, uint8_t value)
{
    if (cc == kLockCountCC)
    {
        lock.count = value <= kMaxOsc ? value : kMaxOsc;
        return true;
    }
    if (cc >= kLockIntervalCC && cc < kLockIntervalCC + kMaxOsc - 1)
    {
        lock.interval[cc - kLockIntervalCC] = value <= 60 ? value : 60;
        return true;
    }
    return false;
}

} // namespace gelada
