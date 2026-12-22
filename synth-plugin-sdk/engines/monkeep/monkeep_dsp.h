// MONKEE P - GibGob OS synth engine: a warm, dreamy electric piano. The DSP core,
// used by the plugin (monkeep.cpp) and by the tests and WAV previews on the computer.
//
// A voice is modal: the struck tine and its tone bar are a handful of damped resonators,
// each a two-multiply complex rotation (no tables, no filters), started by the hammer:
//   tine      the fundamental, ringing long
//   bar       the tone bar: the same note a few cents off, ringing longer (the slow beating)
//   octave    2nd and 3rd harmonics: the body
//   ping      two inharmonic tine overtones (7.1x, 14.6x): the glassy attack, quickly gone
//   bloom     a soft pad of two pure partials that swells in under the note while the key
//             is held: the dreamy part
// then: hammer felt (a softer onset), the pickup (an uneven curve: even harmonics, "bark"
// when hit hard), warm saturation, a gentle two-pole low-pass that follows key and velocity,
// the damper on release, a slow analog drift.
// Two LFOs (shape, rate, sync, trig, destination, amount). In Free they share one phase, so a
// chord trembles together.
// The instrument (all voices together): tape (wow, flutter, saturation), a stereo ensemble
// (three modulated delay taps per side) and MORPHANGUTAN's delay and reverb (morph::Fx).
// MIT License, part of GibGob OS.

#pragma once

#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace monk
{

using morph::clampf;
using morph::finiteBits;
using morph::kInvSampleRate;
using morph::kSampleRate;
using morph::pow2;
using morph::sinTurns;

static constexpr int kControl = 16; // modulation every 16 samples
static constexpr int kModes = 6;    // tine, bar, 2nd, 3rd, ping, ping 2
static constexpr int kBlooms = 2;

// what an LFO moves (in a voice)
enum Dest : uint8_t
{
    kDestOff = 0,
    kDestPitch,   // +-1 semitone
    kDestTremolo, // volume
    kDestPan,     // autopan (the suitcase's stereo tremolo)
    kDestTone,    // the low-pass, +-2 octaves
    kDestBark,
    kDestTine,    // the ping
    kDestBloom,
    kDestWarmth,
    kDestBeat,    // the tone bar's detune
    kDestCount
};

struct LfoParams
{
    uint8_t shape = morph::kLfoSine;
    float rateHz = 3.0f;
    uint8_t sync = 0;
    uint8_t trig = morph::kLfoTrigFree;
    uint8_t dest = kDestOff;
    float amount = 0.0f; // -1..1
};

struct Params
{
    // tines
    float tine = 0.85f;     // the fundamental
    float bar = 0.55f;      // the tone bar
    float beat = 0.35f;     // the bar's detune: slow (0) .. fast beating (1)
    float harmonics = 0.35f; // 2nd and 3rd
    float ping = 0.35f;     // the glassy overtones
    float hardness = 0.5f;  // how much velocity brightens the strike
    float felt = 0.35f;     // softer onset
    float tune = 0.0f;      // semitones
    float fine = 0.0f;      // cents
    // bloom
    float bloom = 0.25f;    // the pad under the note
    float bloomTime = 1.2f; // its swell, seconds
    float bloomOctave = 1.0f; // 0: at the note, 1: an octave up (crossfade between)
    // tone
    float bark = 0.3f;
    float warmth = 0.55f;
    float brightness = 4200.0f; // Hz
    float velBright = 0.5f;
    float keyTrack = 0.5f;
    float drift = 0.25f;
    // keys
    float decay = 0.55f;   // 0..1: ~1 s .. ~12 s at middle C
    float release = 0.45f; // seconds
    float velToAmp = 0.7f;
    float volume = 0.8f;
    float pan = 0.0f;
    float spread = 0.3f;
    // two LFOs: a gentle stereo autopan and a slow tape-like pitch sway
    LfoParams lfo[2];
    // instrument effects
    float tape = 0.3f;     // wow + flutter + saturation
    float tapeRate = 0.5f; // wow speed, Hz
    float ensemble = 0.45f;
    float ensembleRate = 0.6f;
    float ensembleDepth = 0.5f;
    float width = 0.7f;
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 7; // 1/8D
    float delayFeedback = 0.35f;
    float delayMix = 0.2f;
    uint8_t reverbType = morph::kReverbPlate;
    float reverbDecay = 0.72f;
    float reverbTone = 0.4f;
    float reverbMix = 0.3f;

    Params()
    {
        lfo[0] = LfoParams{ morph::kLfoSine, 3.2f, 0, morph::kLfoTrigFree, kDestPan, 0.35f };
        lfo[1] = LfoParams{ morph::kLfoSmoothRandom, 0.4f, 0, morph::kLfoTrigFree, kDestPitch, 0.06f };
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
    bool wantsModFx() const { return tape > 0.001f || ensemble > 0.001f; }
    bool wantsSpaceFx() const { return delayType != morph::kDelayOff || reverbType != morph::kReverbOff; }
};

// a smooth saturation that never flattens the peaks
inline float warmSat(float x)
{
    return x / sqrtf(1.0f + x * x);
}

// exp(-1 / (seconds * sr)) per sample
inline float decayCoef(float seconds)
{
    if (seconds < 0.0005f)
        seconds = 0.0005f;
    const float x = kInvSampleRate / seconds;
    return x < 0.05f ? 1.0f - x + 0.5f * x * x : pow2(-x * 1.4426950f);
}

// one-pole factor for a cutoff (w / (1 + w): close enough below a quarter of the rate)
inline float onePole(float hz)
{
    const float w = 6.2831853f * clampf(hz, 10.0f, 18000.0f) * kInvSampleRate;
    return w / (1.0f + w);
}

// the LFOs' shared phase in Free (all voices of the instrument tremble together)
struct SharedLfo
{
    static float* phase()
    {
        static float p[2] = { 0.0f, 0.0f };
        return p;
    }
};

class Voice
{
  public:
    void init(uint32_t seed)
    {
        rng.state = seed * 2654435761u + 0x9E37u;
        if (!rng.state)
            rng.state = 1;
        for (int k = 0; k < 2; ++k)
            lfo[k].seed(seed * 2246822519u + 7u * (uint32_t)k + 3u);
        driftNow = driftNext = 0.0f;
        driftPhase = 0.0f;
        playing = false;
    }

    bool active() const { return playing; }

    void noteOn(const Params& p, float note, float velocity)
    {
        const bool wasPlaying = playing;
        vel = clampf(velocity, 0.0f, 1.0f);
        baseNote = note;
        gate = true;
        playing = true;
        age = 0;
        quietBlocks = 0;
        // a hit is never quite the same: a hair of tuning and brightness
        hitDetune = rng.bipolar() * 1.5f; // cents
        hitBright = 1.0f + 0.08f * rng.bipolar();
        const float key = note - 60.0f;
        // low notes ring longer
        keyScale = clampf(pow2(-key * (1.0f / 30.0f)), 0.25f, 3.0f);
        const float tau = (0.9f + p.decay * p.decay * 11.0f) * keyScale;
        // per mode: how long it rings
        const float tauMul[kModes] = { 1.0f, 1.35f, 0.55f, 0.35f, 0.06f, 0.025f };
        for (int m = 0; m < kModes; ++m)
            modeDecay[m] = decayCoef(tau * tauMul[m]);
        // the hammer: a hard hit excites the upper modes more
        const float strike = clampf(vel * (0.45f + 1.1f * p.hardness), 0.0f, 1.4f);
        const float lev[kModes] = { p.tine, p.bar * 0.7f, p.harmonics * 0.45f * (0.4f + 0.6f * strike),
                                    p.harmonics * 0.25f * strike * strike,
                                    p.ping * 0.5f * strike * strike * (1.0f - 0.6f * p.felt),
                                    p.ping * 0.22f * strike * strike * strike * (1.0f - 0.8f * p.felt) };
        for (int m = 0; m < kModes; ++m)
        {
            // struck again while ringing: the new hit adds to what rings (a damped restart)
            const float keep = wasPlaying ? 0.35f : 0.0f;
            re[m] *= keep;
            im[m] *= keep;
            re[m] += lev[m]; // a cosine start would click: start at 0 phase and rise (re = amplitude)
            // (re, im) rotates: output is im, which starts at 0
        }
        // bloom: from silence
        if (!wasPlaying)
        {
            for (int b = 0; b < kBlooms; ++b)
            {
                bre[b] = 1.0f;
                bim[b] = 0.0f;
            }
            bloomEnv = 0.0f;
            lp1 = lp2 = 0.0f;
            dcX = dcY = 0.0f;
            relEnv = 1.0f;
            onset = 0.0f;
        }
        relEnv = 1.0f;
        onset = wasPlaying ? onset * 0.5f : 0.0f;
        onsetCoef = 1.0f - decayCoef(0.0008f + 0.006f * p.felt * (1.2f - 0.5f * vel));
        for (int k = 0; k < 2; ++k)
        {
            if (p.lfo[k].trig == morph::kLfoTrigFree)
                lfo[k].phase = SharedLfo::phase()[k];
            lfo[k].noteOn(p.lfo[k].trig);
        }
        lastPitch = -1000.0f; // the coefficients again
    }

    void noteOff(const Params& p)
    {
        gate = false;
        relCoef = decayCoef(clampf(p.release, 0.01f, 4.0f) * 0.4f);
    }

    // pitchBend in semitones, tempo in BPM (LFO sync)
    void render(const Params& p, float pitchBend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        float peak = 0.0f;
        for (int s = 0; s < n; s += kControl)
        {
            const int len = n - s < kControl ? n - s : kControl;
            control(p, pitchBend, tempo, len);
            peak = renderChunk(p, outL + s, outR + s, len, peak);
        }
        age += n;
        // ended: the release faded out, or the note rang out
        const bool quiet = peak < 0.00012f;
        quietBlocks = quiet ? quietBlocks + 1 : 0;
        if ((!gate && relEnv < 0.0003f) || (age > 4410 && quietBlocks > 8 && (!gate || p.bloom < 0.001f)))
            playing = false;
    }

  private:
    void control(const Params& p, float pitchBend, float tempo, int len)
    {
        // the LFOs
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
        // the drift: a slow smooth wander, cents
        driftPhase += 0.35f * kInvSampleRate * (float)len;
        if (driftPhase >= 1.0f)
        {
            driftPhase -= 1.0f;
            driftNow = driftNext;
            driftNext = rng.bipolar();
        }
        const float dw = 0.5f - 0.5f * sinTurns(driftPhase * 0.5f + 0.25f);
        const float drift = (driftNow + (driftNext - driftNow) * dw) * p.drift * 9.0f;

        const float pitch = baseNote + p.tune + (p.fine + hitDetune + drift) * 0.01f + pitchBend + mod[kDestPitch];
        const float beat = clampf(p.beat + mod[kDestBeat], 0.0f, 1.0f);
        if (absDiff(pitch, lastPitch) > 0.0005f || absDiff(beat, lastBeat) > 0.002f)
        {
            lastPitch = pitch;
            lastBeat = beat;
            const float f0 = 440.0f * pow2((pitch - 69.0f) * (1.0f / 12.0f));
            // tine, bar (a few cents off), 2nd, 3rd (stretched a little), the tine overtones
            const float ratio[kModes] = { 1.0f, 1.0f + 0.0006f + 0.0045f * beat * beat, 2.0f, 3.006f, 7.11f, 14.64f };
            for (int m = 0; m < kModes; ++m)
            {
                const float f = f0 * ratio[m];
                const float t = f * kInvSampleRate;
                modeOn[m] = f < 16000.0f;
                // the sine approximation is not exactly on the unit circle: put it there, or a
                // long ring would grow instead of decay
                const float c = sinTurns(t + 0.25f), sn = sinTurns(t);
                const float r = modeDecay[m] / sqrtf(c * c + sn * sn);
                cr[m] = r * c;
                ci[m] = r * sn;
            }
            const float bo = clampf(p.bloomOctave, 0.0f, 1.0f);
            const float bRatio[kBlooms] = { 1.0f + bo + 0.0023f, 1.0f + bo * 2.0f - 0.0019f };
            for (int b = 0; b < kBlooms; ++b)
            {
                const float t = f0 * bRatio[b] * kInvSampleRate;
                const float tt = t < 0.45f ? t : 0.45f;
                const float c = sinTurns(tt + 0.25f), sn = sinTurns(tt);
                const float nrm = 1.0f / sqrtf(c * c + sn * sn);
                bcr[b] = c * nrm;
                bci[b] = sn * nrm;
            }
            fNow = f0;
        }
        // the bloom's swell (held) and fade (let go)
        const float bloomTarget = gate ? 1.0f : 0.0f;
        const float bc = 1.0f - decayCoef(gate ? clampf(p.bloomTime, 0.02f, 8.0f) * 0.4f
                                                : clampf(p.release, 0.01f, 4.0f) * 0.6f);
        for (int i = 0; i < len; ++i)
            bloomEnv += (bloomTarget - bloomEnv) * bc;
        // keep the bloom's rotation on the unit circle
        for (int b = 0; b < kBlooms; ++b)
        {
            const float g = 1.5f - 0.5f * (bre[b] * bre[b] + bim[b] * bim[b]);
            bre[b] *= g;
            bim[b] *= g;
        }
        const float bloomAmt = clampf(p.bloom + mod[kDestBloom], 0.0f, 1.0f);
        bloomGain = bloomEnv * bloomAmt * bloomAmt * 0.45f * (0.5f + 0.5f * vel);
        // pickup, warmth, tone
        const float barkAmt = clampf(p.bark + mod[kDestBark], 0.0f, 1.0f);
        pickA = barkAmt * (0.25f + 0.75f * vel) * 1.6f;
        const float warm = clampf(p.warmth + mod[kDestWarmth], 0.0f, 1.0f);
        satIn = 0.6f + warm * 2.2f;
        satNorm = 1.0f / warmSat(satIn);
        pingMod = clampf(1.0f + mod[kDestTine] * 2.0f, 0.0f, 3.0f);
        const float key = baseNote - 60.0f;
        float cutoff = p.brightness * hitBright * pow2(p.keyTrack * key * (1.0f / 12.0f) +
                       p.velBright * (vel - 0.65f) * 2.5f + mod[kDestTone] * 2.0f) * (1.0f - 0.3f * warm);
        if (cutoff < fNow * 1.5f)
            cutoff = fNow * 1.5f; // never below the note
        lpA = onePole(cutoff);
        // amp, pan
        float g = (1.0f - p.velToAmp) + p.velToAmp * vel * (0.4f + 0.6f * vel);
        g *= p.volume * 0.26f * clampf(1.0f + mod[kDestTremolo], 0.0f, 2.0f);
        const float pan = clampf(p.pan + p.spread * key * (1.0f / 30.0f) + mod[kDestPan], -1.0f, 1.0f);
        const float targL = g * sqrtf(0.5f * (1.0f - pan)) * 1.4142135f;
        const float targR = g * sqrtf(0.5f * (1.0f + pan)) * 1.4142135f;
        // ramp to the new gains over the chunk (no zipper)
        stepL = (targL - gainL) / (float)len;
        stepR = (targR - gainR) / (float)len;
    }

    float renderChunk(const Params& p, float* l, float* r, int len, float peak)
    {
        (void)p;
        for (int i = 0; i < len; ++i)
        {
            // the modes
            float x = 0.0f;
            for (int m = 0; m < kModes; ++m)
            {
                const float nr = re[m] * cr[m] - im[m] * ci[m];
                const float ni = re[m] * ci[m] + im[m] * cr[m];
                re[m] = nr;
                im[m] = ni;
                if (modeOn[m])
                    x += m >= 4 ? ni * pingMod : ni;
            }
            // the felt: the strike's onset
            onset += (1.0f - onset) * onsetCoef;
            x *= onset;
            // the pickup: uneven (x + a x^2), then the DC taken out again
            float y = x + pickA * x * x;
            dcY = y - dcX + 0.9995f * dcY;
            dcX = y;
            y = dcY;
            // the bloom under it, then warm saturation
            float b = 0.0f;
            for (int k = 0; k < kBlooms; ++k)
            {
                const float nr = bre[k] * bcr[k] - bim[k] * bci[k];
                const float ni = bre[k] * bci[k] + bim[k] * bcr[k];
                bre[k] = nr;
                bim[k] = ni;
                b += ni;
            }
            y += b * bloomGain;
            y = warmSat(y * satIn) * satNorm;
            // two-pole low-pass
            lp1 += (y - lp1) * lpA;
            lp2 += (lp1 - lp2) * lpA;
            float o = lp2;
            if (!gate)
            {
                relEnv *= relCoef;
                o *= relEnv;
            }
            gainL += stepL;
            gainR += stepR;
            l[i] += o * gainL;
            r[i] += o * gainR;
            const float a = o < 0.0f ? -o : o;
            if (a > peak)
                peak = a;
        }
        // a broken number never stays in the voice
        if (!finiteBits(lp2) || !finiteBits(re[0]) || !finiteBits(bre[0]))
            reset();
        return peak;
    }

    void reset()
    {
        for (int m = 0; m < kModes; ++m)
            re[m] = im[m] = 0.0f;
        for (int b = 0; b < kBlooms; ++b)
        {
            bre[b] = 1.0f;
            bim[b] = 0.0f;
        }
        lp1 = lp2 = dcX = dcY = 0.0f;
        playing = false;
    }

    static float absDiff(float a, float b) { return a > b ? a - b : b - a; }

    morph::Rng rng;
    morph::Lfo lfo[2];
    float re[kModes] = {}, im[kModes] = {}, cr[kModes] = {}, ci[kModes] = {}, modeDecay[kModes] = {};
    bool modeOn[kModes] = {};
    float bre[kBlooms] = { 1.0f, 1.0f }, bim[kBlooms] = {}, bcr[kBlooms] = { 1.0f, 1.0f }, bci[kBlooms] = {};
    float bloomEnv = 0.0f, bloomGain = 0.0f;
    float vel = 0.8f, baseNote = 60.0f, keyScale = 1.0f, hitDetune = 0.0f, hitBright = 1.0f;
    float lastPitch = -1000.0f, lastBeat = -1.0f, fNow = 261.6f;
    float onset = 0.0f, onsetCoef = 0.1f;
    float pickA = 0.0f, satIn = 1.0f, satNorm = 1.0f, pingMod = 1.0f, lpA = 0.5f;
    float lp1 = 0.0f, lp2 = 0.0f, dcX = 0.0f, dcY = 0.0f;
    float relEnv = 1.0f, relCoef = 0.999f;
    float gainL = 0.0f, gainR = 0.0f, stepL = 0.0f, stepR = 0.0f;
    float driftNow = 0.0f, driftNext = 0.0f, driftPhase = 0.0f;
    uint32_t age = 0;
    int quietBlocks = 0;
    bool gate = false, playing = false;
};

// ------------------------------------------------------------------ instrument effects

// tape (wow, flutter, warm saturation, a softened top) then a stereo ensemble: three delay taps
// per side, each moved by a slow and a fast sine at their own phases (the string-machine
// shimmer, smoother than one chorus voice). One float delay line per side.
class ModFx
{
  public:
    static constexpr int kSize = 2048; // per side, 46 ms
    static constexpr int kMemoryBytes = kSize * 2 * (int)sizeof(float);

    void attach(void* mem)
    {
        if (!mem)
            return;
        buf[0] = (float*)mem;
        buf[1] = buf[0] + kSize;
        memset(mem, 0, kMemoryBytes);
        pos = 0;
        primed = false;
    }
    bool ready() const { return buf[0] != nullptr; }

    void process(const Params& p, float* l, float* r, int n)
    {
        const float tape = clampf(p.tape, 0.0f, 1.0f);
        const float ens = clampf(p.ensemble, 0.0f, 1.0f);
        // tape saturation and its top needs no memory
        if (tape > 0.001f)
        {
            const float drive = 1.0f + tape * 1.8f;
            const float norm = 1.0f / warmSat(drive);
            const float a = onePole(16000.0f - tape * 9000.0f);
            for (int i = 0; i < n; ++i)
            {
                tl += (warmSat(l[i] * drive) * norm - tl) * a;
                tr += (warmSat(r[i] * drive) * norm - tr) * a;
                l[i] = tl * tape + l[i] * (1.0f - tape);
                r[i] = tr * tape + r[i] * (1.0f - tape);
            }
        }
        if (!ready() || (ens < 0.001f && tape < 0.001f))
        {
            return;
        }
        // control: every 16 samples
        const float wowDepth = tape * tape * 26.0f;    // samples (~0.6 ms: a few cents)
        const float flutDepth = tape * 2.2f;           // samples
        const float ensDepth = 6.0f + 60.0f * clampf(p.ensembleDepth, 0.0f, 1.0f); // samples
        const float wowInc = clampf(p.tapeRate, 0.05f, 4.0f) * kInvSampleRate;
        const float ensInc = clampf(p.ensembleRate, 0.05f, 6.0f) * kInvSampleRate;
        const bool voicesOn = ens > 0.0f;
        const float width = clampf(p.width, 0.0f, 1.0f);
        for (int s = 0; s < n; s += 16)
        {
            const int len = n - s < 16 ? n - s : 16;
            wowPh += wowInc * (float)len;
            flutPh += 9.3f * kInvSampleRate * (float)len;
            ensPh += ensInc * (float)len;
            fastPh += 5.7f * kInvSampleRate * (float)len;
            wowPh -= (float)(int)wowPh;
            flutPh -= (float)(int)flutPh;
            ensPh -= (float)(int)ensPh;
            fastPh -= (float)(int)fastPh;
            // the tape's wobble: the same on both sides (the whole tape slows)
            const float wob = wowDepth * (0.5f + 0.5f * sinTurns(wowPh)) + flutDepth * (0.5f + 0.5f * sinTurns(flutPh));
            // The dry tape head is shared. Ramp each read position between
            // control ticks to remove the 16-frame pitch staircase.
            float step[2][4];
            const float inv = 1.0f / len;
            for (int c = 0; c < 2; ++c)
            {
                const float dryHead = 24.0f + wob;
                if (!primed)
                    head[c][0] = dryHead;
                step[c][0] = (dryHead - head[c][0]) * inv;
                if (!voicesOn)
                    continue;
                for (int t = 0; t < 3; ++t)
                {
                    const float ph = (float)t * (1.0f / 3.0f) + (c ? 0.5f / 3.0f : 0.0f);
                    const float target = 180.0f + (float)t * 37.0f + wob +
                                       ensDepth * (0.5f + 0.5f * sinTurns(ensPh + ph)) +
                                       ensDepth * 0.08f * sinTurns(fastPh + ph * 1.7f);
                    if (!primed || !hadEnsemble)
                        head[c][t + 1] = target;
                    step[c][t + 1] = (target - head[c][t + 1]) * inv;
                }
            }
            primed = true;
            hadEnsemble = voicesOn;
            // how much of the ensemble, and how the taps spread over the sides
            const float wet = ens * 0.75f;
            const float dry = 1.0f - ens * 0.35f;
            for (int i = s; i < s + len; ++i)
            {
                buf[0][pos] = l[i];
                buf[1][pos] = r[i];
                float out[2];
                for (int c = 0; c < 2; ++c)
                {
                    float sum = 0.0f;
                    if (voicesOn)
                    {
                        for (int t = 1; t < 4; ++t)
                        {
                            head[c][t] += step[c][t];
                            sum += read(c, head[c][t]);
                        }
                    }
                    head[c][0] += step[c][0];
                    out[c] = read(c, head[c][0]) * dry + sum * (wet * (1.0f / 3.0f));
                }
                // width: the ensemble's sides apart (1) or together (0)
                const float mid = 0.5f * (out[0] + out[1]);
                const float side = 0.5f * (out[0] - out[1]) * (0.3f + 1.0f * width);
                l[i] = mid + side;
                r[i] = mid - side;
                pos = (pos + 1) & (kSize - 1);
            }
        }
        // a broken number never stays in the line
        if (!finiteBits(l[n - 1]) || !finiteBits(r[n - 1]))
        {
            memset(buf[0], 0, kMemoryBytes);
            for (int i = 0; i < n; ++i)
                l[i] = r[i] = 0.0f;
        }
    }

  private:
    float read(int c, float delay) const
    {
        float rp = (float)pos - delay;
        if (rp < 0.0f)
            rp += (float)kSize;
        const int i0 = (int)rp;
        const float fr = rp - (float)i0;
        const float a = buf[c][i0 & (kSize - 1)];
        const float b = buf[c][(i0 + 1) & (kSize - 1)];
        return a + (b - a) * fr;
    }

    float* buf[2] = { nullptr, nullptr };
    int pos = 0;
    bool primed = false, hadEnsemble = false;
    float head[2][4] = {};
    float wowPh = 0.0f, flutPh = 0.3f, ensPh = 0.0f, fastPh = 0.6f;
    float tl = 0.0f, tr = 0.0f;
};

} // namespace monk
