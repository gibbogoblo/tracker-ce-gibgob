// HOWLER - GibGob OS acid bass synth: the DSP core (no SDK here: also used by the tests / previews).
//
// The 303 part is a port of Open303 by Robin Schmidt (www.rs-met.com), MIT License:
//   Copyright (c) 2009 Robin Schmidt
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this software
//   and associated documentation files (the "Software"), to deal in the Software without
//   restriction, including without limitation the rights to use, copy, modify, merge, publish,
//   distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
//   Software is furnished to do so, subject to the following conditions: The above copyright notice
//   and this permission notice shall be included in all copies or substantial portions of the
//   Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND.
//
// What is Open303's, kept as it is: the oscillator (its saw, and the square made from it by a
// tanh shaper with an offset), the TeeBee filter in its TB_303 mode (the measured coefficient fits),
// the 4x oversampling (its 12th-order elliptic anti-alias filter here an 8th-order one: a third
// cheaper, the same below 20 kHz), the pre-filter highpass, the decay envelope with the measured cutoff / env
// mod mapping, the accent circuit (the second RC "sweep" and the extra amp), the slide (a leaky
// integrator on the frequency), the amp envelope and its declicker, the allpass / highpass / notch
// colouring after the filter, and its accent on loud notes (here velocity 111 or more).
//
// HOWLER's own (Devil Fish / DB-01 style extras): accent decay, sweep speed, key tracking, soft
// attack, amp decay and release (for normal bass lines), a sub oscillator, three more filter types
// on the same TeeBee ladder (Ladder 24, Ladder 12, Band), the "Body" (the filter's feedback
// highpass: lower is fatter), a drive (Overdrive / Distortion / Fuzz) inside the oversampling, and
// an LFO (the GibGob one, with Hold).
//
// Float only; one voice (a 303 is monophonic): about 4-5 % of the Mini's CPU.
// MIT License, part of GibGob OS.

#ifndef HOWLER_DSP_H_
#define HOWLER_DSP_H_

#include "morphangutan/morph_dsp.h"

#include <stdint.h>

namespace howl
{

using morph::clampf;
using morph::pow2;
using morph::softClip;
using morph::sinTurns;

// sin / cos / tan of turns (no libm in a plugin)
inline float sinT(float turns) { return sinTurns(turns); }
inline float cosT(float turns) { return sinTurns(turns + 0.25f); }
// ln(x) for x > 0: the exponent and atanh's series on the mantissa (about 1e-6 off)
inline float lnFast(float x)
{
    union
    {
        float f;
        uint32_t i;
    } u{ x };
    const int e = (int)((u.i >> 23) & 0xFF) - 127;
    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u; // 1..2
    const float z = (u.f - 1.0f) / (u.f + 1.0f), z2 = z * z;
    return 0.69314718f * (float)e + 2.0f * z * (1.0f + z2 * (1.0f / 3 + z2 * (1.0f / 5 + z2 * (1.0f / 7 + z2 * (1.0f / 9)))));
}

constexpr float kSr = morph::kSampleRate;
constexpr int kOver = 4; // Open303's oversampling
constexpr float kOsSr = kSr * (float)kOver;
constexpr float kPi = 3.14159265358979f;
constexpr int kControl = 16; // the LFO, every 16 samples

#define HOWL_INLINE inline __attribute__((always_inline))

enum FilterType : uint8_t
{
    kFilter303 = 0, // Open303's TB_303 mode
    kFilterLadder24,
    kFilterLadder12,
    kFilterBand,
    kFilterTypeCount
};

enum DriveType : uint8_t
{
    kDriveOverdrive = 0, // soft, a little uneven: warm
    kDriveDistortion,    // diodes: harder, brighter
    kDriveFuzz,          // folded over: buzzing, with an octave
    kDriveTypeCount
};

enum LfoDest : uint8_t
{
    kLfoOff = 0,
    kLfoCutoff,
    kLfoReso,
    kLfoEnvMod,
    kLfoPitch,
    kLfoWave,
    kLfoDrive,
    kLfoVolume,
    kLfoDestCount
};

struct Params
{
    // oscillator
    float wave = 0.0f; // 0 saw .. 1 square (Open303's blend)
    float sub = 0.0f;  // a square an octave down
    float tune = 0.0f; // semitones
    float fine = 0.0f; // cents
    // filter (the 303's knobs)
    uint8_t filterType = kFilter303;
    float cutoff = 500.0f;  // Hz
    float reso = 0.75f;     // 0..1
    float envMod = 0.55f;   // 0..1
    float decay = 0.35f;    // s, the filter envelope of a normal note
    float accent = 0.6f;    // 0..1
    float accentDecay = 0.2f; // s (the 303: 200 ms)
    float sweep = 0.015f;   // s, the accent RC (slower: the accents build up their "wow")
    float keyTrack = 0.0f;  // 0..1
    float body = 0.5f;      // the feedback highpass: 0 thin (400 Hz) .. 1 fat (30 Hz); 0.5 = the 303's 150 Hz
    // amp
    float attack = 0.0f;    // s, soft attack on normal notes (the 303: 0)
    float ampDecay = 1.23f; // s; at its top: held (no decay)
    float release = 0.002f; // s (normal notes; accents at least 50 ms)
    float slide = 0.06f;    // s (the 303: 60 ms)
    float volume = 0.8f;
    float pan = 0.0f;
    // drive
    uint8_t driveType = kDriveOverdrive;
    float drive = 0.0f; // 0 = off
    float tone = 0.7f;  // after the drive: 0 dark .. 1 open
    float driveMix = 1.0f;
    // LFO
    morph::LfoParams lfo;
    uint8_t lfoDest = kLfoOff;
    float lfoAmount = 0.0f; // -1..1
    // delay / reverb (morph::Fx)
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 5; // 1/8
    float delayFeedback = 0.45f;
    float delayMix = 0.25f;
    uint8_t reverbType = morph::kReverbOff;
    float reverbDecay = 0.5f;
    float reverbTone = 0.5f;
    float reverbMix = 0.2f;

    static constexpr float kAmpDecayHold = 8.0f; // the amp decay's top: held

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
    bool wantsSpaceFx() const { return delayType != morph::kDelayOff || reverbType != morph::kReverbOff; }
};

// exp(-1 / (ms * 0.001 * sr)): a one-pole's coefficient for a time constant
inline float rcCoef(float ms, float sr)
{
    if (ms <= 0.0f)
        return 0.0f;
    return pow2(-1.4426950f / (ms * 0.001f * sr));
}

// Open303's OnePoleFilter (highpass / allpass)
struct OnePole
{
    float b0 = 1, b1 = 0, a1 = 0, x1 = 0, y1 = 0;
    void highpass(float hz, float sr)
    {
        const float x = pow2(-2.0f * kPi * hz / sr * 1.4426950f);
        b0 = 0.5f * (1 + x);
        b1 = -0.5f * (1 + x);
        a1 = x;
    }
    void lowpass(float hz, float sr)
    {
        const float x = pow2(-2.0f * kPi * hz / sr * 1.4426950f);
        b0 = 1 - x;
        b1 = 0;
        a1 = x;
    }
    void allpass(float hz, float sr)
    {
        const float t = sinT(0.5f * hz / sr) / cosT(0.5f * hz / sr); // tan(pi hz / sr)
        const float x = (t - 1.0f) / (t + 1.0f);
        b0 = x;
        b1 = 1.0f;
        a1 = -x;
    }
    HOWL_INLINE float process(float in)
    {
        y1 = b0 * in + b1 * x1 + a1 * y1;
        x1 = in;
        return y1;
    }
    void reset() { x1 = y1 = 0; }
};

// a biquad (transposed direct form II): y = b0 x + s1; s1 = b1 x - a1 y + s2; s2 = b2 x - a2 y
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, s1 = 0, s2 = 0;
    HOWL_INLINE float process(float x)
    {
        const float y = b0 * x + s1;
        s1 = b1 * x - a1 * y + s2;
        s2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { s1 = s2 = 0; }
    // Open303's BiquadFilter LOWPASS12 (q as a raw factor)
    void lowpass12(float hz, float q, float sr)
    {
        const float s = sinT(hz / sr), c = cosT(hz / sr);
        const float alpha = s / (2.0f * q);
        const float scale = 1.0f / (1.0f + alpha);
        // (Open303 keeps a1, a2 with the opposite sign: y = ... + a1 y1 + a2 y2)
        a1 = -2.0f * c * scale;
        a2 = -(alpha - 1.0f) * scale;
        b1 = (1.0f - c) * scale;
        b0 = 0.5f * b1;
        b2 = b0;
    }
    // Open303's BiquadFilter BANDREJECT (bandwidth in octaves)
    void bandreject(float hz, float octaves, float sr)
    {
        const float w = 2.0f * kPi * hz / sr;
        const float s = sinT(hz / sr), c = cosT(hz / sr);
        const float a = 0.5f * 0.69314718f * octaves * w / s;
        const float alpha = s * 0.5f * (pow2(a * 1.4426950f) - pow2(-a * 1.4426950f)); // s sinh(a)
        const float scale = 1.0f / (1.0f + alpha);
        a1 = -2.0f * c * scale;
        a2 = -(alpha - 1.0f) * scale;
        b0 = scale;
        b1 = -2.0f * c * scale;
        b2 = scale;
    }
};

// the anti-alias filter at the oversampled rate (Open303 uses a 12th-order elliptic here): an
// 8th-order elliptic, flat to 18 kHz, -47 dB at 22 kHz and -75 dB and more from 24 kHz on (what
// folds back lands above 20 kHz), a third cheaper; as four float biquads
struct AntiAlias
{
    static constexpr int kSections = 4;
    static constexpr float kSos[kSections][5] = {
        { 0.000849824352f, 0.000955554751f, 0.000849824352f, -1.52200764f, 0.597822852f },
        { 1.0f, -0.680062855f, 1.0f, -1.51778431f, 0.71227178f },
        { 1.0f, -1.18714019f, 1.0f, -1.52175608f, 0.847138219f },
        { 1.0f, -1.32731041f, 1.0f, -1.54946743f, 0.953521725f },
    };
    float s[kSections][2] = {};
    HOWL_INLINE float process(float x)
    {
#pragma GCC unroll 4
        for (int k = 0; k < kSections; k++)
        {
            const float* c = kSos[k];
            const float y = c[0] * x + s[k][0];
            s[k][0] = c[1] * x - c[3] * y + s[k][1];
            s[k][1] = c[2] * x - c[4] * y;
            x = y;
        }
        return x;
    }
    void reset()
    {
        for (auto& v : s)
            v[0] = v[1] = 0;
    }
};

// the TeeBee filter: Open303's TB_303 mode, and its general ladder (Ladder 24 / 12, Band) with
// a soft limit in the feedback
struct TeeBee
{
    float b0 = 0, a1 = 0, k = 0, g = 1;
    float y1 = 0, y2 = 0, y3 = 0, y4 = 0;
    float c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 1;
    uint8_t mode = kFilter303;
    OnePole feedbackHp;

    void setMode(uint8_t m)
    {
        mode = m < kFilterTypeCount ? m : (uint8_t)kFilter303;
        c0 = c1 = c2 = c3 = c4 = 0;
        switch (mode)
        {
            case kFilterLadder12: c2 = 1; break;
            case kFilterBand: c2 = 2; c3 = -4; c4 = 2; break; // BP_12_12 (twice: as loud as the others)
            default: c4 = 1; break;
        }
    }
    // Body: the feedback highpass, 400 Hz (thin) .. 150 Hz at the middle (Open303's) .. 30 Hz (fat)
    void setBody(float body)
    {
        body = clampf(body, 0, 1);
        const float hz = body < 0.5f ? 400.0f * pow2(-1.4150375f * 2.0f * body)          // log2(400 / 150)
                                     : 150.0f * pow2(-2.3219281f * 2.0f * (body - 0.5f)); // log2(150 / 30)
        feedbackHp.highpass(hz, kOsSr);
    }

    // cutoff (Hz) and the skewed resonance r (0..1)
    HOWL_INLINE void set(float cutoff, float r)
    {
        cutoff = clampf(cutoff, 200.0f, 20000.0f); // Open303's floor
        if (mode == kFilter303)
        {
            // Open303 calculateCoefficientsApprox4, TB_303: the measured fits
            const float fx = cutoff * (0.70710678f / kOsSr);
            b0 = (0.00045522346f + 6.1922189f * fx) / (1.0f + 12.358354f * fx + 4.4156345f * (fx * fx));
            float kk = fx * (fx * (fx * (fx * (fx * (fx + 7198.6997f) - 5837.7917f) - 476.47308f) + 614.95611f) +
                             213.87126f) +
                       16.998792f;
            float gg = kk * (1.0f / 17.0f);
            gg = (gg - 1.0f) * r + 1.0f;
            g = gg * (1.0f + r);
            k = kk * r;
            return;
        }
        // the general ladder (Open303 calculateCoefficientsApprox4)
        const float wc = 2.0f * kPi * cutoff / kOsSr;
        const float wc2 = wc * wc;
        float t = wc2 * -1.341281325101042e-02f + 8.168739417977708e-02f * wc + -2.365036766021623e-01f;
        t = wc2 * t + 4.439739664918068e-01f * wc + -6.297350825423579e-01f;
        t = wc2 * t + 7.529691648678890e-01f * wc + -8.249882473764324e-01f;
        t = wc2 * t + 8.736418933533319e-01f * wc + -9.164580250284832e-01f;
        t = wc2 * t + 9.583192455599817e-01f * wc + -9.999994950291231e-01f;
        a1 = wc2 * t + 9.999999927726119e-01f * wc + -9.999999999857464e-01f;
        b0 = 1.0f + a1;
        float q = wc2 * -4.554677015609929e-05f + -2.022131730719448e-05f * wc + 2.784706718370008e-03f;
        q = wc2 * q + 2.079921151733780e-03f * wc + -8.333236384240325e-02f;
        q = wc2 * q + -1.666668203490468e-01f * wc + 1.000000012124230e+00f;
        q = wc2 * q + 3.999999999650040e+00f * wc + 4.000000000000113e+00f;
        k = r * q * 0.97f; // (just short of self-oscillation)
        g = 1.0f;
    }

    HOWL_INLINE float process(float in)
    {
        if (mode == kFilter303)
        {
            const float y0 = in - feedbackHp.process(k * y4);
            y1 += 2 * b0 * (y0 - y1 + y2);
            y2 += b0 * (y1 - 2 * y2 + y3);
            y3 += b0 * (y2 - 2 * y3 + y4);
            y4 += b0 * (y3 - 2 * y4);
            return 2 * g * y4;
        }
        // the ladder with a soft limit in the loop (an analog one's would-be clipping)
        const float y0 = softClip(0.125f * in - feedbackHp.process(k * y4));
        y1 = y0 + a1 * (y0 - y1);
        y2 = y1 + a1 * (y1 - y2);
        y3 = y2 + a1 * (y2 - y3);
        y4 = y3 + a1 * (y3 - y4);
        return 8.0f * (c0 * y0 + c1 * y1 + c2 * y2 + c3 * y3 + c4 * y4);
    }
    void reset()
    {
        y1 = y2 = y3 = y4 = 0;
        feedbackHp.reset();
    }
};

// polyBLEP (dt: the phase step)
inline float blep(float t, float dt)
{
    return morph::polyBlep(t, dt);
}

class Voice
{
  public:
    void init()
    {
        hp1.highpass(44.486f, kOsSr);
        hp2.highpass(24.167f, kSr);
        allpass.allpass(14.008f, kSr);
        notch.bandreject(7.5164f, 4.7f, kSr);
        declick.lowpass12(200.0f, 0.70710678f, kSr);
        filter.setMode(kFilter303);
        filter.setBody(0.5f);
        lastBody = 0.5f;
        lastType = kFilter303;
        toneLp.lowpass(16000.0f, kSr);
        lfo.seed(0x303u);
        reset();
    }

    void reset()
    {
        phase = 0;
        subPhase = 0;
        filter.reset();
        hp1.reset();
        hp2.reset();
        allpass.reset();
        notch.reset();
        declick.reset();
        aa.reset();
        toneLp.reset();
        ampOut = 0;
        mainEnv = 0;
        rc2 = 0;
    }

    // velocity 0..1; a slide glides on from the note playing (no new envelope), like the 303's
    void noteOn(const Params& p, float note, float velocity, bool slide)
    {
        // an accent: velocity 111 or more (Open303 takes 100; GibGob's own notes play at 100, its accents
        // at 127 and the acid generator's plain notes at 88)
        const bool accent = velocity >= (111.0f / 127.0f);
        accentGain = accent ? clampf(p.accent, 0, 1) : 0.0f;
        // the filter envelope's decay: accents keep theirs short (the 303: 200 ms)
        envCoef = rcCoef((accent ? p.accentDecay : p.decay) * 1000.0f, kSr);
        releaseMs = accent ? (p.release * 1000.0f > 50.0f ? p.release * 1000.0f : 50.0f) : p.release * 1000.0f;
        currentNote = note;
        targetFreq = 440.0f * pow2((note - 69.0f) * (1.0f / 12.0f));
        lfo.noteOn(p.lfo.trig);
        if (slide && active())
        {
            // slideToNote: the pitch moves, nothing starts again (a released note comes back)
            gateOn = true;
            return;
        }
        if (!active())
        {
            // Open303: retrigger the oscillator and clear the filters only when it is quiet (no clicks)
            phase = 0.5f; // (Open303's saw table starts at 0, half way up)
            subPhase = 0;
            filter.reset();
            hp1.reset();
            aa.reset();
            declick.reset();
        }
        freq = targetFreq; // no slide: the pitch is there at once
        mainEnv = 1.0f / (envCoef > 0.0f ? envCoef : 1.0f); // DecayEnvelope::trigger (yInit = 1 / c)
        ampTime = 0;
        attackCoef = p.attack > 0.0005f && !accent ? 1.0f - rcCoef(p.attack * 1000.0f, kSr) : 1.0f;
        gateOn = true;
        playing = true;
    }

    void noteOff() { gateOn = false; }

    bool active() const { return playing; }

    // n samples added into outL / outR (mono, panned); bend in semitones; tempo for the LFO
    void render(const Params& p, float bend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        // the drive's kind picked once per block (no switch in the 4x loop)
        if (p.drive <= 0.001f && !(p.lfoDest == kLfoDrive && p.lfoAmount > 0.001f))
            renderT<-1>(p, bend, tempo, outL, outR, n);
        else if (p.driveType == kDriveDistortion)
            renderT<kDriveDistortion>(p, bend, tempo, outL, outR, n);
        else if (p.driveType == kDriveFuzz)
            renderT<kDriveFuzz>(p, bend, tempo, outL, outR, n);
        else
            renderT<kDriveOverdrive>(p, bend, tempo, outL, outR, n);
    }

    float lastSample() const { return lastOut; }

  private:
    template<int kDrive>
    void renderT(const Params& p, float bend, float tempo, float* outL, float* outR, int n)
    {
        if (p.filterType != lastType)
        {
            filter.setMode(p.filterType);
            lastType = p.filterType;
        }
        if (p.body != lastBody)
        {
            filter.setBody(p.body);
            lastBody = p.body;
        }
        // per block: the knobs' derived values
        const float slideCoef = rcCoef(0.2f * p.slide * 1000.0f, kSr); // Open303: tau = 0.2 * slide time
        const float rc2Coef = rcCoef(p.sweep * 1000.0f, kSr);
        const float decayCoef = p.ampDecay >= Params::kAmpDecayHold - 0.01f ? 1.0f : 1.0f - rcCoef(p.ampDecay * 1000.0f, kSr);
        const float relCoef = releaseMs <= 0.0f ? 1.0f : 1.0f - rcCoef(releaseMs, kSr);
        const float tuneMul = pow2((p.tune + p.fine * 0.01f + bend) * (1.0f / 12.0f));
        const float res = clampf(p.reso, 0, 1);
        const float rSkew = (1.0f - pow2(-3.0f * 1.4426950f * res)) * (1.0f / (1.0f - 0.04978707f)); // Open303 skew
        const float panL = p.pan <= 0.0f ? 1.0f : 1.0f - p.pan;
        const float panR = p.pan >= 0.0f ? 1.0f : 1.0f + p.pan;
        constexpr bool driveOn = kDrive >= 0;
        if (driveOn && p.tone != lastTone)
        {
            toneLp.lowpass(700.0f * pow2(4.5f * clampf(p.tone, 0, 1)), kSr);
            lastTone = p.tone;
        }
        // the cutoff's place between the 303's ends (for the env mod mapping), kept inside them
        if (p.cutoff != lastCutoff)
        {
            cPos = clampf(lnFast(p.cutoff * (1.0f / 313.8152786f)) * (1.0f / 2.0320884f), 0.0f, 1.0f); // ln(c1 / c0)
            lastCutoff = p.cutoff;
        }
        // the cutoff's key tracking (around the A below middle C)
        const float track = pow2(clampf(p.keyTrack, 0, 1) * (currentNote - 57.0f) * (1.0f / 12.0f));
        const float driveMix = p.driveMix;
        const float sub = p.sub;
        // the hot state in locals for the block (kept in registers in the 4x loop)
        TeeBee flt = filter;
        AntiAlias anti = aa;
        OnePole h1 = hp1;
        float ph = phase, sph = subPhase;

        for (int i = 0; i < n; i++)
        {
            // the LFO, every kControl samples
            if (lfoCount <= 0)
            {
                lfoCount = kControl;
                lfoValue = (p.lfoDest != kLfoOff && (p.lfoAmount > 0.001f || p.lfoAmount < -0.001f))
                             ? lfo.advance(p.lfo, tempo, 0.0f, kControl) * p.lfoAmount
                             : (lfo.advance(p.lfo, tempo, 0.0f, kControl), 0.0f);
            }
            lfoCount--;
            const float lc = p.lfoDest == kLfoCutoff ? lfoValue : 0.0f;
            const float lr = p.lfoDest == kLfoReso ? lfoValue : 0.0f;
            const float le = p.lfoDest == kLfoEnvMod ? lfoValue : 0.0f;
            const float lp = p.lfoDest == kLfoPitch ? lfoValue : 0.0f;
            const float lw = p.lfoDest == kLfoWave ? lfoValue : 0.0f;
            const float ld = p.lfoDest == kLfoDrive ? lfoValue : 0.0f;
            const float lv = p.lfoDest == kLfoVolume ? lfoValue : 0.0f;

            // the slide: Open303's pitchSlewLimiter
            freq = targetFreq + slideCoef * (freq - targetFreq);
            const float f = freq * tuneMul * (lp != 0.0f ? pow2(lp) : 1.0f);
            const float dt = clampf(f / kOsSr, 0.0f, 0.24f);

            // the filter envelope and the accent RC (Open303 getSample)
            mainEnv *= envCoef;
            const float accIn = accentGain > 0.0f ? mainEnv : 0.0f;
            rc2 = accIn + rc2Coef * (rc2 - accIn);
            const float em = clampf(p.envMod + le, 0.0f, 1.0f);
            // Open303 calculateEnvModScalerAndOffset (the measured mapping)
            const float scaler = (1.0f - cPos) * (3.773996325f * em + 0.736965594f) +
                                 cPos * (4.194548788f * em + 0.864344901f);
            const float offset = 0.048292931f * cPos + 0.294391201f;
            const float octaves = scaler * (mainEnv - offset) + accentGain * rc2;
            const float cutoff = p.cutoff * track * pow2(octaves + 3.0f * lc);
            const float r = rSkew + lr < 0.0f ? 0.0f : (rSkew + lr > 1.0f ? 1.0f : rSkew + lr);
            flt.set(cutoff, r);

            // the amp envelope (Open303's AnalogEnvelope: attack 0 or soft, decay, sustain 0, release)
            float target;
            float coef;
            if (gateOn)
            {
                if (ampTime < 0.0f || attackCoef >= 1.0f)
                {
                    target = 0.0f;
                    coef = decayCoef;
                    if (attackCoef >= 1.0f && ampTime >= 0.0f)
                    {
                        ampEnv = 1.0f; // Open303: attack 0 = at the top at once
                        ampTime = -1.0f;
                    }
                }
                else
                {
                    target = 1.0f;
                    coef = attackCoef;
                    if (ampEnv > 0.98f)
                        ampTime = -1.0f; // the decay from here
                }
                if (decayCoef >= 1.0f && ampTime < 0.0f)
                    coef = 0.0f; // held
            }
            else
            {
                target = 0.0f;
                coef = relCoef;
            }
            ampEnv += coef * (target - ampEnv);
            float amp = ampEnv;
            if (gateOn)
                amp += 0.45f * mainEnv + accentGain * 4.0f * mainEnv;
            amp = declick.process(amp);
            amp *= 1.0f + lv;

            // the oscillators and the filter, 4x
            const float blend = clampf(p.wave + lw, 0.0f, 1.0f);
            const float drv = clampf(p.drive + ld, 0.0f, 1.0f);
            const float dg = 0.35f * (1.0f + 40.0f * drv * drv);  // into the shaper
            const float makeup = 1.6f / (1.0f + 6.0f * drv);       // (roughly level)
            float y = 0.0f;
            for (int o = 0; o < kOver; o++)
            {
                ph += dt;
                if (ph >= 1.0f)
                {
                    ph -= 1.0f;
                    sph += 0.5f;
                    if (sph >= 1.0f)
                        sph -= 1.0f;
                }
                // the saw: up from -1 to 1 (Open303's SAW303, the same shape)
                const float saw = 2.0f * ph - 1.0f - blep(ph, dt);
                float osc = (1.0f - blend) * saw;
                if (blend > 0.0f)
                {
                    // the 303 square: the saw half a turn on, through a hard tanh with an offset
                    float ph2 = ph + 0.5f;
                    ph2 -= ph2 >= 1.0f ? 1.0f : 0.0f;
                    const float saw2 = 2.0f * ph2 - 1.0f - blep(ph2, dt);
                    osc -= blend * 0.5f * softClip(69.98f * saw2 + 4.37f);
                }
                if (sub > 0.0f)
                {
                    // a square an octave down: edges where the saw wraps (half the step)
                    const float sdt = 0.5f * dt;
                    const float sp = sph + 0.5f * ph; // its own phase: 0..1 over two saw turns
                    float sq = sp < 0.5f ? 1.0f : -1.0f;
                    sq += blep(sp, sdt);
                    float sh = sp + 0.5f;
                    sh -= sh >= 1.0f ? 1.0f : 0.0f;
                    sq -= blep(sh, sdt);
                    osc += sub * 0.6f * sq;
                }
                float x = h1.process(-osc); // Open303: the oscillator inverted, then the highpass
                x = flt.process(x) * amp;
                if constexpr (driveOn)
                {
                    const float v = x * dg;
                    float w;
                    if constexpr (kDrive == kDriveDistortion)
                        w = v > 0.0f ? 0.7f * softClip(v * (1.0f / 0.7f)) : softClip(v); // diodes: the top clips sooner
                    else if constexpr (kDrive == kDriveFuzz)
                    {
                        const float c = softClip(2.5f * v);
                        w = 0.7f * c + 0.45f * (c < 0.0f ? -c : c) - 0.2f; // folded: an octave in it
                    }
                    else
                        w = softClip(v + 0.2f) - 0.19475f; // soft and a little uneven
                    x += driveMix * (w * makeup * 1.7f - x);
                }
                y = anti.process(x);
            }
            // Open303's colouring after the filter
            y = allpass.process(y);
            y = hp2.process(y);
            y = notch.process(y);
            if (driveOn)
                y = toneLp.process(y);
            y *= kLevel * p.volume;
            // a soft ceiling for the wildest settings: nothing changes below 0.7
            {
                const float ay = y < 0.0f ? -y : y;
                if (ay > 0.7f)
                {
                    const float lim = 0.7f + 0.3f * softClip((ay - 0.7f) * (1.0f / 0.3f));
                    y = y < 0.0f ? -lim : lim;
                }
            }
            outL[i] += y * panL;
            outR[i] += y * panR;
            lastOut = y;
        }
        filter = flt;
        aa = anti;
        hp1 = h1;
        phase = ph;
        subPhase = sph;
        // quiet and released: done
        if (!gateOn && ampEnv < 0.00002f && (lastOut < 0.0f ? -lastOut : lastOut) < 0.0001f)
        {
            if (quiet++ > 8)
            {
                playing = false;
                quiet = 0;
            }
        }
        else
            quiet = 0;
    }

    static constexpr float kLevel = 0.4f; // (Open303's -12 dB, then up to sit with the other synths)

    float phase = 0, subPhase = 0;
    float freq = 110, targetFreq = 110, currentNote = 45;
    float mainEnv = 0, envCoef = 0.99f, rc2 = 0, accentGain = 0;
    float ampEnv = 0, ampOut = 0, ampTime = 0, attackCoef = 1, releaseMs = 2;
    bool gateOn = false, playing = false;
    int quiet = 0;
    float lastBody = -1, lastTone = -1, lastOut = 0, lastCutoff = -1, cPos = 0.5f;
    uint8_t lastType = 0xFF;
    int lfoCount = 0;
    float lfoValue = 0;
    morph::Lfo lfo;
    OnePole hp1, hp2, allpass, toneLp;
    Biquad notch, declick;
    TeeBee filter;
    AntiAlias aa;
};

} // namespace howl

#endif
