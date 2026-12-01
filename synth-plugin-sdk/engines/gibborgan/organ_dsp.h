// GIBBORGAN - GibGob OS organ for classic 90s house chords.
// The DSP core: used by the plugin (gibborgan.cpp) and by the WAV previews and tests on the
// computer, so what you hear in a preview is what the Mini plays.
//
// A voice, per note:
//   drawbars  seven sine partials at the organ's footages (16' 8' 5 1/3' 4' 2 2/3' 2' 1'), all from
//             one phase so they stay locked like tonewheels; partials above 15 kHz are left out
//   buzz      the "Shape": a band-limited square at 8' blended in, the bright reedy edge of the
//             90s workstation organs the house records used
//   detune    a second, slightly sharp 8' + 4' pair: a fatter, chorused chord
//   perc      the 2nd or 3rd harmonic struck at the start and fading (the organ's percussion)
//   click     the key contact: a few milliseconds of bright noise
//   envelope  the house stab: a fast attack, a quick drop to a lower sustain, a short release
//   filter    a 12 dB low-pass with its own envelope (the stab's "pluck"), key tracking, velocity
//   drive     a warm saturation before the filter
// The instrument (all voices together): the rotary speaker (horn and drum, slow / fast with the
// motor's ramp), chorus, then MORPHANGUTAN's delay and reverb (morph::Fx).
// MIT License, part of GibGob OS.

#pragma once

#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace organ
{

using morph::absf;
using morph::clampf;
using morph::finiteBits;
using morph::kInvSampleRate;
using morph::kSampleRate;
using morph::pow2;
using morph::sinTurns;

constexpr int kBars = 7;
// the drawbars' partials as multiples of the 16' (sub) phase: 16' 8' 5 1/3' 4' 2 2/3' 2' 1'
constexpr int kBarMult[kBars] = { 1, 2, 3, 4, 6, 8, 16 };

enum PercHarm : uint8_t
{
    kPerc2nd = 0,
    kPerc3rd,
    kPercHarmCount
};

enum RotorSpeed : uint8_t
{
    kRotorSlow = 0,
    kRotorFast,
    kRotorStop,
    kRotorSpeedCount
};

// what an LFO moves (one destination each)
enum LfoDest : uint8_t
{
    kLfoToOff = 0,
    kLfoToPitch,
    kLfoToCutoff,
    kLfoToReso,
    kLfoToDrive,
    kLfoToBuzz,
    kLfoToDetune,
    kLfoToPerc,
    kLfoToVibrato,
    kLfoToVolume,
    kLfoToPan,
    kLfoDestCount
};

struct OrganLfo
{
    uint8_t shape = morph::kLfoSine;
    float rateHz = 2.0f;
    uint8_t sync = 0;      // morph::kLfoSyncBeats index, 0 = free
    uint8_t trig = morph::kLfoTrigFree; // Free / Retrig (restart on every note) / Hold
    uint8_t dest = kLfoToOff;
    float amount = 0.3f;   // -1..1
    bool on() const { return dest != kLfoToOff && dest < kLfoDestCount && (amount > 0.001f || amount < -0.001f); }
};

struct Params
{
    // Drawbars (0..1, shown 0..8): the bright house organ, 00 8640 532
    float bar[kBars] = { 0.0f, 1.0f, 0.75f, 0.5f, 0.0f, 0.375f, 0.25f };
    float shape = 0.55f;  // the square buzz at 8'
    float detune = 0.3f;  // the second, sharp 8' + 4'
    float tune = 0.0f;    // semitones
    float fine = 0.0f;    // cents
    // Percussion / click
    float perc = 0.45f;
    float percDecay = 0.25f; // 0 fast .. 1 slow
    uint8_t percHarm = kPerc3rd;
    float click = 0.3f;
    // Filter
    float cutoff = 5200.0f; // Hz
    float reso = 0.15f;
    float keyTrack = 0.5f;
    float velBright = 0.4f;
    float drive = 0.25f;
    // the filter's envelope (the pluck)
    float fAttack = 0.001f;
    float fDecay = 0.28f;
    float fSustain = 0.2f;
    float fRelease = 0.2f;
    float fEnvAmt = 0.45f; // up to 5 octaves above the cutoff
    // Amp: the house stab
    float attack = 0.002f;
    float decay = 0.45f;
    float sustain = 0.5f;
    float release = 0.12f;
    float velToAmp = 0.35f;
    float volume = 0.8f;
    float pan = 0.0f;
    // Rotary speaker
    float rotary = 0.35f; // how much of the speaker you hear
    uint8_t rotorSpeed = kRotorSlow;
    float slowRate = 0.8f; // Hz (the horn)
    float fastRate = 6.6f;
    float ramp = 1.2f;   // seconds the motor takes to change speed
    float vibDepth = 0.0f; // cents x 30
    float vibRate = 6.0f;
    // Chorus
    float chorusMix = 0.2f;
    float chorusRate = 0.6f;
    float chorusDepth = 0.45f;
    // delay / reverb (as MORPHANGUTAN): a plate, the church
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 5;
    float delayFeedback = 0.3f;
    float delayMix = 0.2f;
    uint8_t reverbType = morph::kReverbPlate;
    float reverbDecay = 0.6f;
    float reverbTone = 0.5f;
    float reverbMix = 0.2f;
    // the two LFOs (off until a destination is picked)
    OrganLfo lfo[2] = { OrganLfo{}, OrganLfo{ morph::kLfoTriangle, 0.3f, 0, false, kLfoToOff, 0.3f } };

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
    bool wantsModFx() const { return rotary > 0.001f || chorusMix > 0.001f; }
    bool wantsSpaceFx() const { return delayType != morph::kDelayOff || reverbType != morph::kReverbOff; }
};

inline float warmSat(float x)
{
    return x / sqrtf(1.0f + x * x);
}

// exp(-1 / (seconds * sr))
inline float decayCoef(float seconds)
{
    if (seconds < 0.0005f)
        seconds = 0.0005f;
    const float x = kInvSampleRate / seconds;
    return x < 0.05f ? 1.0f - x + 0.5f * x * x : pow2(-x * 1.4426950f);
}

// an ADSR: linear attack, exponential decay and release (reaches its targets)
struct Adsr
{
    enum Stage : uint8_t
    {
        kIdle = 0,
        kAttack,
        kDecay,
        kRelease
    };
    float out = 0.0f;
    uint8_t stage = kIdle;
    float attackStep = 1.0f, decayCoef_ = 1.0f, releaseCoef = 1.0f, sustain = 1.0f;

    void start(float a, float d, float s, float r, bool fromZero)
    {
        if (fromZero)
            out = 0.0f;
        attackStep = kInvSampleRate / (a < 0.0005f ? 0.0005f : a);
        decayCoef_ = decayCoef(d * 0.4f + 0.0005f);
        sustain = clampf(s, 0.0f, 1.0f);
        releaseCoef = decayCoef(r * 0.4f + 0.0005f);
        stage = kAttack;
    }
    void release(float r)
    {
        if (stage == kIdle)
            return;
        releaseCoef = decayCoef(r * 0.4f + 0.0005f);
        stage = kRelease;
    }
    float next()
    {
        switch (stage)
        {
            case kAttack:
                out += attackStep;
                if (out >= 1.0f)
                {
                    out = 1.0f;
                    stage = kDecay;
                }
                break;
            case kDecay: out = sustain + (out - sustain) * decayCoef_; break;
            case kRelease:
                out *= releaseCoef;
                if (out < 0.00002f)
                {
                    out = 0.0f;
                    stage = kIdle;
                }
                break;
            default: break;
        }
        return out;
    }
};

// moves one value of the copy `m` by x (the LFO's -1..1 times its amount); pitch comes back in semitones
inline float applyLfo(Params& m, uint8_t dest, float x)
{
    switch (dest)
    {
        case kLfoToPitch: return x * 12.0f;
        case kLfoToCutoff: m.cutoff = clampf(m.cutoff * pow2(x * 4.0f), 60.0f, 18000.0f); break;
        case kLfoToReso: m.reso = clampf(m.reso + x, 0.0f, 1.0f); break;
        case kLfoToDrive: m.drive = clampf(m.drive + x, 0.0f, 1.0f); break;
        case kLfoToBuzz: m.shape = clampf(m.shape + x, 0.0f, 1.0f); break;
        case kLfoToDetune: m.detune = clampf(m.detune + x, 0.0f, 1.0f); break;
        case kLfoToPerc: m.perc = clampf(m.perc + x, 0.0f, 1.0f); break;
        case kLfoToVibrato: m.vibDepth = clampf(m.vibDepth + x, 0.0f, 1.0f); break;
        case kLfoToVolume: m.volume = clampf(m.volume * (1.0f + x), 0.0f, 1.5f); break;
        case kLfoToPan: m.pan = clampf(m.pan + x, -1.0f, 1.0f); break;
        default: break;
    }
    return 0.0f;
}

class Voice
{
  public:
    void init(uint32_t seed)
    {
        rng.state = 0x9E3779B9u ^ (seed * 2654435761u);
        if (rng.state == 0)
            rng.state = 1;
        lfo[0].seed(seed * 7919u + 3u);
        lfo[1].seed(seed * 104729u + 5u);
        reset();
    }

    void reset()
    {
        amp = Adsr();
        fenv = Adsr();
        ph = ph2 = vibPh = 0.0f;
        percEnv = clickEnv = 0.0f;
        s1 = s2 = 0.0f;
        clickLp = clickHp = 0.0f;
        dcX = dcY = 0.0f;
        playing = false;
    }

    void noteOn(const Params& p, float note, float velocity)
    {
        const bool wasPlaying = playing && amp.out > 0.001f;
        noteNum = note;
        vel = clampf(velocity, 0.0f, 1.0f);
        const float semis = note - 69.0f + p.tune + p.fine * 0.01f;
        f0 = 440.0f * pow2(semis * (1.0f / 12.0f));
        if (!wasPlaying)
        {
            // the tonewheels turn all the time: a random start, no click of a reset phase
            ph = rng.unipolar();
            ph2 = rng.unipolar();
            s1 = s2 = 0.0f;
            dcX = dcY = 0.0f;
        }
        for (int l = 0; l < 2; ++l)
            lfo[l].noteOn(p.lfo[l].trig);
        amp.start(p.attack, p.decay, p.sustain, p.release, !wasPlaying);
        fenv.start(p.fAttack, p.fDecay, p.fSustain, p.fRelease, true);
        percEnv = 1.0f;
        percCoef = decayCoef(0.08f + 0.9f * clampf(p.percDecay, 0.0f, 1.0f));
        clickEnv = clampf(p.click, 0.0f, 1.0f) * (0.5f + 0.5f * vel);
        clickCoef = decayCoef(0.0035f);
        playing = true;
    }

    void noteOff(const Params& p)
    {
        if (!playing)
            return;
        amp.release(p.release);
        fenv.release(p.fRelease);
    }

    bool active() const { return playing; }

    // render() with the LFOs: in pieces of 32 samples, each with the LFOs' values
    // (no LFO on: render() as it is, nothing copied)
    void renderModulated(const Params& p, float pitchBend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        if (!p.lfo[0].on() && !p.lfo[1].on())
        {
            render(p, pitchBend, outL, outR, n);
            return;
        }
        Params m = p;
        for (int at = 0; at < n && playing; at += 32)
        {
            const int len = n - at < 32 ? n - at : 32;
            float semis = 0.0f;
            for (int l = 0; l < 2; ++l)
            {
                const OrganLfo& o = p.lfo[l];
                morph::LfoParams lp;
                lp.shape = o.shape;
                lp.rateHz = o.rateHz;
                lp.sync = o.sync;
                lp.trig = o.trig;
                lfoNow[l] = lfo[l].advance(lp, tempo, 0.0f, len);
                if (o.on())
                {
                    // the copy's value back to the patch's, then moved
                    switch (o.dest)
                    {
                        case kLfoToCutoff: m.cutoff = p.cutoff; break;
                        case kLfoToReso: m.reso = p.reso; break;
                        case kLfoToDrive: m.drive = p.drive; break;
                        case kLfoToBuzz: m.shape = p.shape; break;
                        case kLfoToDetune: m.detune = p.detune; break;
                        case kLfoToPerc: m.perc = p.perc; break;
                        case kLfoToVibrato: m.vibDepth = p.vibDepth; break;
                        case kLfoToVolume: m.volume = p.volume; break;
                        case kLfoToPan: m.pan = p.pan; break;
                        default: break;
                    }
                }
            }
            // (two LFOs on one value add up: reset all first, then apply both)
            for (int l = 0; l < 2; ++l)
                if (p.lfo[l].on())
                    semis += applyLfo(m, p.lfo[l].dest, lfoNow[l] * p.lfo[l].amount);
            render(m, pitchBend + semis, outL + at, outR + at, len);
        }
    }

    // adds this voice to outL / outR (does not clear them)
    void render(const Params& p, float pitchBend, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        const float bendMul = pow2(pitchBend * (1.0f / 12.0f));
        const float fSub = f0 * 0.5f * bendMul; // the 16' (one octave below the key)
        const float dSub = fSub * kInvSampleRate;
        const float dDet = dSub * (1.0f + 0.0045f * clampf(p.detune, 0.0f, 1.0f) + 0.0012f); // ~3..11 cents sharp
        // the drawbars that fit under 15 kHz, and how loud the whole is
        float bar[kBars];
        float total = 0.0f;
        for (int k = 0; k < kBars; ++k)
        {
            bar[k] = fSub * (float)kBarMult[k] < 15000.0f ? clampf(p.bar[k], 0.0f, 1.0f) : 0.0f;
            total += bar[k];
        }
        const float shape = clampf(p.shape, 0.0f, 1.0f) * (f0 < 7000.0f ? 1.0f : 0.0f);
        const float det = clampf(p.detune, 0.0f, 1.0f) * 0.55f;
        total += shape * 0.8f + det * 1.2f;
        // more drawbars: louder, as on an organ, but gently (a full registration must not clip)
        const float norm = 1.0f / (0.6f + 0.55f * total);
        const int percMult = p.percHarm == kPerc2nd ? 4 : 6; // 4' or 2 2/3' (of the sub phase)
        const float percAmt = fSub * (float)percMult < 15000.0f ? clampf(p.perc, 0.0f, 1.0f) * 0.9f : 0.0f;
        const float vibCents = clampf(p.vibDepth, 0.0f, 1.0f) * 30.0f;
        const float vibInc = p.vibRate * kInvSampleRate;
        // the filter (its cutoff follows the envelope, updated every 16 samples)
        const float keyMul = pow2(clampf(p.keyTrack, 0.0f, 1.0f) * (noteNum - 60.0f) * (1.0f / 12.0f));
        const float velMul = 1.0f - clampf(p.velBright, 0.0f, 1.0f) * (1.0f - vel) * 0.8f;
        const float baseCut = clampf(p.cutoff, 60.0f, 18000.0f) * keyMul * velMul;
        const float envOct = clampf(p.fEnvAmt, -1.0f, 1.0f) * 5.0f;
        const float k = 2.0f - 1.94f * clampf(p.reso, 0.0f, 1.0f); // damping: 2 (none) .. 0.06 (ringing)
        const float driveAmt = clampf(p.drive, 0.0f, 1.0f);
        const float driveIn = 1.0f + driveAmt * 3.0f;
        const float driveOut = 1.0f / warmSat(driveIn);
        const float level = p.volume * (1.0f - p.velToAmp + p.velToAmp * (0.2f + 0.8f * vel)) * 0.32f;
        const float panPos = clampf(p.pan, -1.0f, 1.0f);
        const float gL = sinTurns(0.125f * (1.0f - panPos) + 0.25f) * 1.4142135f;
        const float gR = sinTurns(0.125f * (1.0f + panPos)) * 1.4142135f;
        const float clickG = 1.0f - pow2(-6.2831853f * 6000.0f * kInvSampleRate * 1.4426950f);
        const float clickHpG = 1.0f - pow2(-6.2831853f * 1500.0f * kInvSampleRate * 1.4426950f);
        const float d8 = dSub * 2.0f; // the 8' phase step (for the band-limited square)

        float g = 0.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            if ((i & 15) == 0)
            {
                // the filter's coefficients for the next 16 samples (TPT state variable)
                const float cut = clampf(baseCut * pow2(envOct * fenv.out), 40.0f, 18000.0f);
                g = morph::prewarp(cut);
                a1 = 1.0f / (1.0f + g * (g + k));
                a2 = g * a1;
                a3 = g * a2;
            }
            const float env = amp.next();
            fenv.next();
            percEnv *= percCoef;
            clickEnv *= clickCoef;

            float vib = 1.0f;
            if (vibCents > 0.01f)
            {
                vibPh += vibInc;
                if (vibPh >= 1.0f)
                    vibPh -= 1.0f;
                vib = 1.0f + sinTurns(vibPh) * vibCents * 0.000577623f;
            }
            ph += dSub * vib;
            if (ph >= 1.0f)
                ph -= 1.0f;
            ph2 += dDet * vib;
            if (ph2 >= 1.0f)
                ph2 -= 1.0f;

            // the drawbars, all from the one phase: sin and cos of the 16', the others by the angle
            // formulas (two sines a sample instead of seven; exact, nothing builds up)
            const float hs1 = sinTurns(ph), hc1 = sinTurns(ph + 0.25f);
            const float hs2 = 2.0f * hs1 * hc1, hc2 = 1.0f - 2.0f * hs1 * hs1;
            const float hs3 = hs2 * hc1 + hc2 * hs1, hc3 = hc2 * hc1 - hs2 * hs1;
            const float hs4 = 2.0f * hs2 * hc2, hc4 = 1.0f - 2.0f * hs2 * hs2;
            const float hs6 = 2.0f * hs3 * hc3;
            const float hs8 = 2.0f * hs4 * hc4, hc8 = 1.0f - 2.0f * hs4 * hs4;
            const float hs16 = 2.0f * hs8 * hc8;
            float x = bar[0] * hs1 + bar[1] * hs2 + bar[2] * hs3 + bar[3] * hs4 + bar[4] * hs6 + bar[5] * hs8 + bar[6] * hs16;
            // the buzz: a band-limited square at 8'
            if (shape > 0.0001f)
            {
                float t8 = ph * 2.0f;
                t8 -= (float)(int)t8;
                float sq = t8 < 0.5f ? 1.0f : -1.0f;
                sq += morph::polyBlep(t8, d8);
                float t8h = t8 + 0.5f;
                if (t8h >= 1.0f)
                    t8h -= 1.0f;
                sq -= morph::polyBlep(t8h, d8);
                x += sq * shape * 0.55f;
            }
            // the second, sharp 8' and 4' (one sine and cosine, the 4' from them)
            if (det > 0.0001f)
            {
                const float d2s = sinTurns(ph2 * 2.0f), d2c = sinTurns(ph2 * 2.0f + 0.25f);
                x += (d2s * 0.8f + 2.0f * d2s * d2c * 0.4f) * det;
            }
            x *= norm * env;
            // the percussion: struck, then fading (on top of the envelope's own drop)
            if (percEnv > 1e-5f && percAmt > 0.0f)
                x += (percMult == 4 ? hs4 : hs6) * percAmt * percEnv * (env > 0.0f ? 1.0f : 0.0f) * 0.6f;
            // the key click: bright noise for a few milliseconds
            if (clickEnv > 1e-5f)
            {
                const float nz = rng.bipolar();
                clickLp += (nz - clickLp) * clickG;
                clickHp += (clickLp - clickHp) * clickHpG;
                x += (clickLp - clickHp) * clickEnv * 0.9f;
            }
            if (driveAmt > 0.001f)
                x = warmSat(x * driveIn) * driveOut;
            // 12 dB low-pass
            const float v3 = x - s2;
            const float v1 = a1 * s1 + a2 * v3;
            const float v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            float y = v2;
            // take any offset out (~20 Hz)
            const float hp = y - dcX + 0.997f * dcY;
            dcX = y;
            dcY = hp;
            y = hp * level;
            outL[i] += y * gL;
            outR[i] += y * gR;
        }
        // broken numbers: start over quietly instead of poisoning the mix
        if (!finiteBits(s1) || !finiteBits(s2) || !finiteBits(ph) || !finiteBits(dcY) || !finiteBits(clickLp))
        {
            reset();
            return;
        }
        if (amp.stage == Adsr::kIdle && clickEnv < 1e-4f)
            playing = false;
    }

    float level() const { return amp.out; }

  private:
    morph::Rng rng;
    bool playing = false;
    float noteNum = 60.0f, vel = 1.0f, f0 = 261.6f;
    float ph = 0.0f, ph2 = 0.0f, vibPh = 0.0f;
    morph::Lfo lfo[2];
    float lfoNow[2] = { 0.0f, 0.0f };
    Adsr amp, fenv;
    float percEnv = 0.0f, percCoef = 1.0f;
    float clickEnv = 0.0f, clickCoef = 1.0f, clickLp = 0.0f, clickHp = 0.0f;
    float s1 = 0.0f, s2 = 0.0f;
    float dcX = 0.0f, dcY = 0.0f;
};

// ------------------------------------------------------------------ the instrument's own effects

// the rotary speaker and the chorus on the mix of all voices (before delay / reverb)
class ModFx
{
  public:
    static constexpr int kChorusSize = 2048; // samples per side (46 ms)
    static constexpr int kRotorSize = 512;   // samples per side (11 ms): the horn's doppler
    static constexpr int kMemoryBytes = (kChorusSize + kRotorSize) * 2 * (int)sizeof(float);

    void attach(void* mem)
    {
        buf = (float*)mem;
        if (buf != nullptr)
            memset(buf, 0, kMemoryBytes);
        rot = buf != nullptr ? buf + 2 * kChorusSize : nullptr;
        pos = rpos = 0;
        xlow = 0.0f;
    }
    bool ready() const { return buf != nullptr; }

    // where the horn is (0..1 turns): for the picture
    float hornPhase() const { return hornPh; }
    float hornRate() const { return hornHz; }

    void process(const Params& p, float* l, float* r, int n)
    {
        if (!ready())
            return;
        const float rotMix = clampf(p.rotary, 0.0f, 1.0f);
        const float chMix = clampf(p.chorusMix, 0.0f, 1.0f);
        // the motor: towards the chosen speed, the horn quicker than the heavy drum
        const float target = p.rotorSpeed == kRotorFast ? p.fastRate : (p.rotorSpeed == kRotorSlow ? p.slowRate : 0.0f);
        const float rampS = clampf(p.ramp, 0.05f, 6.0f);
        const float hornK = 1.0f - decayCoef(rampS * 0.6f);
        const float drumK = 1.0f - decayCoef(rampS * 1.6f);
        const float xg = 1.0f - pow2(-6.2831853f * 800.0f * kInvSampleRate * 1.4426950f); // the crossover
        const float chInc = p.chorusRate * kInvSampleRate;
        const float base = 0.007f * kSampleRate, sweep = 0.0045f * kSampleRate * clampf(p.chorusDepth, 0.0f, 1.0f);
        const float hornDepth = 0.00055f * kSampleRate; // the doppler: +-0.55 ms
        const float hornCentre = 0.0015f * kSampleRate + hornDepth;
        for (int i = 0; i < n; ++i)
        {
            float L = l[i], R = r[i];
            hornHz += (target - hornHz) * hornK;
            drumHz += (target * 0.85f - drumHz) * drumK;
            hornPh += hornHz * kInvSampleRate;
            if (hornPh >= 1.0f)
                hornPh -= 1.0f;
            drumPh += drumHz * kInvSampleRate;
            if (drumPh >= 1.0f)
                drumPh -= 1.0f;
            if (rotMix > 0.001f)
            {
                // into the cabinet in mono, out of two microphones
                const float m = 0.5f * (L + R);
                xlow += (m - xlow) * xg;
                const float low = xlow, high = m - xlow;
                rot[rpos] = high;
                const float hs = sinTurns(hornPh), hc = sinTurns(hornPh + 0.25f);
                const float dl = hornCentre + hornDepth * hs, dr = hornCentre - hornDepth * hs;
                const float hl = readRot(dl) * (1.0f - 0.38f * (0.5f + 0.5f * hc));
                const float hr = readRot(dr) * (1.0f - 0.38f * (0.5f - 0.5f * hc));
                const float ds = sinTurns(drumPh);
                const float lowL = low * (1.0f - 0.22f * (0.5f + 0.5f * ds));
                const float lowR = low * (1.0f - 0.22f * (0.5f - 0.5f * ds));
                rpos = (rpos + 1) & (kRotorSize - 1);
                L = L * (1.0f - rotMix) + (hl + lowL) * rotMix * 1.1f;
                R = R * (1.0f - rotMix) + (hr + lowR) * rotMix * 1.1f;
            }
            if (chMix > 0.001f)
            {
                chPh += chInc;
                if (chPh >= 1.0f)
                    chPh -= 1.0f;
                buf[pos] = L;
                buf[kChorusSize + pos] = R;
                const float dl = base + sweep * (0.5f + 0.5f * sinTurns(chPh));
                const float dr = base + sweep * (0.5f + 0.5f * sinTurns(chPh + 0.5f));
                const float wl = read(buf, dl), wr = read(buf + kChorusSize, dr);
                L = L * (1.0f - 0.5f * chMix) + wl * chMix * 0.7f;
                R = R * (1.0f - 0.5f * chMix) + wr * chMix * 0.7f;
                pos = (pos + 1) & (kChorusSize - 1);
            }
            l[i] = L;
            r[i] = R;
        }
        if (!finiteBits(xlow) || !finiteBits(hornPh) || !finiteBits(drumPh))
        {
            xlow = 0.0f;
            hornPh = drumPh = 0.0f;
            hornHz = drumHz = 0.0f;
            memset(buf, 0, kMemoryBytes);
        }
    }

  private:
    float read(const float* b, float delay) const
    {
        float rp = (float)pos - delay;
        while (rp < 0.0f)
            rp += (float)kChorusSize;
        const int i0 = (int)rp;
        const float fr = rp - (float)i0;
        const int i1 = (i0 + 1) & (kChorusSize - 1);
        return b[i0 & (kChorusSize - 1)] * (1.0f - fr) + b[i1] * fr;
    }
    float readRot(float delay) const
    {
        float rp = (float)rpos - delay;
        while (rp < 0.0f)
            rp += (float)kRotorSize;
        const int i0 = (int)rp;
        const float fr = rp - (float)i0;
        const int i1 = (i0 + 1) & (kRotorSize - 1);
        return rot[i0 & (kRotorSize - 1)] * (1.0f - fr) + rot[i1] * fr;
    }
    float* buf = nullptr;
    float* rot = nullptr;
    int pos = 0, rpos = 0;
    float chPh = 0.0f;
    float hornPh = 0.0f, drumPh = 0.0f, hornHz = 0.0f, drumHz = 0.0f;
    float xlow = 0.0f;
};

} // namespace organ
