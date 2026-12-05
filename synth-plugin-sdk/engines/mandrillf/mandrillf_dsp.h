// MANDRILL F - GibGob OS FM synth: the DSP core (no SDK here: also used by the tests and previews).
//
// The MANDRILL brief (weird, wild, metallic), built on frequency modulation: four operators.
//   Algorithm  how the four operators are wired (who modulates whom, who is heard):
//                Stack   4 > 3 > 2 > 1             the classic: basses, leads, screams
//                Y       4 + 3 > 2 > 1             two colours into one chain: growls
//                Pairs   4 > 3, 2 > 1              two voices layered (both heard)
//                Spike   4, 3, 2 > 1               three modulators on one carrier: metal
//                Branch  4 > 1, 2, 3               one modulator, three carriers: wide bells, organs
//                Loop    4 > 3 > 2 > 1 > 4         the carrier feeds back to the top: chaos (Feedback)
//                Sub     4 > 3 > 2, 1 alone        an FM stack over a clean sub (op 1)
//                Bells   4 > 3, 1, 2 alone         a modulated bell with two plain partials
//   Operators  each: Ratio (a list, harmonic ones and inharmonic ones marked ~), Level (how hard it
//              modulates, or how loud it is when heard), Decay (its own envelope: from full at the
//              note's start down to nothing; at the top it holds) and Shape (Sine, Half, Abs, Pulse,
//              Square, Saw, Noise: the OPL-style shapes and pitched noise, for grit).
//   Index      one control over every modulator (the brightness of the whole sound), Vel>Index
//              (harder notes brighter), Feedback (op 4 on itself; in Loop: op 1 back into op 4),
//              Detune (the operators pulled a few cents apart: beating, gnarl), Punch (a pitch drop
//              at the start of each note, for kicks, zaps and plucks).
//   Destroy    Fold (a sine wavefolder), Drive (asymmetric: even harmonics), Crush (fewer samples
//              and fewer bits, after the filter).
//   Filter     a state-variable filter (off, low, band, high pass) with its own envelope.
// Clean where it should be: each modulator's depth is held under what would fold back past the top
// of the spectrum (the Carson bandwidth for its pitch), so high notes stay clean, and the shapes
// with corners (Square, Saw, Noise) or Fold and Crush are the ways to ask for grit.
// Cheap: one shared 1024-point sine table, integer phases, the envelopes and limits worked out every
// 16 samples. The voice is mono up to the pan (the chorus and the reverb give the width).
// MIT License, part of GibGob OS.

#pragma once

#include "monkeep/monkeep_dsp.h"
#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <stdint.h>

namespace manf
{

using morph::clampf;
using morph::finiteBits;
using morph::kInvSampleRate;
using morph::kSampleRate;
using morph::pow2;

static constexpr int kControl = 16;
static constexpr int kOps = 4;

// ---------------------------------------------------------------- lists

enum Algorithm : uint8_t
{
    kAlgStack = 0,
    kAlgY,
    kAlgPairs,
    kAlgSpike,
    kAlgBranch,
    kAlgLoop,
    kAlgSub,
    kAlgBells,
    kAlgCount
};
inline const char* const* algorithmNames()
{
    static const char* const n[kAlgCount] = { "Stack", "Y", "Pairs", "Spike", "Branch", "Loop", "Sub", "Bells" };
    return n;
}

// who modulates whom: route[a][i] = the operators (bit j) whose output goes into operator i's phase;
// carrier[a] = the operators heard (bit i). Operator 0 is op 1 ... 3 is op 4.
struct Routing
{
    uint8_t into[kOps];
    uint8_t carriers;
};
inline const Routing& routing(int a)
{
    static const Routing r[kAlgCount] = {
        { { 1u << 1, 1u << 2, 1u << 3, 0 }, 1u << 0 },                         // Stack
        { { 1u << 1, (1u << 2) | (1u << 3), 0, 0 }, 1u << 0 },                 // Y
        { { 1u << 1, 0, 1u << 3, 0 }, (1u << 0) | (1u << 2) },                 // Pairs
        { { (1u << 1) | (1u << 2) | (1u << 3), 0, 0, 0 }, 1u << 0 },           // Spike
        { { 1u << 3, 1u << 3, 1u << 3, 0 }, (1u << 0) | (1u << 1) | (1u << 2) }, // Branch
        { { 1u << 1, 1u << 2, 1u << 3, 0 }, 1u << 0 },                         // Loop (+ op 1 > op 4)
        { { 0, 1u << 2, 1u << 3, 0 }, (1u << 0) | (1u << 1) },                 // Sub
        { { 0, 0, 1u << 3, 0 }, (1u << 0) | (1u << 1) | (1u << 2) },           // Bells
    };
    return r[a < kAlgCount ? a : 0];
}

// the ratios, low to high (+/- walks through them); "~": inharmonic (metal, bells, clangs)
static constexpr int kRatioCount = 32;
struct Ratio
{
    float value;
    const char* name;
};
inline const Ratio* ratios()
{
    static const Ratio r[kRatioCount] = {
        { 0.25f, "x0.25" }, { 0.5f, "x0.5" },   { 0.71f, "x0.71~" }, { 1.0f, "x1" },     { 1.41f, "x1.41~" },
        { 1.5f, "x1.5" },   { 1.73f, "x1.73~" }, { 2.0f, "x2" },     { 2.24f, "x2.24~" }, { 2.5f, "x2.5" },
        { 2.72f, "x2.72~" }, { 3.0f, "x3" },    { 3.14f, "x3.14~" }, { 3.5f, "x3.5" },   { 4.0f, "x4" },
        { 4.24f, "x4.24~" }, { 5.0f, "x5" },    { 5.19f, "x5.19~" }, { 6.0f, "x6" },     { 6.28f, "x6.28~" },
        { 7.0f, "x7" },     { 7.13f, "x7.13~" }, { 8.0f, "x8" },     { 9.0f, "x9" },     { 9.42f, "x9.42~" },
        { 10.0f, "x10" },   { 11.0f, "x11" },   { 12.0f, "x12" },    { 13.0f, "x13" },   { 14.0f, "x14" },
        { 15.0f, "x15" },   { 16.0f, "x16" },
    };
    return r;
}
static constexpr int kRatioOne = 3; // x1

enum Shape : uint8_t
{
    kShapeSine = 0,
    kShapeHalf,   // the top half of a sine (OPL)
    kShapeAbs,    // both halves up (OPL): an octave of brightness
    kShapePulse,  // quarter sines, gaps between (OPL): hollow, nasal
    kShapeSquare, // a sine pushed into a square: buzz
    kShapeSaw,    // a plain ramp: rasp (aliases: grit)
    kShapeNoise,  // a random step at every cycle: pitched noise
    kShapeCount
};
inline const char* const* shapeNames()
{
    static const char* const n[kShapeCount] = { "Sine", "Half", "Abs", "Pulse", "Square", "Saw", "Noise" };
    return n;
}

enum Dest : uint8_t
{
    kDestOff = 0,
    kDestPitch,
    kDestIndex,
    kDestFeedback,
    kDestFold,
    kDestCutoff,
    kDestDetune,
    kDestTremolo,
    kDestPan,
    kDestCount
};

enum FilterMode : uint8_t
{
    kFilterOff = 0,
    kFilterLow,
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

struct OpParams
{
    uint8_t ratio = kRatioOne;
    float level = 0.5f;
    float decay = 1.0f;  // seconds; at kDecayHold or more: holds
    uint8_t shape = kShapeSine;
};
static constexpr float kDecayHold = 9.9f;

struct Params
{
    // FM
    uint8_t algorithm = kAlgStack;
    float index = 0.5f;     // every modulator's depth (0..1)
    float feedback = 0.0f;  // op 4 on itself (Loop: op 1 into op 4)
    float detune = 0.0f;    // 0..1: up to 30 cents apart
    float velIndex = 0.4f;  // harder notes brighter
    float punch = 0.0f;     // semitones of the pitch drop at the start
    float punchTime = 0.05f;
    float tune = 0.0f, fine = 0.0f, glide = 0.0f;
    OpParams op[kOps];
    // destroy
    float fold = 0.0f, drive = 0.0f, crush = 0.0f;
    // filter
    uint8_t filterMode = kFilterLow;
    float cutoff = 6000.0f, reso = 0.15f, keyTrack = 0.5f;
    float filterEnv = 0.2f, filterAttack = 0.002f, filterDecay = 0.4f;
    // amp
    float attack = 0.002f, decay = 0.8f, sustain = 0.7f, release = 0.25f;
    float velocity = 0.6f, volume = 0.8f, pan = 0.0f;
    LfoParams lfo[2];
    // instrument effects (MONKEE P's tape and ensemble, MORPHANGUTAN's delay and reverb)
    float chorus = 0.15f, chorusRate = 0.6f, chorusDepth = 0.5f, tape = 0.0f, width = 0.7f;
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 7;
    float delayFeedback = 0.35f, delayMix = 0.2f;
    uint8_t reverbType = morph::kReverbPlate;
    float reverbDecay = 0.5f, reverbTone = 0.5f, reverbMix = 0.12f;

    Params()
    {
        // an init sound worth playing: a two-operator growl, op 2 an octave up and decaying
        op[0] = OpParams{ kRatioOne, 1.0f, kDecayHold, kShapeSine };
        op[1] = OpParams{ 7, 0.55f, 0.6f, kShapeSine }; // x2
        op[2] = OpParams{ kRatioOne, 0.0f, 0.5f, kShapeSine };
        op[3] = OpParams{ kRatioOne, 0.0f, 0.5f, kShapeSine };
        lfo[0] = LfoParams{ morph::kLfoSine, 0.3f, 0, morph::kLfoTrigFree, kDestOff, 0.0f };
        lfo[1] = LfoParams{ morph::kLfoTriangle, 5.0f, 0, morph::kLfoTrigFree, kDestOff, 0.0f };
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

// ---------------------------------------------------------------- the sine table

static constexpr int kTableBits = 10;
static constexpr int kTableLen = 1 << kTableBits;
struct SineTable
{
    static const float* get()
    {
        static float t[kTableLen + 1];
        static bool made = false;
        if (!made)
        {
            for (int i = 0; i <= kTableLen; ++i)
                t[i] = sinf(6.283185307f * (float)i / (float)kTableLen);
            made = true;
        }
        return t;
    }
};

// a phase offset (in turns, any size) as a 32-bit phase
inline uint32_t turnsToPhase(float turns)
{
    const float f = turns - (float)(int32_t)turns; // -1..1
    return (uint32_t)(int32_t)(f * 2147483648.0f) << 1;
}

// the output's safety: straight up to 0.8 (nothing added below), then a soft knee towards 1
inline float safety(float x)
{
    const float a = x < 0.0f ? -x : x;
    if (a <= 0.8f)
        return x;
    const float t = (a - 0.8f) * 5.0f;
    const float y = 0.8f + 0.2f * t / (1.0f + t);
    return x < 0.0f ? -y : y;
}

// the LFOs' shared phase in Free (every voice moves together)
struct SharedLfo
{
    static float* phase()
    {
        static float p[2] = { 0.0f, 0.0f };
        return p;
    }
};

// the deepest a modulator may go (turns) and the spread of Detune per operator
static constexpr float kMaxDepth = 2.2f; // about 14 radians at full Level and Index
static constexpr float kDetuneSpread[kOps] = { 0.0f, 1.0f, -1.0f, 1.8f };

// ---------------------------------------------------------------- a voice

class Voice
{
  public:
    void init(uint32_t seed)
    {
        table = SineTable::get();
        rng.state = seed * 2654435761u + 0x9E37u;
        if (!rng.state)
            rng.state = 1;
        for (int k = 0; k < 2; ++k)
            lfo[k].seed(seed * 2246822519u + 13u * (uint32_t)k + 7u);
        amp.restartFromZero = true;
        playing = false;
    }

    bool active() const { return playing; }

    void noteOn(const Params& p, float note, float velocity)
    {
        const bool wasPlaying = playing && amp.level > 0.001f;
        vel = clampf(velocity, 0.0f, 1.0f);
        const float prevNote = baseNote;
        baseNote = note;
        playing = true;
        gate = true;
        quietBlocks = 0;
        if (!wasPlaying)
        {
            // every note starts its operators at the same point: the attack is the same every time
            for (int i = 0; i < kOps; ++i)
            {
                ph[i] = 0;
                gain[i] = 0.0f;
                noise[i] = rng.bipolar();
            }
            fb0 = fb1 = 0.0f;
            out1 = 0.0f;
            svf.reset();
            dcX = dcY = 0.0f;
            holdCount = 0;
            held = 0.0f;
            glideNote = note;
        }
        else
            glideNote = p.glide <= 0.0005f ? note : prevNote;
        // the operators' envelopes start over (a retrigger re-strikes the brightness)
        for (int i = 0; i < kOps; ++i)
            opEnv[i] = 1.0f;
        punchEnv = 1.0f;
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
        if (!playing)
            return;
        float peak = 0.0f;
        for (int s = 0; s < n; s += kControl)
        {
            const int len = n - s < kControl ? n - s : kControl;
            control(p, pitchBend, tempo, len);
            peak = renderChunk(outL + s, outR + s, len, peak);
        }
        quietBlocks = peak < 0.00012f ? quietBlocks + 1 : 0;
        if (amp.stage == morph::Envelope::kIdle || (!gate && quietBlocks > 40))
            playing = false;
    }

    // tests: the depth each operator was given (turns) at the last block
    float depthOf(int i) const { return gainTarget[i]; }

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
        const float blockSec = (float)len * kInvSampleRate;

        // glide and the punch
        if (p.glide > 0.0005f)
        {
            const float c = 1.0f - monk::decayCoef(p.glide * 0.35f);
            for (int i = 0; i < len; ++i)
                glideNote += (baseNote - glideNote) * c;
        }
        else
            glideNote = baseNote;
        punchEnv *= pow2(-blockSec / clampf(p.punchTime, 0.003f, 2.0f) * 1.4427f);
        const float pitch = glideNote + p.tune + p.fine * 0.01f + pitchBend + mod[kDestPitch] * 12.0f +
                            p.punch * punchEnv;
        const float baseHz = 440.0f * pow2((pitch - 69.0f) * (1.0f / 12.0f));

        alg = p.algorithm < kAlgCount ? p.algorithm : 0;
        const Routing& r = routing(alg);
        carriers = r.carriers;
        for (int i = 0; i < kOps; ++i)
            into[i] = r.into[i];
        const float det = clampf(p.detune + mod[kDestDetune], 0.0f, 1.0f);
        const float index = clampf(p.index + mod[kDestIndex] * 0.5f, 0.0f, 1.0f) *
                            (1.0f - p.velIndex + p.velIndex * vel * 1.25f);
        int heard = 0;
        float hz[kOps];
        for (int i = 0; i < kOps; ++i)
        {
            const OpParams& o = p.op[i];
            const float ratio = ratios()[o.ratio < kRatioCount ? o.ratio : kRatioOne].value;
            hz[i] = baseHz * ratio * pow2(det * det * 30.0f * kDetuneSpread[i] * (1.0f / 1200.0f));
            inc[i] = (uint32_t)(clampf(hz[i] * kInvSampleRate, 0.0f, 0.49f) * 4294967296.0f);
            shape[i] = o.shape < kShapeCount ? o.shape : 0;
            // its envelope: down from 1 (time constant = Decay), or held
            if (o.decay < kDecayHold)
                opEnv[i] *= pow2(-blockSec / clampf(o.decay, 0.004f, 20.0f) * 1.4427f);
            if ((carriers >> i) & 1)
            {
                heard++;
                gainTarget[i] = o.level * opEnv[i];
            }
            else
                gainTarget[i] = 0.0f; // filled below, once the carriers' pitches are known
        }
        // a modulator's depth: Level squared (fine control low down) x Index, held under what folds
        // back: the sidebands reach about (depth*2pi + 1) x its frequency above what it modulates
        for (int i = 0; i < kOps; ++i)
        {
            if ((carriers >> i) & 1)
                continue;
            const OpParams& o = p.op[i];
            float depth = o.level * o.level * kMaxDepth * index * opEnv[i];
            // the highest pitch it lands on: the operators it feeds (the carriers among them)
            float top = 0.0f;
            for (int j = 0; j < kOps; ++j)
                if ((into[j] >> i) & 1)
                    top = hz[j] > top ? hz[j] : top;
            if (top < hz[i])
                top = hz[i];
            const float room = (0.42f * kSampleRate - top) / (hz[i] > 1.0f ? hz[i] : 1.0f); // in sidebands
            const float limit = room > 1.0f ? (room - 1.0f) * (1.0f / 6.2832f) : 0.0f;
            // a little past it still where there is room (it bites), none where there is not
            if (shape[i] == kShapeSine && depth > limit)
                depth = limit + (depth - limit) * 0.15f * clampf(room - 1.0f, 0.0f, 1.0f);
            gainTarget[i] = depth;
        }
        // feedback (op 4 on itself, or Loop: op 1 into op 4), in turns, held back at high notes
        const float fbAmt = clampf(p.feedback + mod[kDestFeedback] * 0.5f, 0.0f, 1.0f);
        const float fbHz = alg == kAlgLoop ? hz[0] : hz[3];
        const float fbRoom = clampf(2500.0f / (fbHz > 50.0f ? fbHz : 50.0f), 0.2f, 1.0f);
        fbTarget = fbAmt * fbAmt * (alg == kAlgLoop ? 0.9f : 0.6f) * (0.5f + 0.5f * fbRoom);
        // the carriers' sum, equally loud for 1..3 of them
        carrierNorm = heard > 1 ? 1.0f / sqrtf((float)heard) : 1.0f;
        punchEnv = punchEnv < 1e-5f ? 0.0f : punchEnv;

        // destroy
        foldGain = clampf(p.fold + mod[kDestFold] * 0.5f, 0.0f, 1.0f);
        folding = foldGain > 0.001f;
        foldGain = 1.0f + foldGain * foldGain * 7.0f;
        driving = p.drive > 0.001f;
        driveIn = 1.0f + p.drive * p.drive * 9.0f;
        driveBias = p.drive * 0.35f;
        driveNorm = 1.0f / (morph::softClip(driveIn * 0.6f + driveBias) - morph::softClip(driveBias));
        const float c = clampf(p.crush, 0.0f, 1.0f);
        crushing = c > 0.001f;
        holdLen = 1 + (int)(c * c * 23.0f);                      // up to 1/24 of the rate
        crushSteps = c < 0.5f ? 4096.0f : 4096.0f * pow2(-(c - 0.5f) * 18.0f); // down to ~4 levels
        // the filter
        mode = p.filterMode < kFilterModeCount ? p.filterMode : kFilterLow;
        if (mode != kFilterOff)
        {
            const float key = glideNote - 60.0f;
            float cutoff = p.cutoff * pow2(p.keyTrack * key * (1.0f / 12.0f) + p.filterEnv * fe * 5.0f +
                                           mod[kDestCutoff] * 3.0f + (vel - 0.7f) * p.velocity * 1.5f);
            cutoff = clampf(cutoff, 25.0f, 19000.0f);
            svf.setup(morph::prewarp(cutoff), 2.0f - 1.9f * clampf(p.reso, 0.0f, 1.0f));
        }
        // amp and pan
        float g = (1.0f - p.velocity) + p.velocity * vel * (0.4f + 0.6f * vel);
        g *= p.volume * 1.1f * clampf(1.0f + mod[kDestTremolo], 0.0f, 2.0f);
        gainStepOut = (g - gainOut) / (float)len;
        const float pan = clampf(p.pan + mod[kDestPan], -1.0f, 1.0f);
        panLT = sqrtf(0.5f * (1.0f - pan));
        panRT = sqrtf(0.5f * (1.0f + pan));
        const float inv = 1.0f / (float)len;
        for (int i = 0; i < kOps; ++i)
            gainStep[i] = (gainTarget[i] - gain[i]) * inv;
        fbStep = (fbTarget - fbNow) * inv;
    }

    // one operator: its shape at phase ph
    inline float op(int i, uint32_t phase)
    {
        const uint32_t idx = phase >> (32 - kTableBits);
        const float fr = (float)((phase >> (32 - kTableBits - 16)) & 0xFFFF) * (1.0f / 65536.0f);
        switch (shape[i])
        {
            default:
            case kShapeSine: break;
            case kShapeHalf:
                if (phase & 0x80000000u)
                    return 0.0f;
                break;
            case kShapeAbs:
            {
                const uint32_t p2 = phase << 1; // two humps a cycle
                const uint32_t j = p2 >> (32 - kTableBits + 1);
                const float f2 = (float)((p2 >> (32 - kTableBits - 15)) & 0xFFFF) * (1.0f / 65536.0f);
                return table[j] + (table[j + 1] - table[j]) * f2;
            }
            case kShapePulse:
                if (phase & 0x40000000u)
                    return 0.0f;
                break;
            case kShapeSquare:
            {
                const float s = table[idx] + (table[idx + 1] - table[idx]) * fr;
                return clampf(s * 3.0f, -1.0f, 1.0f);
            }
            case kShapeSaw: return (float)(int32_t)phase * (1.0f / 2147483648.0f);
            case kShapeNoise: return noise[i];
        }
        const float s = table[idx] + (table[idx + 1] - table[idx]) * fr;
        return shape[i] == kShapePulse ? (s < 0.0f ? -s : s) : s;
    }

    inline void advance(int i)
    {
        const uint32_t before = ph[i];
        ph[i] += inc[i];
        if (shape[i] == kShapeNoise && ph[i] < before)
            noise[i] = rng.bipolar();
    }

    float renderChunk(float* l, float* r, int len, float peak)
    {
        for (int s = 0; s < len; ++s)
        {
            float o[kOps];
            for (int i = 0; i < kOps; ++i)
                gain[i] += gainStep[i];
            fbNow += fbStep;
            // op 4 first (its feedback), then down the chain: each one hears those above it
            const float fbIn = alg == kAlgLoop ? out1 : (fb0 + fb1) * 0.5f;
            o[3] = op(3, ph[3] + turnsToPhase(fbIn * fbNow));
            fb1 = fb0;
            fb0 = o[3];
            o[3] *= gain[3];
            for (int i = 2; i >= 0; --i)
            {
                float pm = 0.0f;
                const uint8_t m = into[i];
                if (m)
                {
                    for (int j = i + 1; j < kOps; ++j)
                        if ((m >> j) & 1)
                            pm += o[j];
                    o[i] = op(i, ph[i] + turnsToPhase(pm)) * gain[i];
                }
                else
                    o[i] = op(i, ph[i]) * gain[i];
            }
            for (int i = 0; i < kOps; ++i)
                advance(i);
            float x = 0.0f;
            for (int i = 0; i < kOps; ++i)
                if ((carriers >> i) & 1)
                    x += o[i];
            out1 = o[0] / (gain[0] > 0.05f ? gain[0] : 0.05f); // op 1's own swing (Loop)
            x *= carrierNorm;
            // destroy
            if (folding)
                x = morph::sinTurns(x * foldGain * 0.25f);
            if (driving)
                x = (morph::softClip(x * driveIn * 0.6f + driveBias) - morph::softClip(driveBias)) * driveNorm;
            // the DC the shapes and the drive leave (about 8 Hz)
            const float y = x - dcX + 0.9988f * dcY;
            dcX = x;
            dcY = y;
            x = y;
            // filter
            if (mode != kFilterOff)
            {
                float lo, bp, hp;
                svf.process(x, lo, bp, hp);
                x = mode == kFilterLow ? lo : (mode == kFilterBand ? bp : hp);
            }
            // crush: fewer samples, fewer bits
            if (crushing)
            {
                if (--holdCount <= 0)
                {
                    holdCount = holdLen;
                    held = (float)(int32_t)(x * crushSteps) / crushSteps;
                }
                x = held;
            }
            const float a = amp.process();
            gainOut += gainStepOut;
            x = safety(x * a * gainOut);
            l[s] += x * panLT;
            r[s] += x * panRT;
            const float m = x < 0.0f ? -x : x;
            if (m > peak)
                peak = m;
        }
        if (!finiteBits(svf.ic1) || !finiteBits(svf.ic2) || !finiteBits(dcY))
        {
            svf.reset();
            dcX = dcY = 0.0f;
            fb0 = fb1 = out1 = 0.0f;
        }
        return peak;
    }

    const float* table = nullptr;
    morph::Rng rng;
    morph::Lfo lfo[2];
    morph::Envelope amp, fenv;
    morph::Svf svf;
    uint32_t ph[kOps] = {}, inc[kOps] = {};
    float gain[kOps] = {}, gainTarget[kOps] = {}, gainStep[kOps] = {}, opEnv[kOps] = {};
    float noise[kOps] = {};
    uint8_t shape[kOps] = {}, into[kOps] = {}, carriers = 1, alg = 0, mode = kFilterLow;
    float fb0 = 0.0f, fb1 = 0.0f, out1 = 0.0f, fbNow = 0.0f, fbTarget = 0.0f, fbStep = 0.0f;
    float carrierNorm = 1.0f, punchEnv = 0.0f;
    float foldGain = 1.0f, driveIn = 1.0f, driveBias = 0.0f, driveNorm = 1.0f;
    float crushSteps = 4096.0f, held = 0.0f;
    int holdLen = 1, holdCount = 0;
    float dcX = 0.0f, dcY = 0.0f;
    float gainOut = 0.0f, gainStepOut = 0.0f, panLT = 0.707f, panRT = 0.707f;
    float vel = 0.8f, baseNote = 60.0f, glideNote = 60.0f;
    int quietBlocks = 0;
    bool gate = false, playing = false, folding = false, driving = false, crushing = false;
};

} // namespace manf
