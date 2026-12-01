// MANDRILL X - GibGob OS aggressive metal synth: the DSP core (no SDK here: also used by the tests).
//
// The other MANDRILL's brief (weird, metallic, half-percussive, wide, fun), built another way and
// made to bite harder. A hit goes through:
//   Source   a hard-sync oscillator: the slave runs at Sync times the note and is reset by the note's
//            own master, with Sweep (octaves of sync at the strike, falling over Snap: the zap) and
//            Pitch snap; its wave is a phase-distorted sine (Shape: sine .. hard saw-like, CZ style),
//            Xmod lets the master's sine push the slave's phase (growl). The sync reset is band
//            limited (polyBLEP). A burst of noise on top.
//   Pipe     a waveguide: a delay line tuned to the note (times Pipe ratio) with four allpasses in its
//            loop (Stiffness: the overtones pulled sharp: stiff metal, springs, the "boing" that
//            chirps as it rings), a damping lowpass, and Rattle: a clipper inside the loop, so the
//            ringing buzzes, snarls and breaks up as it goes round. The source strikes it for Strike.
//   Scream   a state-variable filter with drive inside its loop (low, band or high pass), its own
//            envelope.
//   Destroy  Clip / Fold / Rectify distortion with Tone, Bitmash (the samples' bits XOR-ed with
//            themselves shifted: digital shrapnel) and Shred (each voice records itself and stutters:
//            slices repeated at random).
// Modulation: Step (a random step sequence, new on every note, stepping in time with the tempo),
// Follow (the voice's own loudness fed back to a destination: it pushes itself around) and the
// GibGob LFO (with Hold).
//
// Float only, cheap trigonometry; per voice 16 KB (the pipe and the shred buffer).
// MIT License, part of GibGob OS.

#ifndef MANDRILLX_DSP_H_
#define MANDRILLX_DSP_H_

#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <stdint.h>

namespace mandx
{

using morph::clampf;
using morph::pow2;
using morph::sinTurns;
using morph::softClip;

constexpr float kSr = morph::kSampleRate;
constexpr float kInvSr = 1.0f / kSr;
constexpr int kControl = 16;
constexpr int kPipeLen = 2048;  // down to about 22 Hz
constexpr int kShredLen = 2048; // slices up to 46 ms
constexpr int kAllpasses = 4;
constexpr int kApLen = 8; // each allpass is stretched over up to this many samples (spring-style dispersion)
constexpr int kSteps = 8;

#define MANDX_INLINE inline __attribute__((always_inline))

enum FilterMode : uint8_t
{
    kFilterLow = 0,
    kFilterBand,
    kFilterHigh,
    kFilterModeCount
};

enum DriveType : uint8_t
{
    kDriveClip = 0, // hard, square
    kDriveFold,     // folded back: metallic overtones
    kDriveRectify,  // full-wave: an octave up, nasty
    kDriveTypeCount
};

enum ModDest : uint8_t
{
    kModOff = 0,
    kModPitch,
    kModSync,
    kModShape,
    kModXmod,
    kModPipePitch,
    kModStiffness,
    kModRattle,
    kModCutoff,
    kModDrive,
    kModBitmash,
    kModShred,
    kModPan,
    kModVolume,
    kModDestCount
};

struct Params
{
    // source
    float tune = 0.0f;
    float fine = 0.0f;
    float sync = 2.3f;      // the slave to the note
    float sweep = 2.0f;     // octaves of extra sync at the strike
    float snap = 0.04f;     // s: the sweep and pitch snap fall over this
    float pitchSnap = 7.0f; // semitones
    float shape = 0.4f;     // 0 sine .. 1 hard
    float xmod = 0.2f;      // the master's push on the slave
    float noise = 0.2f;
    // pipe
    float pipe = 0.6f;      // 0 the source only .. 1 the pipe only
    float pipeRatio = 1.0f; // the pipe's pitch to the note
    float stiffness = 0.5f; // 0..1
    float pipeDecay = 0.6f; // s
    float damp = 0.4f;      // 0..1
    float rattle = 0.25f;   // 0..1
    float strike = 0.02f;   // s: how long the source strikes the pipe
    // scream filter
    uint8_t filterMode = kFilterLow;
    float cutoff = 6000.0f;
    float reso = 0.35f;
    float scream = 0.3f;    // drive in the filter
    float filterEnv = 0.4f; // -1..1 (x 4 octaves)
    float filterDecay = 0.12f;
    // destroy
    uint8_t driveType = kDriveClip;
    float drive = 0.3f;
    float tone = 0.7f;
    float bitmash = 0.0f;
    float shred = 0.0f;
    float shredSize = 0.02f; // s
    // amp
    float attack = 0.001f;
    float ampDecay = 10.0f; // at the top: held
    float release = 0.6f;
    float velocity = 0.7f;
    float volume = 0.8f;
    float pan = 0.0f;
    // modulation
    uint8_t stepRate = 9; // morph::kLfoSyncBeats index (1/16)
    uint8_t stepCount = 4; // 2..8
    uint8_t stepDest = kModOff;
    float stepAmount = 0.0f;
    uint8_t followDest = kModOff;
    float followAmount = 0.0f;
    morph::LfoParams lfo;
    uint8_t lfoDest = kModOff;
    float lfoAmount = 0.0f;
    // delay / reverb
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 2;
    float delayFeedback = 0.4f;
    float delayMix = 0.25f;
    uint8_t reverbType = morph::kReverbOff;
    float reverbDecay = 0.5f;
    float reverbTone = 0.5f;
    float reverbMix = 0.2f;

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

MANDX_INLINE float tauCoef(float seconds)
{
    if (seconds <= 0.00005f)
        return 0.0f;
    return pow2(-1.4426950f * kInvSr / seconds);
}

// atan2 (about 0.001 rad off): for the pipe's tuning
inline float atan2Fast(float y, float x)
{
    const float ax = x < 0.0f ? -x : x, ay = y < 0.0f ? -y : y;
    const float mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx <= 0.0f)
        return 0.0f;
    const float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax)
        r = 1.57079637f - r;
    if (x < 0.0f)
        r = 3.14159274f - r;
    return y < 0.0f ? -r : r;
}

// the slave's wave: a phase-distorted sine (CZ): the phase bent at a knee, then -cos
MANDX_INLINE float pdWave(float ph, float knee, float invKnee, float invRest)
{
    const float w = ph < knee ? 0.5f * ph * invKnee : 0.5f + 0.5f * (ph - knee) * invRest;
    return -sinTurns(w + 0.25f);
}

class Voice
{
  public:
    void init(uint32_t seed)
    {
        rng.state = seed ? seed : 1u;
        lfo.seed(seed * 2246822519u + 3u);
        reset();
    }

    void reset()
    {
        for (int i = 0; i < kPipeLen; i++)
            pipeBuf[i] = 0.0f;
        for (int i = 0; i < kShredLen; i++)
            shredBuf[i] = 0.0f;
        for (int k = 0; k < kAllpasses; k++)
            for (int j = 0; j < kApLen; j++)
                apX[k][j] = apY[k][j] = 0.0f;
        apW = 0;
        pipeW = 0;
        dampS = 0;
        phM = phS = 0;
        prevOut = 0;
        lowS = bandS = 0;
        toneS = 0;
        shredW = 0;
        shredLeft = 0;
        follow = 0;
        amp = 0;
    }

    void noteOn(const Params& p, float note, float vel)
    {
        const float v = clampf(vel, 0.0f, 1.0f);
        velGain = 1.0f - p.velocity + p.velocity * v;
        velDrive = 0.6f + 0.4f * v;
        baseNote = note;
        if (!playing)
            reset();
        snapEnv = 1.0f;
        strikeEnv = 1.0f;
        filterEnvV = 1.0f;
        for (int k = 0; k < kSteps; k++)
            stepVal[k] = rng.bipolar(); // a new sequence for this hit
        stepPos = 0;
        stepTime = 0.0f;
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

    void render(const Params& p, float bend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        const float snapCoef = tauCoef(clampf(p.snap, 0.002f, 2.0f) * 0.35f);
        const float strikeCoef = tauCoef(clampf(p.strike, 0.001f, 1.0f) * 0.35f);
        const float fEnvCoef = tauCoef(clampf(p.filterDecay, 0.003f, 3.0f) * 0.35f);
        const float attackCoef = 1.0f - tauCoef(p.attack * 0.4f);
        const float decayCoef = p.ampDecay >= Params::kAmpDecayHold - 0.01f ? 1.0f : tauCoef(p.ampDecay * 0.25f);
        const float releaseCoef = tauCoef(p.release * 0.25f);
        const float pipeMix = clampf(p.pipe, 0.0f, 1.0f);
        const float noiseLevel = clampf(p.noise, 0.0f, 1.0f);
        const float followCoefUp = 1.0f - tauCoef(0.004f), followCoefDown = 1.0f - tauCoef(0.08f);
        const bool scream = p.scream > 0.001f;

        for (int i = 0; i < n; i++)
        {
            if (controlCount <= 0)
                control(p, bend, tempo);
            controlCount--;

            // ---- the source: hard sync, the slave's reset band limited (one sample late)
            phS += incS;
            phS -= (float)(int)phS;
            phM += incM;
            float cur;
            const float xm = xmodNow != 0.0f ? xmodNow * sinTurns(phM) : 0.0f;
            if (phM >= 1.0f)
            {
                phM -= 1.0f;
                const float d = incM > 0.0f ? phM / incM : 0.0f; // how far past the reset, in samples
                float before = phS - incS * d;
                before -= before < 0.0f ? -1.0f : 0.0f;
                before = before - (float)(int)before;
                const float jump = pdWave(0.0f, knee, invKnee, invRest) - pdWave(before, knee, invKnee, invRest);
                phS = incS * d;
                cur = pdWave(phS, knee, invKnee, invRest);
                prevOut += 0.5f * jump * d * d;
                cur -= 0.5f * jump * (1.0f - d) * (1.0f - d);
            }
            else
            {
                float ph = phS + xm;
                ph -= (float)(int)(ph + 1.0f) - 1.0f; // (wrap into 0..1, xm can be negative)
                cur = pdWave(ph, knee, invKnee, invRest);
            }
            const float src = prevOut;
            prevOut = cur;
            const float noise = rng.bipolar() * noiseLevel * strikeEnv;
            const float excite = (src * strikeEnv + noise) * velGain;
            strikeEnv *= strikeCoef;
            snapEnv *= snapCoef;
            filterEnvV *= fEnvCoef;

            // ---- the pipe
            float pipeOut = 0.0f;
            if (pipeMix > 0.001f)
            {
                float rp = (float)pipeW - pipeDelay;
                rp += rp < 0.0f ? (float)kPipeLen : 0.0f;
                const int i0 = (int)rp;
                const int i1 = (i0 + 1) & (kPipeLen - 1);
                const float fr = rp - (float)i0;
                float y = pipeBuf[i0] + fr * (pipeBuf[i1] - pipeBuf[i0]);
                dampS += dampCoef * (y - dampS);
                y = dampS;
                // the stretched allpasses: (a + z^-M) / (1 + a z^-M)
                const int rdIdx = (apW - apM) & (kApLen - 1);
#pragma GCC unroll 4
                for (int k = 0; k < kAllpasses; k++)
                {
                    const float o = apA * y + apX[k][rdIdx] - apA * apY[k][rdIdx];
                    apX[k][apW] = y;
                    apY[k][apW] = o;
                    y = o;
                }
                apW = (apW + 1) & (kApLen - 1);
                if (rattleNow > 0.001f)
                {
                    // a clipper in the loop: the ring buzzes and breaks up
                    const float c = softClip(y * (1.0f + 6.0f * rattleNow) + 0.25f * rattleNow) - softClip(0.25f * rattleNow);
                    y += rattleNow * (c / (1.0f + 2.0f * rattleNow) - y);
                }
                pipeOut = y;
                pipeBuf[pipeW] = excite + pipeGain * y;
                pipeW = (pipeW + 1) & (kPipeLen - 1);
            }
            float x = (1.0f - pipeMix) * src * velGain * 0.7f + pipeMix * pipeOut * 1.2f;

            // ---- the scream filter (drive inside the loop)
            {
                const float in = scream ? x * screamGain : x;
                const float hp = (in - (svfK + svfG) * bandS - lowS) * svfD;
                const float bp = svfG * hp + bandS;
                bandS = svfG * hp + bp;
                if (scream)
                    bandS = softClip(bandS);
                const float lp = svfG * bp + lowS;
                lowS = svfG * bp + lp;
                x = p.filterMode == kFilterLow ? lp : (p.filterMode == kFilterBand ? bp : hp);
                if (scream)
                    x *= screamMakeup;
            }

            // ---- destroy
            if (driveNow > 0.001f)
            {
                const float v = x * driveGain;
                float w;
                if (p.driveType == kDriveFold)
                    w = sinTurns(v * 0.25f); // a sine fold
                else if (p.driveType == kDriveRectify)
                {
                    const float c = softClip(v);
                    w = 1.4f * (c < 0.0f ? -c : c) - 0.6f + 0.3f * c;
                }
                else
                    w = clampf(v * 1.2f, -1.0f, 1.0f);
                x = w * driveMakeup;
                toneS += toneCoef * (x - toneS);
                x = toneS;
            }
            if (bitmashNow > 0.001f)
            {
                const int32_t q = (int32_t)(clampf(x, -1.0f, 1.0f) * 32767.0f);
                const int32_t m = q ^ ((q >> mashShift) & mashMask);
                x += bitmashNow * ((float)m * (1.0f / 32767.0f) - x);
            }
            // shred: record; now and then repeat the last slice a few times
            shredBuf[shredW] = x;
            shredW = (shredW + 1) & (kShredLen - 1);
            if (shredNow > 0.001f)
            {
                if (shredLeft > 0)
                {
                    x = shredBuf[(shredStart + shredPos) & (kShredLen - 1)];
                    if (++shredPos >= shredSize)
                    {
                        shredPos = 0;
                        shredLeft--;
                    }
                }
                else if (--shredWait <= 0)
                {
                    shredWait = shredSize;
                    if (rng.unipolar() < shredNow * 0.6f)
                    {
                        shredStart = (shredW - shredSize + kShredLen) & (kShredLen - 1);
                        shredPos = 0;
                        shredLeft = 1 + (int)(rng.unipolar() * (1.0f + shredNow * 6.0f));
                    }
                }
            }

            // ---- the amp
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
            const float level = x * amp * volNow;
            const float a = level < 0.0f ? -level : level;
            follow += (a > follow ? followCoefUp : followCoefDown) * (a - follow);
            const float y = softClip(level * kLevel * 1.5f) * 0.6667f;
            outL[i] += y * panL;
            outR[i] += y * panR;
            peak = peak * 0.9995f + (y < 0 ? -y : y) * 0.0005f;
        }
        if ((attackDone && amp < 0.0001f) || (!gate && peak < 0.00001f))
            playing = false;
    }

  private:
    static constexpr float kLevel = 0.42f;

    void control(const Params& p, float bend, float tempo)
    {
        controlCount = kControl;
        // the sources
        const float lfoV = lfo.advance(p.lfo, tempo, 0.0f, kControl) * p.lfoAmount;
        // the step sequence: in time with the tempo
        const int si = p.stepRate < morph::kLfoSyncCount && p.stepRate > 0 ? p.stepRate : 9;
        const float bpm = tempo > 20.0f ? tempo : 120.0f;
        const float stepSamples = morph::kLfoSyncBeats[si] * 60.0f / bpm * kSr;
        stepTime += (float)kControl;
        if (stepTime >= stepSamples)
        {
            stepTime -= stepSamples;
            const int count = p.stepCount < 2 ? 2 : (p.stepCount > kSteps ? kSteps : p.stepCount);
            stepPos = (stepPos + 1) % count;
        }
        const float stepV = stepVal[stepPos] * p.stepAmount;
        const float followV = clampf(follow * 3.0f, 0.0f, 1.0f) * p.followAmount;
        float mod[kModDestCount] = {};
        mod[p.lfoDest < kModDestCount ? p.lfoDest : 0] += lfoV;
        mod[p.stepDest < kModDestCount ? p.stepDest : 0] += stepV;
        mod[p.followDest < kModDestCount ? p.followDest : 0] += followV;

        // the source's pitch, sync, shape, xmod
        const float semis = baseNote - 69.0f + p.tune + p.fine * 0.01f + bend + p.pitchSnap * snapEnv + 12.0f * mod[kModPitch];
        const float f0 = 440.0f * pow2(semis * (1.0f / 12.0f));
        incM = clampf(f0 * kInvSr, 0.0f, 0.45f);
        const float syncOct = p.sweep * snapEnv + 2.0f * mod[kModSync];
        incS = clampf(f0 * clampf(p.sync, 1.0f, 16.0f) * pow2(syncOct) * kInvSr, 0.0f, 0.45f);
        const float shape = clampf(p.shape + mod[kModShape], 0.0f, 1.0f);
        knee = 0.5f - 0.47f * shape;
        invKnee = 1.0f / knee;
        invRest = 1.0f / (1.0f - knee);
        xmodNow = clampf(p.xmod + mod[kModXmod], 0.0f, 1.0f) * 0.5f;

        // the pipe: its length (less the allpasses' own delay), its loop gain from the decay
        stiffNow = clampf(p.stiffness + mod[kModStiffness], 0.0f, 1.0f);
        // stiffness: the allpasses stretched longer and their coefficient up (more dispersion)
        apM = 1 + (int)(stiffNow * (float)(kApLen - 2) + 0.5f);
        apA = -0.7f * stiffNow;
        const float pf = clampf(f0 * clampf(p.pipeRatio, 0.125f, 8.0f) * pow2(mod[kModPipePitch]), 22.0f, 8000.0f);
        dampCoef = 1.0f - 0.85f * clampf(p.damp, 0.0f, 1.0f);
        // the loop's delay at the pipe's own pitch: the line, plus what the allpasses and the damping
        // add there (their phase delay), so the note is in tune however stiff it is
        const float w = 6.2831853f * pf * kInvSr;
        const float th = (float)apM * w;
        const float st = sinTurns(th * 0.15915494f), ct = sinTurns(th * 0.15915494f + 0.25f);
        float apPhase = atan2Fast(-st, apA + ct) - atan2Fast(-apA * st, 1.0f + apA * ct); // (negative)
        if (apPhase > 0.0f)
            apPhase -= 6.2831853f;
        const float apDelay = (float)kAllpasses * (-apPhase / w);
        const float sw = sinTurns(w * 0.15915494f), cw = sinTurns(w * 0.15915494f + 0.25f);
        const float lpDelay = atan2Fast((1.0f - dampCoef) * sw, 1.0f - (1.0f - dampCoef) * cw) / w;
        const float periodSamples = kSr / pf;
        float delay = periodSamples - apDelay - lpDelay;
        while (delay < 2.0f)
            delay += periodSamples; // (a whole period more: the same pitch)
        pipeDelay = clampf(delay, 2.0f, (float)(kPipeLen - 2));
        const float period = (pipeDelay + apDelay + lpDelay) * kInvSr;
        pipeGain = pow2(-9.9657842f * period / clampf(p.pipeDecay, 0.01f, 20.0f)); // -60 dB over the decay
        rattleNow = clampf(p.rattle + mod[kModRattle], 0.0f, 1.0f);

        // the scream filter
        const float fc = clampf(p.cutoff * pow2(4.0f * (p.filterEnv * filterEnvV + mod[kModCutoff])), 30.0f, 18000.0f);
        svfG = morph::prewarp(fc);
        svfK = 2.0f - 1.95f * clampf(p.reso, 0.0f, 1.0f);
        svfD = 1.0f / (1.0f + svfK * svfG + svfG * svfG);
        screamGain = 1.0f + 6.0f * clampf(p.scream, 0.0f, 1.0f) * velDrive;
        screamMakeup = 1.0f / (1.0f + 1.5f * clampf(p.scream, 0.0f, 1.0f));

        // destroy
        driveNow = clampf(p.drive + mod[kModDrive], 0.0f, 1.0f);
        driveGain = 1.0f + 30.0f * driveNow * driveNow * velDrive;
        driveMakeup = 1.0f / (1.0f + 0.8f * driveNow);
        toneCoef = 1.0f - tauCoef(1.0f / (6.2831853f * (600.0f * pow2(5.0f * clampf(p.tone, 0.0f, 1.0f)))));
        bitmashNow = clampf(p.bitmash + mod[kModBitmash], 0.0f, 1.0f);
        mashShift = 1 + (int)((1.0f - bitmashNow) * 6.0f);
        mashMask = 0x7FFF >> (int)((1.0f - bitmashNow) * 8.0f);
        shredNow = clampf(p.shred + mod[kModShred], 0.0f, 1.0f);
        shredSize = (int)clampf(clampf(p.shredSize, 0.002f, 0.045f) * kSr, 32.0f, (float)(kShredLen - 16));
        volNow = clampf(1.0f + mod[kModVolume], 0.0f, 2.0f) * p.volume;
        const float pan = clampf(p.pan + mod[kModPan], -1.0f, 1.0f);
        panL = pan <= 0.0f ? 1.0f : 1.0f - pan;
        panR = pan >= 0.0f ? 1.0f : 1.0f + pan;
    }

    morph::Rng rng;
    morph::Lfo lfo;
    float pipeBuf[kPipeLen];
    float shredBuf[kShredLen];
    float apX[kAllpasses][kApLen], apY[kAllpasses][kApLen];
    int apW = 0, apM = 1;
    int pipeW = 0, shredW = 0;
    float phM = 0, phS = 0, incM = 0, incS = 0, prevOut = 0;
    float knee = 0.5f, invKnee = 2.0f, invRest = 2.0f, xmodNow = 0;
    float snapEnv = 0, strikeEnv = 0, filterEnvV = 0;
    float pipeDelay = 100, pipeGain = 0, dampCoef = 1, dampS = 0, apA = 0, stiffNow = 0, rattleNow = 0;
    float svfG = 0.5f, svfK = 1.4f, svfD = 0.5f, lowS = 0, bandS = 0, screamGain = 1, screamMakeup = 1;
    float driveNow = 0, driveGain = 1, driveMakeup = 1, toneCoef = 1, toneS = 0;
    float bitmashNow = 0;
    int mashShift = 1;
    int32_t mashMask = 0;
    float shredNow = 0;
    int shredSize = 512, shredStart = 0, shredPos = 0, shredLeft = 0, shredWait = 0;
    float stepVal[kSteps] = {};
    int stepPos = 0;
    float stepTime = 0;
    float follow = 0;
    float amp = 0, velGain = 1, velDrive = 1, baseNote = 60, peak = 0, volNow = 1;
    float panL = 1, panR = 1;
    int controlCount = 0;
    bool gate = false, playing = false, attackDone = true;
};

} // namespace mandx

#endif
