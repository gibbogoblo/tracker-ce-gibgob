// MANDRILL - GibGob OS weird metal synth: the DSP core (no SDK here: also used by the tests / previews).
//
// A hit goes through three stages:
//   Strike  a feedback FM pair (carrier at the note, modulator at Ratio) whose index falls away
//           with FM decay: the clang. A click of noise on top. Drop throws the pitch up and lets it
//           fall (the rubbery "pew" of plastic, SOPHIE-style), Bounce strikes again and again,
//           faster and softer each time, like a dropped piece of metal coming to rest.
//   Body    six struck resonances (two-pole resonators) at the overtones of a Material: a free bar,
//           a plate, a bell, a gong or an alien, morphed continuously between them. Stretch bends
//           the overtones apart or together, Damp makes the high ones die sooner, Spin wobbles each
//           on its own slow sine (a spinning coin), Body mixes the bare FM with the ringing metal.
//   Mangle  a sine wavefolder, a sample-rate / bit crusher, a ring modulator, a state-variable
//           filter (low, band or high pass).
// Then the amp envelope.
//
// The weird modulation: Chaos (a logistic map, r = 3.9: never the same twice, from slow drifts to
// grit at audio rate), Mutate (every hit draws its own ratio, material, drop and decay) and the
// GibGob LFO (with Hold); each to one destination.
//
// Float only, cheap trigonometry (sinTurns), the resonators' coefficients at control rate.
// MIT License, part of GibGob OS.

#ifndef MANDRILL_DSP_H_
#define MANDRILL_DSP_H_

#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <stdint.h>

namespace mand
{

using morph::clampf;
using morph::pow2;
using morph::sinTurns;
using morph::softClip;

constexpr float kSr = morph::kSampleRate;
constexpr float kInvSr = 1.0f / kSr;
constexpr int kControl = 16; // the modulation and the resonators' tuning, every 16 samples
constexpr int kModes = 6;

#define MAND_INLINE inline __attribute__((always_inline))

enum Material : uint8_t
{
    kBar = 0,
    kPlate,
    kBell,
    kGong,
    kAlien,
    kMaterialCount
};

enum FilterMode : uint8_t
{
    kFilterOff = 0,
    kFilterLow,
    kFilterBand,
    kFilterHigh,
    kFilterModeCount
};

enum ModDest : uint8_t
{
    kModOff = 0,
    kModPitch,
    kModFm,
    kModRatio,
    kModMaterial,
    kModStretch,
    kModFold,
    kModCrush,
    kModCutoff,
    kModRing,
    kModPan,
    kModDestCount
};

// the overtones of each material (the note is 1)
constexpr float kRatios[kMaterialCount][kModes] = {
    { 1.0f, 2.756f, 5.404f, 8.933f, 13.344f, 18.638f }, // a free bar (xylophone, a pipe hit sideways)
    { 1.0f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f },    // a plate (a cymbal's crowded middle)
    { 0.5f, 1.0f, 1.183f, 1.506f, 2.0f, 2.514f },        // a bell (hum, prime, tierce, quint, nominal)
    { 1.0f, 1.068f, 1.523f, 1.791f, 2.231f, 2.617f },    // a gong (close pairs that beat)
    { 1.0f, 1.414f, 3.162f, 4.123f, 6.708f, 9.849f },    // alien (square roots: no metal on earth)
};
// how loud each overtone is struck
constexpr float kModeLevel[kModes] = { 1.0f, 0.85f, 0.7f, 0.55f, 0.45f, 0.35f };

struct Params
{
    // strike
    float tune = 0.0f;      // semitones
    float fine = 0.0f;      // cents
    float ratio = 2.76f;    // the FM modulator to the note
    float fmAmount = 0.55f; // 0..1 (index up to 8)
    float fmDecay = 0.06f;  // s
    float feedback = 0.25f; // 0..1
    float click = 0.3f;     // noise click
    float drop = 12.0f;     // semitones the pitch falls from
    float dropTime = 0.05f; // s
    float bounce = 0.0f;    // 0..1: how many bounces
    float bounceTime = 0.12f; // s, the first gap
    // body
    float material = 0.0f; // 0..4 (Bar .. Alien), between them a morph
    float stretch = 0.0f;  // -1..1
    float decay = 0.8f;    // s, the lowest overtone
    float damp = 0.5f;     // 0..1: the high overtones go sooner
    float tone = 0.6f;     // 0..1: how hard the high overtones are struck
    float spin = 0.0f;     // 0..1
    float body = 0.8f;     // 0 bare FM .. 1 the ringing metal only
    // mangle
    float fold = 0.0f;  // 0..1
    float crush = 0.0f; // 0..1
    float ring = 0.0f;  // 0..1
    float ringRatio = 1.5f;
    uint8_t filterMode = kFilterOff;
    float cutoff = 4000.0f;
    float reso = 0.3f;
    // amp
    float attack = 0.001f;
    float ampDecay = 10.0f; // s; at the top (the default): held, the body's decay shapes the hit
    float release = 1.0f; // (long: the metal rings on after a short note)
    float velocity = 0.7f; // how much the velocity matters
    float volume = 0.8f;
    float pan = 0.0f;
    // weird modulation
    float chaosRate = 6.0f; // Hz
    float chaosAmount = 0.0f; // -1..1
    uint8_t chaosDest = kModOff;
    float mutate = 0.0f; // 0..1
    morph::LfoParams lfo;
    uint8_t lfoDest = kModOff;
    float lfoAmount = 0.0f; // -1..1
    // delay / reverb (morph::Fx)
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 2; // 1/16
    float delayFeedback = 0.4f;
    float delayMix = 0.25f;
    uint8_t reverbType = morph::kReverbOff;
    float reverbDecay = 0.5f;
    float reverbTone = 0.6f;
    float reverbMix = 0.25f;

    static constexpr float kAmpDecayHold = 10.0f;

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

// exp(-1 / (s * sr)): a one-pole's coefficient for a time constant (s)
MAND_INLINE float tauCoef(float seconds)
{
    if (seconds <= 0.00005f)
        return 0.0f;
    return pow2(-1.4426950f * kInvSr / seconds);
}

// ln on the mantissa (atanh series): for the materials' log morph
inline float lnFast(float x)
{
    union
    {
        float f;
        uint32_t i;
    } u{ x };
    const int e = (int)((u.i >> 23) & 0xFF) - 127;
    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u;
    const float z = (u.f - 1.0f) / (u.f + 1.0f), z2 = z * z;
    return 0.69314718f * (float)e + 2.0f * z * (1.0f + z2 * (1.0f / 3 + z2 * (1.0f / 5 + z2 * (1.0f / 7))));
}

// the overtone k of a material between the tables (m 0..4), in a log morph
inline float materialRatio(float m, int k)
{
    m = clampf(m, 0.0f, (float)(kMaterialCount - 1));
    const int a = (int)m;
    const int b = a + 1 < kMaterialCount ? a + 1 : a;
    const float t = m - (float)a;
    if (t <= 0.0001f)
        return kRatios[a][k];
    const float la = lnFast(kRatios[a][k]), lb = lnFast(kRatios[b][k]);
    return pow2((la + t * (lb - la)) * 1.4426950f);
}

class Voice
{
  public:
    void init(uint32_t seed)
    {
        rng.state = seed ? seed : 1u;
        chaosX = 0.3f + 0.4f * rng.unipolar();
        lfo.seed(seed * 2654435761u + 7u);
        for (int k = 0; k < kModes; k++)
            spinPh[k] = rng.unipolar();
        reset();
    }

    void reset()
    {
        for (int k = 0; k < kModes; k++)
            m1[k] = m2[k] = 0;
        phC = phM = phR = 0;
        fbLast = 0;
        lowS = bandS = 0;
        held = 0;
        holdCount = 0;
        amp = 0;
        fmEnv = 0;
        clickEnv = 0;
    }

    void noteOn(const Params& p, float note, float vel)
    {
        const float v = clampf(vel, 0.0f, 1.0f);
        velGain = 1.0f - p.velocity + p.velocity * v;
        velIdx = 0.5f + 0.5f * v;
        baseNote = note;
        // Mutate: this hit's own offsets
        const float mu = clampf(p.mutate, 0.0f, 1.0f);
        mutRatio = pow2(mu * 1.5f * rng.bipolar());
        mutMaterial = mu * 2.0f * rng.bipolar();
        mutDrop = mu * 12.0f * rng.bipolar();
        mutDecay = pow2(mu * 1.2f * rng.bipolar());
        // the strike
        if (!playing)
            reset();
        fmEnv = 1.0f;
        clickEnv = 1.0f;
        dropEnv = 1.0f;
        bouncesLeft = (int)(clampf(p.bounce, 0, 1) * 8.0f + 0.5f);
        bounceGap = p.bounceTime;
        bounceLevel = 1.0f;
        bounceIn = bounceGap * kSr;
        strikeLevel = 1.0f;
        attackDone = p.attack <= 0.0005f;
        if (attackDone)
            amp = 1.0f;
        gate = true;
        playing = true;
        lfo.noteOn(p.lfo.trig);
        controlCount = 0;
    }

    void noteOff() { gate = false; }

    bool active() const { return playing; }

    // n samples added into outL / outR; bend in semitones; tempo for the LFO
    void render(const Params& p, float bend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        const float fmDecayCoef = tauCoef(p.fmDecay * 0.25f);
        const float clickCoef = tauCoef(0.004f);
        const float attackCoef = 1.0f - tauCoef(p.attack * 0.4f);
        const float decayCoef = p.ampDecay >= Params::kAmpDecayHold - 0.01f ? 1.0f : tauCoef(p.ampDecay * 0.25f);
        const float releaseCoef = tauCoef(p.release * 0.25f);
        const float fb = clampf(p.feedback, 0.0f, 1.0f) * 0.25f;
        const float bodyMix = clampf(p.body, 0.0f, 1.0f);
        const float clickLevel = clampf(p.click, 0.0f, 1.0f);

        for (int i = 0; i < n; i++)
        {
            if (controlCount <= 0)
                control(p, bend, tempo);
            controlCount--;

            // bounces: strike again, sooner and softer
            if (bouncesLeft > 0)
            {
                bounceIn -= 1.0f;
                if (bounceIn <= 0.0f)
                {
                    bouncesLeft--;
                    bounceLevel *= 0.72f;
                    bounceGap *= 0.68f;
                    bounceIn = bounceGap * kSr;
                    fmEnv = bounceLevel > fmEnv ? bounceLevel : fmEnv;
                    clickEnv = bounceLevel;
                    strikeLevel = bounceLevel;
                }
            }

            // the strike: feedback FM, its index falling away
            phM += incM;
            phM -= (float)(int)phM;
            phC += incC;
            phC -= (float)(int)phC;
            const float mod = sinTurns(phM + fb * fbLast);
            fbLast = mod;
            const float idx = idxBase * (0.08f + 0.92f * fmEnv);
            const float fm = sinTurns(phC + idx * mod);
            fmEnv *= fmDecayCoef;
            const float noise = rng.bipolar() * clickEnv * clickLevel;
            clickEnv *= clickCoef;
            const float strike = (fm * fmEnv * strikeLevel + noise) * velGain;

            // the body: six resonators
            float res = 0.0f;
#pragma GCC unroll 6
            for (int k = 0; k < kModes; k++)
            {
                const float y = rb[k] * strike - ra1[k] * m1[k] - ra2[k] * m2[k];
                m2[k] = m1[k];
                m1[k] = y;
                res += y;
            }
            float x = (1.0f - bodyMix) * fm * velGain * 0.6f + bodyMix * res;

            // mangle: fold, ring, crush
            if (foldGain > 1.001f)
                x = sinTurns(x * foldGain * 0.25f);
            if (ringMix > 0.001f)
            {
                phR += incR;
                phR -= (float)(int)phR;
                x += ringMix * (x * sinTurns(phR) - x);
            }
            if (crushHold > 1 || crushStep > 0.0f)
            {
                if (holdCount <= 0)
                {
                    held = crushStep > 0.0f ? crushStep * (float)(int)(x * crushInv + (x >= 0 ? 0.5f : -0.5f)) : x;
                    holdCount = crushHold;
                }
                holdCount--;
                x = held;
            }
            // the filter (TPT state variable)
            if (p.filterMode != kFilterOff)
            {
                const float hp = (x - (svfK + svfG) * bandS - lowS) * svfD;
                const float bp = svfG * hp + bandS;
                bandS = svfG * hp + bp;
                const float lp = svfG * bp + lowS;
                lowS = svfG * bp + lp;
                x = p.filterMode == kFilterLow ? lp : (p.filterMode == kFilterBand ? bp : hp);
            }

            // the amp
            if (gate)
            {
                if (!attackDone)
                {
                    amp += attackCoef * (1.05f - amp);
                    if (amp >= 1.0f)
                    {
                        amp = 1.0f;
                        attackDone = true;
                    }
                }
                else
                    amp *= decayCoef;
            }
            else
                amp *= releaseCoef;
            const float y = softClip(x * amp * kLevel * p.volume * 1.5f) * 0.6667f;
            outL[i] += y * panL;
            outR[i] += y * panR;
            peak = peak * 0.9995f + (y < 0 ? -y : y) * 0.0005f;
        }
        // done: the amp gone, or let go and quiet
        if ((attackDone && amp < 0.0001f) || (!gate && peak < 0.00001f && bouncesLeft == 0))
            playing = false;
    }

  private:
    static constexpr float kLevel = 0.32f;
    static constexpr float kStrikeGain = 4.0f; // (set by the tests: the body as loud as the bare FM)

    // the modulation and everything tuned from it, every kControl samples
    void control(const Params& p, float bend, float tempo)
    {
        controlCount = kControl;
        // the sources
        const float lfoV = lfo.advance(p.lfo, tempo, 0.0f, kControl) * p.lfoAmount;
        chaosTime -= (float)kControl;
        if (chaosTime <= 0.0f)
        {
            chaosPrev = chaosX;
            chaosX = 3.9f * chaosX * (1.0f - chaosX);
            if (chaosX < 0.001f || chaosX > 0.999f)
                chaosX = 0.2f + 0.6f * rng.unipolar(); // (off the edges)
            chaosLen = kSr / clampf(p.chaosRate, 0.1f, 3000.0f);
            chaosTime += chaosLen;
        }
        const float ct = chaosLen > 0.0f ? clampf(1.0f - chaosTime / chaosLen, 0.0f, 1.0f) : 1.0f;
        const float chaosV = (2.0f * (chaosPrev + ct * (chaosX - chaosPrev)) - 1.0f) * p.chaosAmount;
        float mod[kModDestCount] = {};
        mod[p.lfoDest < kModDestCount ? p.lfoDest : 0] += lfoV;
        mod[p.chaosDest < kModDestCount ? p.chaosDest : 0] += chaosV;

        // the pitch: the note, the drop falling away, the modulation
        dropEnv *= pow2(-1.4426950f * (float)kControl * kInvSr / (clampf(p.dropTime, 0.002f, 2.0f) * 0.35f));
        const float semis = baseNote - 69.0f + p.tune + p.fine * 0.01f + bend + (p.drop + mutDrop) * dropEnv +
                            12.0f * mod[kModPitch];
        const float f0 = 440.0f * pow2(semis * (1.0f / 12.0f));
        const float ratio = clampf(p.ratio * mutRatio * pow2(2.0f * mod[kModRatio]), 0.0625f, 32.0f);
        incC = clampf(f0 * kInvSr, 0.0f, 0.45f);
        incM = clampf(f0 * ratio * kInvSr, 0.0f, 0.45f);
        incR = clampf(f0 * p.ringRatio * kInvSr, 0.0f, 0.45f);
        idxBase = clampf(p.fmAmount * (1.0f + mod[kModFm]), 0.0f, 2.0f) * 1.3f * velIdx; // (turns: x 2 pi = up to 16)

        // the body: each overtone's resonator
        const float material = p.material + mutMaterial + 2.0f * mod[kModMaterial];
        const float stretch = clampf(p.stretch + mod[kModStretch], -1.0f, 1.5f);
        const float decay = clampf(p.decay * mutDecay, 0.01f, 20.0f);
        const float tone = clampf(p.tone, 0.0f, 1.0f);
        const float spin = clampf(p.spin, 0.0f, 1.0f);
        for (int k = 0; k < kModes; k++)
        {
            float r = materialRatio(material, k);
            // stretch: the overtones bent apart (up) or together (down), the note stays
            r = pow2(lnFast(r) * 1.4426950f * (1.0f + 0.6f * stretch));
            if (spin > 0.0f)
            {
                spinPh[k] += (0.3f + 1.1f * (float)k) * (float)kControl * kInvSr * (0.5f + 2.0f * spin);
                spinPh[k] -= (float)(int)spinPh[k];
                r *= 1.0f + 0.03f * spin * sinTurns(spinPh[k]);
            }
            const float f = f0 * r * kInvSr;
            if (f >= 0.45f)
            {
                rb[k] = 0.0f; // above what the rate can hold: silent
                ra1[k] = 0.0f;
                ra2[k] = 0.0f;
                continue;
            }
            // T60 of this overtone: the high ones sooner with Damp
            const float t60 = decay / (1.0f + p.damp * 3.0f * (r - 1.0f > 0.0f ? r - 1.0f : 0.0f) * 0.5f);
            const float rr = pow2(-6.9077553f * 1.4426950f * kInvSr / clampf(t60, 0.005f, 30.0f));
            const float c = sinTurns(f + 0.25f);
            ra1[k] = -2.0f * rr * c;
            ra2[k] = rr * rr;
            // as loud as the strike, whatever the decay (its energy kept), the tone tilting the highs
            const float lvl = kModeLevel[k] * (k == 0 ? 1.0f : pow2(lnFast(0.12f + 0.88f * tone) * 1.4426950f * (float)k * 0.6f));
            // (an impulse rings at rb / sin w: sin w takes the pitch out, sqrt(1 - r) keeps the energy
            // the same for a short or a long ring)
            rb[k] = kStrikeGain * lvl * sqrtf(1.0f - rr) * sinTurns(f);
        }

        // mangle
        foldGain = 1.0f + 7.0f * clampf(p.fold + mod[kModFold], 0.0f, 1.0f);
        ringMix = clampf(p.ring + mod[kModRing], 0.0f, 1.0f);
        const float cr = clampf(p.crush + mod[kModCrush], 0.0f, 1.0f);
        crushHold = 1 + (int)(cr * cr * 24.0f);
        crushStep = cr > 0.02f ? pow2(-(14.0f - 11.0f * cr)) : 0.0f;
        crushInv = crushStep > 0.0f ? 1.0f / crushStep : 0.0f;
        if (p.filterMode != kFilterOff)
        {
            const float fc = clampf(p.cutoff * pow2(4.0f * mod[kModCutoff]), 30.0f, 18000.0f);
            svfG = morph::prewarp(fc);
            svfK = 2.0f - 1.9f * clampf(p.reso, 0.0f, 1.0f);
            svfD = 1.0f / (1.0f + svfK * svfG + svfG * svfG);
        }
        const float pan = clampf(p.pan + mod[kModPan], -1.0f, 1.0f);
        panL = pan <= 0.0f ? 1.0f : 1.0f - pan;
        panR = pan >= 0.0f ? 1.0f : 1.0f + pan;
    }

    morph::Rng rng;
    morph::Lfo lfo;
    float phC = 0, phM = 0, phR = 0, incC = 0, incM = 0, incR = 0, fbLast = 0, idxBase = 0;
    float fmEnv = 0, clickEnv = 0, dropEnv = 0, strikeLevel = 1;
    int bouncesLeft = 0;
    float bounceGap = 0, bounceLevel = 1, bounceIn = 0;
    float m1[kModes] = {}, m2[kModes] = {}, rb[kModes] = {}, ra1[kModes] = {}, ra2[kModes] = {};
    float spinPh[kModes] = {};
    float foldGain = 1, ringMix = 0, crushStep = 0, crushInv = 0, held = 0;
    int crushHold = 1, holdCount = 0;
    float svfG = 0.5f, svfK = 1.4f, svfD = 0.5f, lowS = 0, bandS = 0;
    float amp = 0, velGain = 1, velIdx = 1, baseNote = 60, peak = 0;
    float panL = 1, panR = 1;
    float mutRatio = 1, mutMaterial = 0, mutDrop = 0, mutDecay = 1;
    float chaosX = 0.5f, chaosPrev = 0.5f, chaosTime = 0, chaosLen = 1;
    int controlCount = 0;
    bool gate = false, playing = false, attackDone = true;
};

} // namespace mand

#endif
