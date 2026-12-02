// MANDRILL W - GibGob OS wavetable synth: the DSP core (no SDK here: also used by the tests).
//
// The MANDRILL brief (weird, wild, metallic) built on wavetables. A note goes through:
//   Tables   eight banks of eight frames, made on the device when the synth loads (no files): Classic
//            (sine .. saw .. square .. thin pulse), Sync (a hard-sync sweep), Vox (vowels), Glass
//            (Fibonacci partials), Metal (prime partials, a moving comb), Fractal (self-similar
//            spectra), Bit (stepped sines) and Chaos (random spectra). Every frame is stored band
//            limited at nine levels, one per octave (mipmaps): a note reads the two levels that fit
//            its pitch and crossfades them, so nothing folds back below about 15 kHz, at any pitch,
//            through any warp. Position glides through the frames (crossfaded, smoothed per sample).
//   Warp     bends the phase the table is read with: Bend (a smooth phase distortion), Squeeze (the
//            cycle squashed into part of the period, eased in and out: formants), Sync (a band-limited
//            hard sync) and Feedback (the oscillator modulating itself: growl, then noise). The phase
//            maps have no corners, and the level read is picked for the fastest the warp makes the
//            phase run, so warps stay clean too (at the very top of the keyboard they ease off).
//   B        a second table oscillator (same bank, its own pitch and position): mixed in, ring
//            modulating A, or phase modulating it (PM).
//   Swarm    A is played twice, detuned apart and spread left and right, the two reading slightly
//            different positions: wide, alive.
//   Filter   a stereo state-variable filter (low, band, high pass, notch) with Grit (drive inside
//            its loop), key tracking and its own envelope.
//   Destroy  Soft / Fold / Rectify drive with Tone, and Crush (fewer samples and fewer bits).
// Modulation: a Scan envelope on the position, Step (a random step sequence, new on every note, in
// time with the tempo), Drift (a Lorenz attractor: smooth chaos, different on every voice) and the
// GibGob LFO (with Hold).
//
// Memory: the tables are made once and shared by every voice (8 x 8 frames x 4251 int16 samples,
// 531 KB); a voice itself holds no buffers. Float only, cheap trigonometry in the audio.
// MIT License, part of GibGob OS.

#ifndef MANDRILLW_DSP_H_
#define MANDRILLW_DSP_H_

#include "morphangutan/morph_dsp.h"

#include <math.h>
#include <new>
#include <stdint.h>

namespace mandw
{

using morph::clampf;
using morph::pow2;
using morph::sinTurns;
using morph::softClip;

constexpr float kSr = morph::kSampleRate;
constexpr float kInvSr = 1.0f / kSr;
constexpr int kControl = 16;
constexpr int kSteps = 8;

#define MANDW_INLINE inline __attribute__((always_inline))

// ---------------------------------------------------------------- the tables

constexpr int kBanks = 8;
constexpr int kFrames = 8;
constexpr int kLevels = 9;          // 256, 128, .. 1 harmonics
constexpr int kMaxHarmonics = 256;  // level 0
constexpr int kBaseLen = 2048;      // level 0's length: 8 samples per period of its top harmonic
// level k: 256 >> k harmonics in max(2048 >> k, 64) samples (8 or more a period of the top one), read
// with a 4-point interpolator made for 8x oversampled data: its images stay far down. Guards: one
// sample before (= the last) and two after (= the first two), so a read never wraps.
constexpr int levelLen(int k)
{
    return (kBaseLen >> k) > 64 ? (kBaseLen >> k) : 64;
}
constexpr int levelOffset(int k)
{
    int o = 0;
    for (int i = 0; i < k; i++)
        o += levelLen(i) + 3;
    return o + 1; // (the guard before)
}
constexpr int kFrameStride = levelOffset(kLevels) - 1; // 4251
constexpr int kTableSamples = kBanks * kFrames * kFrameStride;
constexpr size_t kTableBytes = (size_t)kTableSamples * sizeof(int16_t);
constexpr float kTableScale = 32000.0f;
// the top harmonic a level may put out (fully): above this the next level fades in
constexpr float kTopHz = 14700.0f;

enum Bank : uint8_t
{
    kBankClassic = 0,
    kBankSync,
    kBankVox,
    kBankGlass,
    kBankMetal,
    kBankFractal,
    kBankBit,
    kBankChaos,
};

// sin(2 pi t) to float precision (making the tables only; float: the Mini's FPU has no doubles)
inline float sinTurnsAcc(float t)
{
    t -= (float)(int32_t)(t + (t >= 0.0f ? 0.5f : -0.5f)); // -0.5 .. 0.5
    if (t > 0.25f)
        t = 0.5f - t;
    else if (t < -0.25f)
        t = -0.5f - t;
    const float x = t * 6.2831853f, x2 = x * x; // -pi/2 .. pi/2
    return x * (1.0f + x2 * (-1.6666667e-1f + x2 * (8.3333333e-3f + x2 * (-1.9841270e-4f + x2 * (2.7557319e-6f + x2 * -2.5052108e-8f)))));
}
inline float cosTurnsAcc(float t)
{
    return sinTurnsAcc(t + 0.25f);
}

// the spectrum of a frame: a[h] cos + b[h] sin, h = 1..256 (index 0 unused)
inline void frameSpectrum(int bank, int frame, float* a, float* b)
{
    for (int h = 0; h <= kMaxHarmonics; h++)
        a[h] = b[h] = 0.0f;
    const float t = (float)frame / (float)(kFrames - 1);
    switch (bank)
    {
        case kBankClassic:
        {
            if (frame == 0)
                b[1] = 1.0f; // sine
            else if (frame == 1)
            {
                for (int h = 1; h <= kMaxHarmonics; h += 2) // triangle
                    b[h] = (((h - 1) / 2) & 1 ? -1.0f : 1.0f) / (float)(h * h);
            }
            else if (frame == 2)
            {
                for (int h = 1; h <= kMaxHarmonics; h++) // saw
                    b[h] = 1.0f / (float)h;
            }
            else
            {
                // pulses: square, then thinner
                static constexpr float kWidth[5] = { 0.5f, 0.35f, 0.22f, 0.12f, 0.05f };
                const float w = kWidth[frame - 3];
                for (int h = 1; h <= kMaxHarmonics; h++)
                {
                    a[h] = sinTurnsAcc((float)h * w) / (3.14159265f * (float)h);
                    b[h] = (1.0f - cosTurnsAcc((float)h * w)) / (3.14159265f * (float)h);
                }
            }
            break;
        }
        case kBankSync:
        {
            // a sine slave restarted every period, at r times the note (r not whole: the sync edge)
            const float r = 1.0f + 6.37f * powf(t, 1.25f);
            const float C = cosTurnsAcc(r), S = sinTurnsAcc(r);
            for (int h = 1; h <= kMaxHarmonics; h++)
            {
                const float p = r + (float)h, m = r - (float)h;
                float av = (1.0f - C) / (6.2831853f * p), bv = -S / (6.2831853f * p);
                if (m > 1e-4f || m < -1e-4f)
                {
                    av += (1.0f - C) / (6.2831853f * m);
                    bv += S / (6.2831853f * m);
                }
                else
                    bv += 1.0f;
                a[h] = av;
                b[h] = bv;
            }
            break;
        }
        case kBankVox:
        {
            // formants (Hz at a 130 Hz voice, so they ride the note: a vowel-ish colour)
            static constexpr float kF[8][3] = {
                { 800, 1150, 2900 }, { 400, 1700, 2600 }, { 270, 2300, 3000 }, { 450, 800, 2830 },
                { 325, 700, 2530 },  { 650, 1080, 4200 }, { 300, 3400, 5200 }, { 1300, 1900, 6400 },
            };
            static constexpr float kBw[3] = { 90.0f, 120.0f, 200.0f };
            static constexpr float kG[3] = { 1.0f, 0.55f, 0.3f };
            for (int h = 1; h <= kMaxHarmonics; h++)
            {
                const float hz = 130.0f * (float)h;
                float g = 0.0f;
                for (int k = 0; k < 3; k++)
                {
                    const float d = (hz - kF[frame][k]) / kBw[k];
                    g += kG[k] / (1.0f + d * d);
                }
                g += 0.04f / (float)h; // a little body under the formants
                b[h] = (h & 1) ? g : -g;
            }
            break;
        }
        case kBankGlass:
        {
            // Fibonacci partials, the bright spot moving up through the frames
            static constexpr int kFib[12] = { 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233 };
            const float c = 0.4f + 6.6f * t;
            for (int i = 0; i < 12; i++)
            {
                const float l = log2f((float)kFib[i]) - c;
                float g = expf(-l * l / 2.2f);
                if (i == 0)
                    g = g > 0.35f ? g : 0.35f;
                b[kFib[i]] += g;
            }
            break;
        }
        case kBankMetal:
        {
            // prime partials (and the fundamental), tilted brighter and combed as the frames go
            const float tilt = 0.9f - 0.55f * t;
            const float comb = 0.04f + 0.31f * t;
            int n = 0;
            for (int h = 1; h <= kMaxHarmonics; h++)
            {
                bool prime = h >= 2;
                for (int d = 2; d * d <= h && prime; d++)
                    prime = (h % d) != 0;
                if (!prime && h != 1)
                    continue;
                const float g = powf((float)h, -tilt) * (0.55f + 0.45f * cosf(6.2831853f * comb * (float)h));
                if (n++ & 1)
                    a[h] = g;
                else
                    b[h] = g;
            }
            break;
        }
        case kBankFractal:
        {
            if (frame < 4)
            {
                // Weierstrass: octaves stacked, each weaker by a
                const float aw = 0.5f + 0.12f * (float)frame;
                float g = 1.0f;
                for (int h = 1; h <= kMaxHarmonics; h *= 2, g *= aw)
                {
                    b[h] += g;
                    if (h * 3 <= kMaxHarmonics)
                        a[h * 3] += g * 0.5f * (float)frame / 3.0f; // a fifth-ish branch creeping in
                }
            }
            else
            {
                // by the bits of the harmonic: every set bit weakens it (self-similar comb)
                const float w = 0.3f + 0.2f * (float)(frame - 4);
                for (int h = 1; h <= kMaxHarmonics; h++)
                {
                    const int bits = __builtin_popcount((unsigned)h);
                    b[h] = powf(w, (float)(bits - 1)) / sqrtf((float)h);
                }
            }
            break;
        }
        case kBankBit:
        {
            // a sine held in M steps a period
            static constexpr int kM[8] = { 3, 4, 5, 6, 8, 12, 16, 24 };
            const int M = kM[frame];
            for (int h = 1; h <= kMaxHarmonics; h++)
            {
                float av = 0, bv = 0;
                for (int j = 0; j < M; j++)
                {
                    const float v = sinTurnsAcc(((float)j + 0.5f) / (float)M);
                    // (h j / M reduced exactly in integers first: no float error at high harmonics)
                    const float t0 = (float)((h * j) % M) / (float)M, t1 = (float)((h * (j + 1)) % M) / (float)M;
                    av += v * (sinTurnsAcc(t1) - sinTurnsAcc(t0));
                    bv += v * (cosTurnsAcc(t0) - cosTurnsAcc(t1));
                }
                a[h] = av / (3.14159265f * (float)h);
                b[h] = bv / (3.14159265f * (float)h);
            }
            break;
        }
        default: // kBankChaos
        {
            // three random spectra, the frames gliding from one to the next
            const float pos = t * 2.0f;
            const int k0 = pos >= 2.0f ? 1 : (int)pos;
            const float f = pos - (float)k0;
            morph::Rng r0, r1;
            r0.state = 0x9E3779B9u * (uint32_t)(k0 + 1);
            r1.state = 0x9E3779B9u * (uint32_t)(k0 + 2);
            auto one = [](morph::Rng& r, int h, float& av, float& bv, int key)
            {
                const float keep = r.unipolar();
                const float u = r.unipolar();
                const float ph = r.unipolar();
                const float tilt = 0.45f + 0.25f * (float)key;
                const float g = keep < 0.45f - 0.1f * (float)key ? 0.0f : u * u * powf((float)h, -tilt);
                av = g * (float)cosTurnsAcc(ph);
                bv = g * (float)sinTurnsAcc(ph);
            };
            for (int h = 1; h <= kMaxHarmonics; h++)
            {
                float a0, b0, a1, b1;
                one(r0, h, a0, b0, k0);
                one(r1, h, a1, b1, k0 + 1);
                if (h == 1)
                {
                    b0 += 0.6f;
                    b1 += 0.6f;
                }
                a[h] = a0 + f * (a1 - a0);
                b[h] = b0 + f * (b1 - b0);
            }
            break;
        }
    }
}

// an inverse FFT (complex, in place, size n <= kBaseLen, e^{+i}) with a kBaseLen-entry sine table
inline void inverseFft(float* re, float* im, int n, const float* sinTab)
{
    for (int i = 1, j = 0; i < n; i++)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
        {
            float t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int size = 2; size <= n; size <<= 1)
    {
        const int half = size >> 1, step = kBaseLen / size;
        for (int i = 0; i < n; i += size)
            for (int j = 0; j < half; j++)
            {
                const float wr = sinTab[(j * step + kBaseLen / 4) & (kBaseLen - 1)];
                const float wi = sinTab[(j * step) & (kBaseLen - 1)];
                const int u = i + j, v = u + half;
                const float tr = wr * re[v] - wi * im[v];
                const float ti = wr * im[v] + wi * re[v];
                re[v] = re[u] - tr;
                im[v] = im[u] - ti;
                re[u] += tr;
                im[u] += ti;
            }
    }
}

// makes every frame of every bank at every level into `out` (kTableSamples). Needs about 44 KB
// for a while; false if that could not be had. (About 30 M float operations: a fraction of a second
// on the Mini, once, when the synth loads.)
inline bool buildTables(int16_t* out)
{
    float* work = new (std::nothrow) float[kBaseLen * 3 + 2 * (kMaxHarmonics + 1) + kFrameStride];
    if (work == nullptr)
        return false;
    float* sinTab = work;
    float* re = work + kBaseLen;
    float* im = re + kBaseLen;
    float* a = im + kBaseLen;
    float* b = a + kMaxHarmonics + 1;
    float* frameF = b + kMaxHarmonics + 1; // a frame's levels in float, before the one scale
    for (int i = 0; i < kBaseLen; i++)
        sinTab[i] = sinTurnsAcc((float)i / (float)kBaseLen);
    for (int bank = 0; bank < kBanks; bank++)
        for (int frame = 0; frame < kFrames; frame++)
        {
            frameSpectrum(bank, frame, a, b);
            float peak = 0.0f;
            for (int k = 0; k < kLevels; k++)
            {
                const int len = levelLen(k), H = kMaxHarmonics >> k;
                for (int i = 0; i < len; i++)
                    re[i] = im[i] = 0.0f;
                // the top quarter of a level's harmonics tapered (smooth level changes, less ringing)
                const float taperFrom = 0.75f * (float)H;
                for (int h = 1; h <= H; h++)
                {
                    float w = 1.0f;
                    if (H >= 4 && (float)h > taperFrom)
                        w = 0.5f + 0.5f * cosTurnsAcc(0.5f * ((float)h - taperFrom) / (0.25f * (float)H + 1.0f));
                    re[h] = 0.5f * a[h] * w;
                    im[h] = -0.5f * b[h] * w;
                    re[len - h] = re[h];
                    im[len - h] = -im[h];
                }
                inverseFft(re, im, len, sinTab);
                float* lv = frameF + levelOffset(k) - 1;
                for (int i = 0; i < len; i++)
                {
                    lv[i] = re[i];
                    peak = fabsf(re[i]) > peak ? fabsf(re[i]) : peak;
                }
            }
            // one scale for every level (the peak of all: no level ever clips)
            const float scale = (peak > 1e-9f ? 0.97f / peak : 0.0f) * kTableScale;
            int16_t* dst = out + (bank * kFrames + frame) * kFrameStride;
            for (int k = 0; k < kLevels; k++)
            {
                const int len = levelLen(k);
                const float* src = frameF + levelOffset(k) - 1;
                int16_t* lv = dst + levelOffset(k);
                for (int i = 0; i < len; i++)
                {
                    const float v = clampf(src[i] * scale, -kTableScale, kTableScale);
                    lv[i] = (int16_t)(v < 0.0f ? v - 0.5f : v + 0.5f);
                }
                lv[-1] = lv[len - 1];
                lv[len] = lv[0];
                lv[len + 1] = lv[1];
            }
        }
    delete[] work;
    return true;
}

// the tables, shared by every voice: made by the first voice, freed with the last
struct Tables
{
    static inline int16_t* data = nullptr;
    static inline int users = 0;
    static bool acquire()
    {
        users++;
        if (data != nullptr)
            return true;
        int16_t* d = new (std::nothrow) int16_t[kTableSamples + 4]; // (+4: a phase that rounds up to 1 reads past the last)
        if (d == nullptr)
            return false;
        d[kTableSamples] = d[kTableSamples + 1] = d[kTableSamples + 2] = d[kTableSamples + 3] = 0;
        if (!buildTables(d))
        {
            delete[] d;
            return false;
        }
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
    static const int16_t* level(int bank, int frame, int lvl)
    {
        return data + (bank * kFrames + frame) * kFrameStride + levelOffset(lvl);
    }
};

// ---------------------------------------------------------------- parameters

enum WarpMode : uint8_t
{
    kWarpBend = 0,
    kWarpSqueeze,
    kWarpSync,
    kWarpFeedback,
    kWarpModeCount
};

enum BMode : uint8_t
{
    kBMix = 0,
    kBRing,
    kBPm,
    kBModeCount
};

enum FilterMode : uint8_t
{
    kFilterLow = 0,
    kFilterBand,
    kFilterHigh,
    kFilterNotch,
    kFilterModeCount
};

enum DriveType : uint8_t
{
    kDriveSoft = 0,
    kDriveFold,
    kDriveRectify,
    kDriveTypeCount
};

enum ModDest : uint8_t
{
    kModOff = 0,
    kModPitch,
    kModPosition,
    kModWarp,
    kModSwarm,
    kModBPitch,
    kModBAmount,
    kModBPosition,
    kModCutoff,
    kModReso,
    kModDrive,
    kModCrush,
    kModPan,
    kModVolume,
    kModDestCount
};

struct Params
{
    // A
    uint8_t bank = kBankSync;
    float position = 0.25f; // 0..1 through the bank's frames
    uint8_t warpMode = kWarpBend;
    float warp = 0.15f;
    float scanEnv = 0.35f; // -1..1: the position pushed at the note, falling back over Scan decay
    float scanDecay = 0.5f;
    float tune = 0.0f;
    float fine = 0.0f;
    float swarm = 0.35f;
    // B
    uint8_t bMode = kBMix;
    float bAmount = 0.25f;
    float bPitch = 12.0f; // semitones
    float bFine = 7.0f;   // cents
    float bPosition = 0.6f;
    // filter
    uint8_t filterMode = kFilterLow;
    float cutoff = 6500.0f;
    float reso = 0.25f;
    float grit = 0.15f;
    float keytrack = 0.5f;
    float filterEnv = 0.3f;
    float filterDecay = 0.35f;
    // destroy
    uint8_t driveType = kDriveSoft;
    float drive = 0.1f;
    float crush = 0.0f;
    float tone = 0.8f;
    // amp
    float attack = 0.004f;
    float decay = 0.6f;
    float sustain = 0.7f;
    float release = 0.45f;
    float velocity = 0.6f;
    float volume = 0.8f;
    float pan = 0.0f;
    // modulation
    uint8_t stepRate = 9; // morph::kLfoSyncBeats index (1/16)
    uint8_t stepCount = 4;
    uint8_t stepDest = kModOff;
    float stepAmount = 0.0f;
    float driftRate = 0.4f; // loops a second, roughly
    uint8_t driftDest = kModPosition;
    float driftAmount = 0.15f;
    morph::LfoParams lfo;
    uint8_t lfoDest = kModOff;
    float lfoAmount = 0.0f;
    // delay / reverb
    uint8_t delayType = morph::kDelayOff;
    uint8_t delayTime = 5;
    float delayFeedback = 0.35f;
    float delayMix = 0.2f;
    uint8_t reverbType = morph::kReverbOff;
    float reverbDecay = 0.55f;
    float reverbTone = 0.55f;
    float reverbMix = 0.18f;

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

MANDW_INLINE float tauCoef(float seconds)
{
    if (seconds <= 0.00005f)
        return 0.0f;
    return pow2(-1.4426950f * kInvSr / seconds);
}

// log2 (about 0.01 off), for picking levels
MANDW_INLINE float log2Fast(float x)
{
    union
    {
        float f;
        uint32_t i;
    } u{ x };
    const float e = (float)(int)((u.i >> 23) & 0xFF) - 128.0f;
    u.i = (u.i & 0x007FFFFF) | 0x3F800000; // 1..2
    const float m = u.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

// the output's safety: straight up to 0.6 (no added harmonics, nothing to fold back), then a soft
// knee towards 1
MANDW_INLINE float limit(float x)
{
    const float a = x < 0.0f ? -x : x;
    if (a <= 0.6f)
        return x;
    const float u = (a - 0.6f) * 2.5f;
    const float y = 0.6f + 0.4f * u / (1.0f + u);
    return x < 0.0f ? -y : y;
}

// ---------------------------------------------------------------- an oscillator's read

// where an oscillator reads this block: two frames and two levels
struct Read
{
    const int16_t* f0l0 = nullptr; // frame f, level l
    const int16_t* f1l0 = nullptr; // frame f + 1, level l
    const int16_t* f0l1 = nullptr; // level l + 1
    const int16_t* f1l1 = nullptr;
    float len0 = 64, len1 = 64;
    float frameFrac = 0, frameStep = 0; // per sample (smoothed across the block)
    float levelFrac = 0;
    int frame = -1;

    // sets the frames (position 0..1) and levels (for a highest local frequency in Hz)
    void set(int bank, float position, float fastestHz)
    {
        const float p = clampf(position, 0.0f, 1.0f) * (float)(kFrames - 1);
        int f = (int)p;
        if (f > kFrames - 2)
            f = kFrames - 2;
        const float frac = p - (float)f;
        if (f == frame)
            frameStep = (frac - frameFrac) * (1.0f / (float)kControl);
        else
        {
            frameFrac = frac;
            frameStep = 0.0f;
        }
        frame = f;
        float kf = fastestHz > 1.0f ? log2Fast(fastestHz * ((float)kMaxHarmonics / kTopHz)) : 0.0f;
        kf = clampf(kf, 0.0f, (float)(kLevels - 1));
        int l = (int)kf;
        if (l > kLevels - 2)
            l = kLevels - 2;
        // the next level fades in over the upper half of the octave only (the lower half reads one
        // level: its top harmonic stays under 21 kHz there), half the reads
        levelFrac = kf - (float)l;
        levelFrac = levelFrac > 0.5f ? 2.0f * levelFrac - 1.0f : 0.0f;
        len0 = (float)levelLen(l);
        len1 = (float)levelLen(l + 1);
        f0l0 = Tables::level(bank, f, l);
        f1l0 = Tables::level(bank, f + 1, l);
        f0l1 = Tables::level(bank, f, l + 1);
        f1l1 = Tables::level(bank, f + 1, l + 1);
    }

    // Niemitalo's optimal 4-point, 3rd-order interpolator for 8x oversampled data (z form), on the
    // two frames crossfaded first (one interpolation for both)
    MANDW_INLINE static float interp(const int16_t* a, const int16_t* b, float ff, float pos)
    {
        const int i = (int)pos;
        const float z = pos - (float)i - 0.5f;
        float ym = (float)a[i - 1], y0 = (float)a[i], y1 = (float)a[i + 1], y2 = (float)a[i + 2];
        ym += ff * ((float)b[i - 1] - ym);
        y0 += ff * ((float)b[i] - y0);
        y1 += ff * ((float)b[i + 1] - y1);
        y2 += ff * ((float)b[i + 2] - y2);
        const float even1 = y1 + y0, odd1 = y1 - y0, even2 = y2 + ym, odd2 = y2 - ym;
        const float c0 = even1 * 0.46835497211269561f + even2 * 0.03164502784253309f;
        const float c1 = odd1 * 0.56001293337091440f + odd2 * 0.14666238593949288f;
        const float c2 = even1 * -0.250038759826233691f + even2 * 0.25003876124297131f;
        const float c3 = odd1 * -0.49949850957839148f + odd2 * 0.16649935475113800f;
        return ((c3 * z + c2) * z + c1) * z + c0;
    }

    // the value at phase 0..1 (table units, x kTableScale)
    MANDW_INLINE float at(float ph) const
    {
        float v = interp(f0l0, f1l0, frameFrac, ph * len0);
        if (levelFrac > 0.0f)
            v += levelFrac * (interp(f0l1, f1l1, frameFrac, ph * len1) - v);
        return v;
    }

    MANDW_INLINE void advance() { frameFrac += frameStep; }
};

MANDW_INLINE float wrap01(float x)
{
    return x - (float)(int)(x + 64.0f) + 64.0f;
}

// one table oscillator: plain or warped
struct Osc
{
    float ph = 0, inc = 0;      // the note
    float sph = 0, sinc = 0;    // sync: the slave
    float oph = 0, fade = 0;    // sync: the old slave, fading out
    float fadeStep = 0.1f;      // sync: per sample
    float fb1 = 0, fb2 = 0;     // feedback
    Read rd;

    // warp: mode, and its per-block amounts (bend depth, squeeze / sync ratio and easing, feedback depth)
    MANDW_INLINE float tick(uint8_t mode, float bendA, float ratio, float ease, float fbk, float pm)
    {
        float out;
        ph += inc;
        if (mode == kWarpSync)
        {
            // the slave restarts with the note; the old one fades out over a short smooth crossfade
            // (a quarter of the period), so the restart has no edge to fold back
            sph += sinc;
            sph -= (float)(int)sph;
            if (ph >= 1.0f)
            {
                ph -= 1.0f;
                oph = wrap01(sph - sinc);                            // the old slave goes on (stepped below)...
                sph = wrap01(ph * (inc > 0.0f ? sinc / inc : 0.0f)); // ...the new one starts with the note
                fade = 1.0f - (inc > 0.0f ? ph / inc : 0.0f) * fadeStep; // (from the reset's exact moment)
            }
            out = rd.at(wrap01(sph + pm));
            if (fade > 0.0f)
            {
                oph += sinc;
                oph -= (float)(int)oph;
                const float w = fade * fade * (3.0f - 2.0f * fade);
                out += w * (rd.at(wrap01(oph + pm)) - out);
                fade -= fadeStep;
            }
            fb1 = out * (1.0f / kTableScale);
        }
        else
        {
            ph -= ph >= 1.0f ? 1.0f : 0.0f;
            float p = pm != 0.0f ? wrap01(ph + pm) : ph;
            if (mode == kWarpBend)
            {
                // p + a sin(2 pi p) / (2 pi): smooth, the slope between 1 - a and 1 + a
                if (bendA != 0.0f)
                    p = wrap01(p + bendA * 0.15915494f * sinTurns(p));
            }
            else if (mode == kWarpSqueeze)
            {
                // the cycle in the first 1 / ratio of the period, eased (no corner where it stops),
                // then held at its start for the rest
                float u = p * ratio;
                u = u < 1.0f ? u : 1.0f;
                u += ease * (u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f) - u);
                p = u < 0.99999f ? u : 0.0f;
            }
            else // feedback: the last two outputs averaged push the phase
                p = wrap01(p + fbk * (fb1 + fb2));
            out = rd.at(p);
            fb2 = fb1;
            fb1 = out * (1.0f / kTableScale);
        }
        rd.advance();
        return out;
    }
};

// ---------------------------------------------------------------- the voice

class Voice
{
  public:
    void init(uint32_t seed)
    {
        rng.state = seed ? seed : 1u;
        lfo.seed(seed * 2246822519u + 3u);
        // the Lorenz attractor starts somewhere of its own on every voice
        lx = 1.0f + 4.0f * rng.bipolar();
        ly = 1.0f + 4.0f * rng.bipolar();
        lz = 20.0f + 4.0f * rng.bipolar();
        reset();
    }

    void reset()
    {
        for (int c = 0; c < 2; c++)
        {
            a[c] = Osc{};
            low[c] = band[c] = 0.0f;
            toneS[c] = 0.0f;
            held[c] = 0.0f;
        }
        b = Osc{};
        a[0].ph = a[1].ph = rng.unipolar(); // (in phase at the start: a firm attack, then they drift)
        b.ph = rng.unipolar();
        crushAcc = 1.0f;
        amp = 0.0f;
        peak = 0.0f;
    }

    void noteOn(const Params& p, float note, float vel)
    {
        const float v = clampf(vel, 0.0f, 1.0f);
        velGain = 1.0f - p.velocity + p.velocity * v;
        velDrive = 0.6f + 0.4f * v;
        baseNote = note;
        if (!playing)
            reset();
        scanEnvV = 1.0f;
        filterEnvV = 1.0f;
        for (int k = 0; k < kSteps; k++)
            stepVal[k] = rng.bipolar();
        stepPos = 0;
        stepTime = 0.0f;
        stage = kAttack;
        if (p.attack <= 0.0005f)
        {
            amp = 1.0f;
            stage = kDecay;
        }
        gate = true;
        playing = true;
        lfo.noteOn(p.lfo.trig);
        controlCount = 0;
        for (int c = 0; c < 2; c++)
            a[c].rd.frame = -1;
        b.rd.frame = -1;
    }

    void noteOff()
    {
        gate = false;
        stage = kRelease;
    }
    bool active() const { return playing; }

    void render(const Params& p, float bend, float tempo, float* outL, float* outR, int n)
    {
        if (!playing)
            return;
        if (Tables::data == nullptr)
        {
            playing = false;
            return;
        }
        const float scanCoef = tauCoef(clampf(p.scanDecay, 0.003f, 8.0f) * 0.35f);
        const float fEnvCoef = tauCoef(clampf(p.filterDecay, 0.003f, 8.0f) * 0.35f);
        const float attackCoef = 1.0f - tauCoef(clampf(p.attack, 0.0005f, 10.0f) * 0.4f);
        const float decayCoef = tauCoef(clampf(p.decay, 0.002f, 20.0f) * 0.3f);
        const float releaseCoef = tauCoef(clampf(p.release, 0.002f, 20.0f) * 0.3f);
        const float sustain = clampf(p.sustain, 0.0f, 1.0f);
        const uint8_t mode = p.warpMode < kWarpModeCount ? p.warpMode : (uint8_t)kWarpBend;
        const uint8_t bMode = p.bMode < kBModeCount ? p.bMode : (uint8_t)kBMix;
        const uint8_t fMode = p.filterMode < kFilterModeCount ? p.filterMode : (uint8_t)kFilterLow;
        const float inv = 1.0f / kTableScale;

        for (int i = 0; i < n; i++)
        {
            if (controlCount <= 0)
                control(p, bend, tempo);
            controlCount--;

            // ---- B first (it may modulate A)
            float bv = 0.0f;
            if (bOn)
                bv = b.tick(kWarpBend, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f) * inv; // (plain)
            const float pm = bMode == kBPm ? bv * pmIndex : 0.0f;

            // ---- A (twice with Swarm)
            float a0 = a[0].tick(mode, bendA, ratio, ease, fbk, pm) * inv;
            float a1 = a0;
            if (swarmOn)
            {
                // mid / side: the two copies spread as far apart as Swarm asks (the middle stays)
                const float a1raw = a[1].tick(mode, bendA, ratio, ease, fbk, pm) * inv;
                const float mid = 0.5f * (a0 + a1raw), side = 0.5f * (a0 - a1raw) * swarmWidth;
                a0 = mid + side;
                a1 = mid - side;
            }
            float xl, xr;
            if (bMode == kBMix)
            {
                xl = (a0 + bMix * bv) * mixNorm;
                xr = (a1 + bMix * bv) * mixNorm;
            }
            else if (bMode == kBRing)
            {
                xl = a0 + bMix * (1.4f * a0 * bv - a0);
                xr = a1 + bMix * (1.4f * a1 * bv - a1);
            }
            else
            {
                xl = a0;
                xr = a1;
            }
            xl *= velGain;
            xr *= velGain;

            // ---- the filter, both sides (grit inside the loop); without Swarm both are the same: one
            const int sides = swarmOn ? 2 : 1;
            float y[2] = { xl, xr };
            for (int c = 0; c < sides; c++)
            {
                const float in = y[c] * gritGain;
                const float hp = (in - (svfK + svfG) * band[c] - low[c]) * svfD;
                const float bp = svfG * hp + band[c];
                band[c] = svfG * hp + bp;
                if (gritOn)
                    band[c] = softClip(band[c]);
                const float lp = svfG * bp + low[c];
                low[c] = svfG * bp + lp;
                float o = fMode == kFilterLow ? lp : (fMode == kFilterBand ? bp : (fMode == kFilterHigh ? hp : lp + hp));
                y[c] = o * gritMakeup;
            }

            // ---- destroy
            if (driveOn)
            {
                for (int c = 0; c < sides; c++)
                {
                    const float v = y[c] * driveGain;
                    float w;
                    if (p.driveType == kDriveFold)
                        w = sinTurns(v * 0.25f);
                    else if (p.driveType == kDriveRectify)
                    {
                        const float s = softClip(v);
                        w = 1.4f * (s < 0.0f ? -s : s) - 0.6f + 0.3f * s;
                    }
                    else
                        w = softClip(v);
                    toneS[c] += toneCoef * (w * driveMakeup - toneS[c]);
                    y[c] = toneS[c];
                }
            }
            if (crushOn)
            {
                crushAcc += crushStep;
                if (crushAcc >= 1.0f)
                {
                    crushAcc -= 1.0f;
                    for (int c = 0; c < sides; c++)
                    {
                        const float q = clampf(y[c], -1.5f, 1.5f) * crushLevels;
                        held[c] = (float)(int)(q + (q < 0.0f ? -0.5f : 0.5f)) * crushInv;
                    }
                }
                y[0] += crushMix * (held[0] - y[0]);
                y[1] += crushMix * (held[1] - y[1]);
            }
            if (sides == 1)
            {
                // (the right side follows, so Swarm can come in without a jump)
                y[1] = y[0];
                low[1] = low[0];
                band[1] = band[0];
                toneS[1] = toneS[0];
                held[1] = held[0];
            }

            // ---- the amp (ADSR)
            if (stage == kAttack)
            {
                amp += attackCoef * (1.05f - amp);
                if (amp >= 1.0f)
                {
                    amp = 1.0f;
                    stage = kDecay;
                }
            }
            else if (stage == kDecay)
                amp = sustain + (amp - sustain) * decayCoef;
            else
                amp *= releaseCoef;
            scanEnvV *= scanCoef;
            filterEnvV *= fEnvCoef;
            const float g = amp * volNow * kLevel;
            const float l = limit(y[0] * g);
            const float r = limit(y[1] * g);
            outL[i] += l * panL;
            outR[i] += r * panR;
            const float m = (l < 0 ? -l : l) + (r < 0 ? -r : r);
            peak = peak * 0.9995f + m * 0.00025f;
        }
        if (stage == kRelease && (amp < 0.0001f || peak < 0.00001f))
            playing = false;
        if (stage == kDecay && sustain <= 0.0f && amp < 0.0001f)
            playing = false;
    }

  private:
    static constexpr float kLevel = 0.5f;
    enum Stage : uint8_t
    {
        kAttack,
        kDecay,
        kRelease
    };

    void control(const Params& p, float bend, float tempo)
    {
        controlCount = kControl;
        const int bank = p.bank < kBanks ? p.bank : 0;
        // the sources
        const float lfoV = lfo.advance(p.lfo, tempo, 0.0f, kControl) * p.lfoAmount;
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
        // Drift: the Lorenz attractor (x), about one loop a second at rate 1
        {
            const float dt = clampf(p.driftRate, 0.01f, 20.0f) * 0.75f * (float)kControl * kInvSr;
            const float dx = 10.0f * (ly - lx), dy = lx * (28.0f - lz) - ly, dz = lx * ly - 2.6666667f * lz;
            lx += dt * dx;
            ly += dt * dy;
            lz += dt * dz;
            if (!(lx > -60.0f && lx < 60.0f) || !(lz > -10.0f && lz < 80.0f)) // (never let it run away)
            {
                lx = 1.0f;
                ly = 1.0f;
                lz = 20.0f;
            }
        }
        const float driftV = clampf(lx * (1.0f / 18.0f), -1.0f, 1.0f) * p.driftAmount;
        float mod[kModDestCount] = {};
        mod[p.lfoDest < kModDestCount ? p.lfoDest : 0] += lfoV;
        mod[p.stepDest < kModDestCount ? p.stepDest : 0] += stepV;
        mod[p.driftDest < kModDestCount ? p.driftDest : 0] += driftV;

        // pitch
        const float semis = baseNote - 69.0f + p.tune + p.fine * 0.01f + bend + 12.0f * mod[kModPitch];
        const float f0 = 440.0f * pow2(semis * (1.0f / 12.0f));

        // the warp and how much faster it makes the phase run (the level to read)
        const float warp = clampf(p.warp + mod[kModWarp], 0.0f, 1.0f);
        const uint8_t mode = p.warpMode < kWarpModeCount ? p.warpMode : (uint8_t)kWarpBend;
        // (high up, a warp may not push the phase past what the top level can hold)
        const float room = clampf(17000.0f / (f0 > 1.0f ? f0 : 1.0f), 1.0f, 64.0f);
        float speed = 1.0f;
        bendA = 0.0f;
        ratio = 1.0f;
        ease = 0.0f;
        fbk = 0.0f;
        if (mode == kWarpBend)
        {
            // (the bend is a phase modulation at the note: its sidebands reach about twice the depth)
            bendA = 0.97f * warp;
            if (1.0f + 2.0f * bendA > room)
                bendA = 0.5f * (room - 1.0f);
            speed = 1.0f + 2.0f * bendA;
        }
        else if (mode == kWarpSqueeze || mode == kWarpSync)
        {
            ratio = pow2(3.0f * warp); // 1 .. 8
            if (mode == kWarpSqueeze)
            {
                // (the squeezed cycle is a burst 1 / ratio of a period long: it spreads about a
                // ratio's worth above its fastest)
                ease = clampf((ratio - 1.0f) * 2.0f, 0.0f, 1.0f);
                const float spread = 1.0f + 1.875f * ease;
                if (ratio * spread > room)
                    ratio = clampf(room / spread, 1.0f, 8.0f);
                speed = ratio * spread;
            }
            else
            {
                // (the crossfade, a quarter period, spreads a few harmonics above the slave)
                ratio = ratio < room - 3.0f ? ratio : (room - 3.0f > 1.0f ? room - 3.0f : 1.0f);
                speed = ratio + 3.0f;
            }
        }
        else
        {
            fbk = 0.22f * warp * warp;
            speed = 1.0f + 5.0f * warp;
        }

        // B
        const float bAmount = clampf(p.bAmount + mod[kModBAmount], 0.0f, 1.0f);
        const uint8_t bMode = p.bMode < kBModeCount ? p.bMode : (uint8_t)kBMix;
        bOn = bAmount > 0.001f;
        float fb = 0.0f;
        if (bOn)
        {
            fb = f0 * pow2((p.bPitch + p.bFine * 0.01f + 24.0f * mod[kModBPitch]) * (1.0f / 12.0f));
            b.inc = clampf(fb * kInvSr, 0.0f, 0.45f);
            b.rd.set(bank, p.bPosition + mod[kModBPosition], fb);
        }
        bMix = bAmount;
        mixNorm = 1.0f / (1.0f + 0.5f * bAmount);
        pmIndex = bMode == kBPm ? bAmount * bAmount * 1.2f : 0.0f;
        // PM spreads A: its fastest is the note plus the deviation (2 pi I fB, plus the table's edges)
        const float fastA = f0 * speed + (bOn && bMode == kBPm ? 9.0f * pmIndex * fb : 0.0f);

        // A, with Swarm: two, detuned apart (cents) and reading apart
        const float swarm = clampf(p.swarm + mod[kModSwarm], 0.0f, 1.0f);
        swarmOn = swarm > 0.001f;
        const float scan = p.scanEnv * scanEnvV;
        const float pos = p.position + scan + mod[kModPosition];
        const float det = swarmOn ? pow2(swarm * swarm * 0.35f * (1.0f / 12.0f)) : 1.0f; // up to 35 cents apart
        const float spread = 0.06f * swarm;
        swarmWidth = clampf(swarm * 1.6f, 0.0f, 1.0f);
        for (int c = 0; c < (swarmOn ? 2 : 1); c++)
        {
            const float m = c == 0 ? 1.0f / det : det;
            a[c].inc = clampf(f0 * m * kInvSr, 0.0f, 0.45f);
            a[c].sinc = clampf(f0 * m * ratio * kInvSr, 0.0f, 0.49f);
            a[c].fadeStep = clampf(a[c].inc * 4.0f, 0.0f, 0.5f);
            a[c].rd.set(bank, pos + (c == 0 ? -spread : spread), fastA * m);
        }

        // the filter
        const float key = clampf(p.keytrack, 0.0f, 1.0f) * (baseNote - 60.0f) * (1.0f / 12.0f);
        const float fc = clampf(p.cutoff * pow2(key + 4.0f * (p.filterEnv * filterEnvV + mod[kModCutoff])), 25.0f, 19000.0f);
        svfG = morph::prewarp(fc);
        const float reso = clampf(p.reso + mod[kModReso], 0.0f, 1.0f);
        svfK = 2.0f - 1.96f * reso;
        svfD = 1.0f / (1.0f + svfK * svfG + svfG * svfG);
        const float grit = clampf(p.grit, 0.0f, 1.0f);
        gritOn = grit > 0.001f;
        gritGain = 1.0f + 5.0f * grit * velDrive;
        gritMakeup = 1.0f / (1.0f + 1.4f * grit);

        // destroy
        const float drive = clampf(p.drive + mod[kModDrive], 0.0f, 1.0f);
        driveOn = drive > 0.001f;
        driveGain = 1.0f + 24.0f * drive * drive * velDrive;
        driveMakeup = 1.0f / (1.0f + 0.7f * drive);
        toneCoef = 1.0f - tauCoef(1.0f / (6.2831853f * (500.0f * pow2(5.3f * clampf(p.tone, 0.0f, 1.0f)))));
        crushNow = clampf(p.crush + mod[kModCrush], 0.0f, 1.0f);
        crushOn = crushNow > 0.001f;
        crushStep = 1.0f / (1.0f + 40.0f * crushNow * crushNow);
        crushLevels = pow2(15.0f - 11.0f * crushNow);
        crushInv = 1.0f / crushLevels;
        crushMix = crushNow * 1.5f < 1.0f ? crushNow * 1.5f : 1.0f;

        volNow = clampf(1.0f + mod[kModVolume], 0.0f, 2.0f) * p.volume;
        const float pan = clampf(p.pan + mod[kModPan], -1.0f, 1.0f);
        panL = pan <= 0.0f ? 1.0f : 1.0f - pan;
        panR = pan >= 0.0f ? 1.0f : 1.0f + pan;
    }

    morph::Rng rng;
    morph::Lfo lfo;
    Osc a[2], b;
    float bendA = 0, ratio = 1, ease = 0, fbk = 0;
    float bMix = 0, mixNorm = 1, pmIndex = 0;
    bool bOn = false, swarmOn = false;
    float swarmWidth = 0;
    float scanEnvV = 0, filterEnvV = 0;
    float svfG = 0.5f, svfK = 1.4f, svfD = 0.5f, low[2] = {}, band[2] = {};
    float gritGain = 1, gritMakeup = 1;
    bool gritOn = false;
    float driveGain = 1, driveMakeup = 1, toneCoef = 1, toneS[2] = {};
    bool driveOn = false, crushOn = false;
    float crushNow = 0, crushMix = 0, crushStep = 1, crushAcc = 1, crushLevels = 32768, crushInv = 1.0f / 32768, held[2] = {};
    float lx = 1, ly = 1, lz = 20;
    float stepVal[kSteps] = {};
    int stepPos = 0;
    float stepTime = 0;
    float amp = 0, velGain = 1, velDrive = 1, baseNote = 60, peak = 0, volNow = 1;
    float panL = 1, panR = 1;
    int controlCount = 0;
    Stage stage = kAttack;
    bool gate = false, playing = false;
};

} // namespace mandw

#endif
