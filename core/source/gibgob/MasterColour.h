#ifndef GIBGOB_MASTERCOLOUR_H_
#define GIBGOB_MASTERCOLOUR_H_

// GibGob OS master colour effects: Cassette, Vinyl, Lo-fi. Each one is a port of
// processing that is established and loved, made light enough for the Mini:
// single precision, no library maths in the sample loops (fast sine / arcsine,
// the chip's own square root), slow modulation worked out every 8 samples.
//
//   Cassette  Airwindows "Tape" (Chris Johnson, MIT): the tape saturation, its
//             soft treble and head bump, exactly as the original's sample loop.
//             CHOW Tape Model's wow & flutter (Jatin Chowdhury, GPLv3): a sine wow
//             with an Ornstein-Uhlenbeck random drift, a 3-harmonic flutter,
//             through a smoothly interpolated delay. EffeTune's cassette hiss
//             (pink noise, 60 Hz .. 12 kHz) and dropouts (Poisson events with
//             raised-cosine dips) (Yoshiyuki Kobayashi, MIT).
//   Vinyl     EffeTune "Vinyl Artifacts" (MIT): pops, crackle (both reacting to
//             the music), pink hiss, brown rumble, its warm noise shelves and
//             the left/right bleed. CHOW's wow for the warped record.
//   Lo-fi     Airwindows "DeRez3" (MIT): sample rate reduction with its bezier
//             smoothing (no harsh stair steps) and the bit crush.
//
// The 4 values of each are 0..10 (the master page's columns).

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace gibgob
{
namespace master
{
namespace colour
{

constexpr float kSr = 44100.0f;
constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318531f;
constexpr int kDelayFrames = 2048; // per channel: the wow / flutter delay line
constexpr int kDelayMask = kDelayFrames - 1;
constexpr int kControl = 8; // modulation worked out every 8 samples

// ---------------------------------------------------------------- fast maths
// sin(2 pi t), t in turns: branch-free polynomial, error under 1e-6
inline float sinTurns(float t)
{
    t = t - floorf(t + 0.5f);                          // -1/2 .. 1/2
    const float q = 0.25f - fabsf(0.25f - fabsf(t));   // 0 .. 1/4
    const float u = __builtin_copysignf(q, t);
    const float u2 = u * u;
    return u * (6.283164f + u2 * (-41.337143f + u2 * (81.340782f + u2 * -70.993568f)));
}
inline float fsin(float x)
{
    return sinTurns(x * (1.0f / kTwoPi));
}
inline float fcos(float x)
{
    return sinTurns(x * (1.0f / kTwoPi) + 0.25f);
}
// sin(x) / x as a polynomial in x^2, for |x| <= pi/2 (Taylor to x^10: error under 4e-6)
inline float sinOverX(float x2)
{
    return 1.0f + x2 * (-1.6666667e-1f + x2 * (8.3333333e-3f + x2 * (-1.9841270e-4f + x2 * 2.7557319e-6f)));
}
// sin(x): the polynomial inside +-pi/2 (where the tape's samples live), the turns version outside
inline float fsinNear(float x)
{
    return fabsf(x) <= 1.5707963f ? x * sinOverX(x * x) : fsin(x);
}
// 1 - cos(a) for 0 <= a <= pi/2 (Taylor to a^8: error under 1e-5)
inline float oneMinusCos(float a)
{
    const float a2 = a * a;
    return a2 * (0.5f + a2 * (-4.1666667e-2f + a2 * (1.3888889e-3f + a2 * -2.4801587e-5f)));
}
// arcsine (Abramowitz & Stegun 4.4.45), error under 7e-5 rad
inline float fasin(float y)
{
    const float a = __builtin_fminf(fabsf(y), 1.0f);
    const float r = 1.5707288f + a * (-0.2121144f + a * (0.0742610f + a * -0.0187293f));
    // (the formula is 6.75e-5 off at 0: corrected so silence stays silence, still exact at 1)
    const float v = 1.5707963f - __builtin_sqrtf(1.0f - a) * r - 6.75e-5f * (1.0f - a);
    return __builtin_copysignf(v, y);
}
// (min / max: VMINNM / VMAXNM on the M7, no compare and branch)
inline float clampf(float x, float lo, float hi)
{
    return __builtin_fminf(__builtin_fmaxf(x, lo), hi);
}
inline float dbToGain(float db)
{
    return powf(10.0f, db * 0.05f); // (settings only, never per sample)
}

struct Rng
{
    uint32_t s = 0x2545F491u;
    inline uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    inline float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); } // 0..1
    inline float bi() { return uni() * 2.0f - 1.0f; }                          // -1..1
    inline float normal() { return (uni() + uni() + uni() + uni() - 2.0f) * 1.7320508f; } // ~N(0,1)
};

// RBJ biquad, transposed direct form II
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1 = 0, z2 = 0;
    inline float process(float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0.0f; }
    void norm(float a0)
    {
        const float k = 1.0f / a0;
        b0 *= k;
        b1 *= k;
        b2 *= k;
        a1 *= k;
        a2 *= k;
    }
    void lowpass(float hz, float q)
    {
        const float w = kTwoPi * hz / kSr, c = cosf(w), al = sinf(w) / (2.0f * q);
        b0 = (1.0f - c) * 0.5f;
        b1 = 1.0f - c;
        b2 = b0;
        a1 = -2.0f * c;
        a2 = 1.0f - al;
        norm(1.0f + al);
    }
    void highpass(float hz, float q)
    {
        const float w = kTwoPi * hz / kSr, c = cosf(w), al = sinf(w) / (2.0f * q);
        b0 = (1.0f + c) * 0.5f;
        b1 = -(1.0f + c);
        b2 = b0;
        a1 = -2.0f * c;
        a2 = 1.0f - al;
        norm(1.0f + al);
    }
    void shelf(float hz, float db, bool high)
    {
        const float A = powf(10.0f, db / 40.0f), w = kTwoPi * hz / kSr, c = cosf(w), s = sinf(w);
        const float al = s / (2.0f * 0.707f), be = 2.0f * sqrtf(A) * al, ap = A + 1.0f, am = A - 1.0f;
        if (!high)
        {
            b0 = A * (ap - am * c + be);
            b1 = 2.0f * A * (am - ap * c);
            b2 = A * (ap - am * c - be);
            a1 = -2.0f * (am + ap * c);
            a2 = ap + am * c - be;
            norm(ap + am * c + be);
        }
        else
        {
            b0 = A * (ap + am * c + be);
            b1 = -2.0f * A * (am + ap * c);
            b2 = A * (ap + am * c - be);
            a1 = 2.0f * (am - ap * c);
            a2 = ap - am * c - be;
            norm(ap - am * c + be);
        }
    }
};

// ---------------------------------------------------------------- wow & flutter (CHOW Tape)
// delay (in samples) = depth * (sine wow + OU drift) + 3-harmonic flutter + their offsets,
// read with 4-point Lagrange interpolation from a 2048-frame line per channel
struct WowFlutter
{
    float wowPhase = 0.0f, flPhase = 0.0f;
    float ouY = 0.0f, ouLp = 0.0f;
    float lastDelay = 0.0f, nextDelay = 0.0f;
    int ctrl = 0;
    int write = 0;
    float driftMul = 1.0f;

    // depths 0..1 (the module's curves applied), rates in Hz
    float wowDepth = 0.0f, wowHz = 0.57f, wowVar = 0.0f, flutterDepth = 0.0f, flutterHz = 6.3f;

    bool active() const { return wowDepth > 1e-4f || flutterDepth > 1e-4f; }

    float target(Rng& rng)
    {
        constexpr float T = (float)kControl / kSr;
        // OU: y += sqrt(dt) * N * amt; y += damping (mean - y) dt; low-passed at 10 Hz
        const float amt = wowVar;
        const float damping = amt * 20.0f + 1.0f;
        ouY += sqrtf(T) * rng.normal() * (1.0f / 2.33f) * amt;
        ouY += damping * (amt - ouY) * T;
        // (one pole at 10 Hz, at the control rate: 1 - exp(-2 pi 10 T))
        constexpr float kOuLp = 0.011331f;
        ouLp += (ouY - ouLp) * kOuLp;
        wowPhase += wowHz * driftMul * T;
        wowPhase -= floorf(wowPhase);
        flPhase += flutterHz * T;
        flPhase -= floorf(flPhase);
        // the ms values of CHOW Tape at 44.1 kHz, as samples
        const float ampWow = 22.68f * kSr * 0.001f;
        const float wow = wowDepth * ampWow * (sinTurns(wowPhase + 0.25f) + ouLp) + wowDepth * ampWow;
        const float c1 = sinTurns(flPhase + 0.25f), c2 = sinTurns(2.0f * flPhase + 0.25f + 13.0f / 8.0f),
                    c3 = sinTurns(3.0f * flPhase + 0.25f - 0.05f);
        const float fl = flutterDepth * (-5.215f * c1 - 1.814f * c2 - 2.245f * c3) * kSr * 0.001f;
        const float dc = 7.937f * kSr * 0.001f; // the flutter's own offset (keeps the read behind the write)
        return clampf(wow + fl + dc, 2.0f, (float)(kDelayFrames - 4));
    }

    // n samples of one stereo block through the line (delay: 2 x kDelayFrames)
    void process(float* l, float* r, int n, float* delay, Rng& rng)
    {
        float* dl = delay;
        float* dr = delay + kDelayFrames;
        for (int i = 0; i < n; i++)
        {
            if (ctrl == 0)
            {
                lastDelay = nextDelay;
                nextDelay = target(rng);
                ctrl = kControl;
            }
            const float d = nextDelay + (lastDelay - nextDelay) * ((float)ctrl / kControl);
            ctrl--;
            dl[write] = l[i];
            dr[write] = r[i];
            // linear interpolation (as Airwindows' Flutter reads its line): the delay moves by a
            // fraction of a sample a sample, so this is all the wobble needs
            const float pos = (float)(write + kDelayFrames) - d; // (always positive)
            const int i1 = (int)pos;
            const float f = pos - (float)i1;
            const int a = i1 & kDelayMask, b = (i1 + 1) & kDelayMask;
            l[i] = dl[a] + (dl[b] - dl[a]) * f;
            r[i] = dr[a] + (dr[b] - dr[a]) * f;
            write = (write + 1) & kDelayMask;
        }
    }
};

// ---------------------------------------------------------------- Airwindows Tape (one channel)
struct TapeChannel
{
    float midRollerA = 0, midRollerB = 0, headBumpA = 0, headBumpB = 0;
    Biquad bumpA, bumpB, mainA, mainB;
    float lastSample = 0;
};
struct Tape
{
    TapeChannel ch[2];
    bool flip = false;
    float inputGain = 1.0f, bumpGain = 0.05f;
    static constexpr float kSoftness = 0.618033988f;

    void setup(float driveA /* the plugin's A, 0..1 */)
    {
        inputGain = powf(10.0f, ((driveA - 0.5f) * 24.0f) / 20.0f);
        for (int c = 0; c < 2; c++)
        {
            // the plugin's two interleaved band-passes: 0.0072 and 0.032 of the rate, Q 0.0009 / 0.0007
            setBand(ch[c].bumpA, 0.0072f, 0.0009f);
            setBand(ch[c].bumpB, 0.0072f, 0.0009f);
            setBand(ch[c].mainA, 0.032f, 0.0007f);
            setBand(ch[c].mainB, 0.032f, 0.0007f);
        }
    }
    static void setBand(Biquad& b, float f, float q)
    {
        const float K = tanf(kPi * f), norm = 1.0f / (1.0f + K / q + K * K);
        const float z1 = b.z1, z2 = b.z2;
        b.b0 = K / q * norm;
        b.b1 = 0.0f;
        b.b2 = -b.b0;
        b.a1 = 2.0f * (K * K - 1.0f) * norm;
        b.a2 = (1.0f - K / q + K * K) * norm;
        b.z1 = z1;
        b.z2 = z2;
    }
    template<bool useA>
    inline float sample(TapeChannel& c, float x)
    {
        constexpr float kRoll = 1.0f - kSoftness;
        constexpr float kBumpFreq = 0.12f;
        const float dry = x;
        float highs;
        float& roller = useA ? c.midRollerA : c.midRollerB;
        float& bump = useA ? c.headBumpA : c.headBumpB;
        roller = roller * (1.0f - kRoll) + x * kRoll;
        highs = x - roller;
        bump += x * 0.05f;
        bump -= bump * bump * bump * kBumpFreq;
        bump = fsinNear(bump);
        bump = (useA ? c.bumpA : c.bumpB).process(bump);
        bump = fasin(clampf(bump, -1.0f, 1.0f));
        x = fsinNear(x);
        x = (useA ? c.mainA : c.mainB).process(x);
        x = fasin(clampf(x, -1.0f, 1.0f));
        const float ground = dry - x; // UnBox
        x *= inputGain;
        // soften against the highs' polarity (none when there are no highs: 1 - cos 0 = 0)
        const float soften = oneMinusCos(__builtin_fminf(fabsf(highs) * 1.57079633f, 1.57079633f));
        x -= __builtin_copysignf(soften, highs);
        x = clampf(x, -1.2533141f, 1.2533141f);
        // Spiral: sin(x |x|) / |x| = x * (sin(s) / s) with s = x |x| (s^2 = x^4): no division
        const float x2 = x * x;
        x = x * sinOverX(x2 * x2);
        const float suppress = (1.0f - fabsf(x)) * 0.00013f;
        if (fabsf(c.headBumpA) > suppress)
            c.headBumpA -= __builtin_copysignf(suppress, c.headBumpA);
        if (fabsf(c.headBumpB) > suppress)
            c.headBumpB -= __builtin_copysignf(suppress, c.headBumpB);
        x += ground;
        x += (c.headBumpA + c.headBumpB) * bumpGain;
        // ADClip (most samples: neither this one nor the last near the edge)
        float& last = c.lastSample;
        if (__builtin_fmaxf(fabsf(x), fabsf(last)) < 0.99f)
        {
            last = x;
            return x;
        }
        if (last >= 0.99f)
            last = x < 0.99f ? 0.99f * kSoftness + x * (1.0f - kSoftness) : 0.99f;
        if (last <= -0.99f)
            last = x > -0.99f ? -0.99f * kSoftness + x * (1.0f - kSoftness) : -0.99f;
        if (x > 0.99f)
            x = last < 0.99f ? 0.99f * kSoftness + last * (1.0f - kSoftness) : 0.99f;
        if (x < -0.99f)
            x = last > -0.99f ? -0.99f * kSoftness + last * (1.0f - kSoftness) : -0.99f;
        last = x;
        return clampf(x, -0.99f, 0.99f);
    }
    void process(float* l, float* r, int n)
    {
        // the plugin's two interleaved sets: A on one sample, B on the next
        int i = 0;
        if (flip && n > 0)
        {
            l[0] = sample<true>(ch[0], l[0]);
            r[0] = sample<true>(ch[1], r[0]);
            flip = false;
            i = 1;
        }
        for (; i + 1 < n; i += 2)
        {
            l[i] = sample<false>(ch[0], l[i]);
            r[i] = sample<false>(ch[1], r[i]);
            l[i + 1] = sample<true>(ch[0], l[i + 1]);
            r[i + 1] = sample<true>(ch[1], r[i + 1]);
        }
        if (i < n)
        {
            l[i] = sample<false>(ch[0], l[i]);
            r[i] = sample<false>(ch[1], r[i]);
            flip = true;
        }
    }
};

// pink noise: Paul Kellet's filter (EffeTune uses its full version), here his "economy" one:
// three poles, within 0.5 dB above 10 Hz; scaled to the full version's level
struct Pink
{
    float b0 = 0, b1 = 0, b2 = 0;
    inline float next(float white)
    {
        b0 = 0.99765f * b0 + white * 0.0990460f;
        b1 = 0.96300f * b1 + white * 0.2965164f;
        b2 = 0.57000f * b2 + white * 1.0526913f;
        return (b0 + b1 + b2 + white * 0.1848f) * 0.5f;
    }
};

// ---------------------------------------------------------------- Cassette
struct Cassette
{
    Tape tape;
    WowFlutter wf;
    Rng rng;
    Pink pink[2];
    Biquad tone[2];
    // the hiss band: first-order sections, as EffeTune's (60 Hz high-pass, a low-pass by age)
    float hissHpState[2] = { 0, 0 }, hissLpState[2] = { 0, 0 };
    float hissHpC = 0.0f, hissLpC = 1.0f;
    float env = 0.0f; // the music's level (the hiss follows it a little)
    // dropouts (shared by both channels, with a smaller one of their own)
    float dropBudget = -1.0f, dropPhase = 1.0f, dropInc = 0.0f, dropDepth = 0.0f;
    // settings
    uint8_t key[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    float outGain = 1.0f, hissGain = 0.0f, dropRate = 0.0f;
    bool toneOn = false;

    void configure(const uint8_t p[4])
    {
        if (memcmp(p, key, 4) == 0)
            return;
        memcpy(key, p, 4);
        const float drive = p[0] / 10.0f, wob = p[1] / 10.0f, hiss = p[2] / 10.0f, age = p[3] / 10.0f;
        tape.setup(0.5f + 0.4f * drive);
        outGain = powf(10.0f, -0.48f * drive); // (the drive's gain taken back: the loudness stays)
        // CHOW's controls: wow depth^3, its rate 4.5^0.3 - 1 Hz, variance and drift with it;
        // flutter sqrt(depth^3 * 81/625) at 0.1 * 1000^0.6 Hz (a cassette's 6 Hz)
        const float wd = 0.62f * wob, fd = 0.55f * wob;
        wf.wowDepth = wd * wd * wd;
        wf.wowHz = powf(4.5f, 0.3f) - 1.0f;
        wf.wowVar = 0.35f * wob;
        wf.flutterDepth = sqrtf(fd * fd * fd * 81.0f / 625.0f);
        wf.flutterHz = 0.1f * powf(1000.0f, 0.6f);
        // hiss: EffeTune's 60 Hz .. 12 kHz pink floor, -78 .. -42 dB
        hissGain = hiss > 0.0f ? dbToGain(-78.0f + 36.0f * hiss) * 0.11f : 0.0f;
        const float top = 12000.0f * powf(2.0f, -1.2f * age);
        hissHpC = 1.0f - expf(-kTwoPi * 60.0f / kSr);
        hissLpC = 1.0f - expf(-kTwoPi * top / kSr);
        // age: the treble a worn tape (and head) loses, 16 kHz down to 5 kHz (12 dB an octave)
        const float cut = 16000.0f * powf(2.0f, -1.65f * age);
        for (int c = 0; c < 2; c++)
            tone[c].lowpass(cut, 0.707f);
        toneOn = age > 0.0f;
        dropRate = age > 0.0f ? (40.0f * age * age) / 60.0f / kSr : 0.0f; // events a sample
    }

    void process(float* l, float* r, int n, float* delay, float noiseGain)
    {
        tape.process(l, r, n);
        if (delay != nullptr && wf.active())
            wf.process(l, r, n, delay, rng);
        for (int i = 0; i < n; i++)
        {
            float yl = l[i] * outGain, yr = r[i] * outGain;
            if (toneOn)
            {
                yl = tone[0].process(yl);
                yr = tone[1].process(yr);
            }
            if (dropRate > 0.0f)
            {
                // EffeTune: exponential waiting times, raised-cosine dips 20..150 ms deep 30..90 %
                if (dropBudget < 0.0f)
                    dropBudget = -logf(1.0f - rng.uni() * 0.999f);
                dropBudget -= dropRate;
                if (dropBudget <= 0.0f)
                {
                    if (dropPhase >= 1.0f) // (one arriving during a dip is lost, as on a tape)
                    {
                        dropPhase = 0.0f;
                        dropInc = 1.0f / ((0.02f + 0.13f * rng.uni()) * kSr);
                        dropDepth = 0.3f + 0.6f * rng.uni();
                    }
                    dropBudget = -1.0f; // the next waiting time, drawn on the next sample
                }
                if (dropPhase < 1.0f)
                {
                    const float g = 1.0f - dropDepth * (0.5f - 0.5f * sinTurns(dropPhase + 0.25f));
                    yl *= g;
                    yr *= g * (0.92f + 0.08f * g); // the right side a touch different
                    dropPhase += dropInc;
                }
            }
            if (hissGain > 0.0f)
            {
                const float a = fabsf(yl) + fabsf(yr);
                env += (a - env) * (a > env ? 0.01f : 0.0005f);
                const float g = hissGain * noiseGain * (1.0f + 1.5f * clampf(env, 0.0f, 1.0f));
                float h[2];
                for (int c = 0; c < 2; c++)
                {
                    const float x = pink[c].next(rng.bi());
                    hissHpState[c] += (x - hissHpState[c]) * hissHpC;
                    hissLpState[c] += ((x - hissHpState[c]) - hissLpState[c]) * hissLpC;
                    h[c] = hissLpState[c];
                }
                yl += h[0] * g;
                yr += h[1] * g;
            }
            l[i] = yl;
            r[i] = yr;
        }
    }
};

// ---------------------------------------------------------------- Vinyl (EffeTune Vinyl Artifacts)
struct Vinyl
{
    WowFlutter wf;
    Rng rng;
    Pink pink[2];
    Biquad pop[2], crackle[2], rumble[2], lowShelf[2], highShelf[2], tone[2];
    float crackleLevel[2] = { 0, 0 }, brown[2] = { 0, 0 };
    float rumbleFrom[2] = { 0, 0 }, rumbleTo[2] = { 0, 0 };
    int rumbleCtrl = 0;
    bool popLive[2] = { false, false };
    int popQuiet[2] = { 0, 0 };
    float lastIn[2] = { 0, 0 }, energy = 0.0f;
    uint8_t key[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    float popGain = 0, popProb = 0, crackleGain = 0, crackleProb = 0, hissGain = 0, rumbleGain = 0;
    static constexpr float kCrosstalk = 0.3f; // 60 % (EffeTune's default), halved as it does
    static constexpr float kReact = 0.25f;
    bool toneOn = false;

    void configure(const uint8_t p[4])
    {
        if (memcmp(p, key, 4) == 0)
            return;
        memcpy(key, p, 4);
        const float c = p[0] / 10.0f, po = p[1] / 10.0f, warp = p[2] / 10.0f, wear = p[3] / 10.0f;
        // 5 = EffeTune's defaults: 500 crackles a minute at -33 dB, 20 pops at -24 dB,
        // hiss -42 dB, rumble -50 dB
        const float crackles = c > 0.0f ? 2000.0f * powf(c, 2.0f) : 0.0f;
        crackleGain = c > 0.0f ? dbToGain(-45.0f + 24.0f * c) * 4.0f : 0.0f;
        crackleProb = crackles / 60.0f / kSr;
        const float pops = po > 0.0f ? 80.0f * powf(po, 2.0f) : 0.0f;
        popGain = po > 0.0f ? dbToGain(-36.0f + 24.0f * po) * 16.0f : 0.0f;
        popProb = pops / 60.0f / kSr;
        hissGain = wear > 0.0f ? dbToGain(-54.0f + 24.0f * wear) * 0.11f : 0.0f;
        rumbleGain = wear > 0.0f ? dbToGain(-62.0f + 24.0f * wear) : 0.0f;
        // a warped record: slow wow at 33 rpm (0.55 Hz), a little drift, no flutter to speak of
        const float wd = 0.55f * warp;
        wf.wowDepth = wd * wd * wd;
        wf.wowHz = 0.555f;
        wf.wowVar = 0.12f * warp;
        wf.flutterDepth = warp > 0.0f ? 0.004f : 0.0f;
        wf.flutterHz = 8.0f;
        for (int k = 0; k < 2; k++)
        {
            crackle[k].highpass(3500.0f, 0.707f);
            rumble[k].lowpass(70.0f * kControl, 0.707f); // (it runs at 1/8 of the rate)
            // EffeTune's noise profile 10: the noise warm (+ lows, - highs)
            lowShelf[k].shelf(50.0f, 20.0f, false);
            highShelf[k].shelf(2122.0f, -20.0f, true);
            // the music: a worn groove loses its top, 18 kHz down to 7 kHz (12 dB an octave)
            tone[k].lowpass(18000.0f * powf(2.0f, -1.35f * wear), 0.707f);
        }
        toneOn = wear > 0.0f;
    }

    void process(float* l, float* r, int n, float* delay, float noiseGain)
    {
        if (delay != nullptr && wf.active())
            wf.process(l, r, n, delay, rng);
        // the crackle reacts to the music: how fast it moves (EffeTune's velocity mode)
        float e = 0.0f;
        for (int i = 0; i < n; i++)
        {
            const float dl = l[i] - lastIn[0], dr = r[i] - lastIn[1];
            e += 0.5f * (dl * dl + dr * dr);
            lastIn[0] = l[i];
            lastIn[1] = r[i];
        }
        e = sqrtf(e / (float)(n > 0 ? n : 1));
        energy += (e - energy) * (e > energy ? 0.05f : 0.3f);
        const float control = clampf(energy * 2.0f, 0.0f, 1.0f) * kReact;
        const float pPop = popProb * (1.0f + control * 15.0f);
        const float pCrackle = crackleProb * (1.0f + control * 8.0f);
        const bool noisy = popGain > 0.0f || crackleGain > 0.0f || hissGain > 0.0f || rumbleGain > 0.0f;
        for (int i = 0; i < n; i++)
        {
            float yl = l[i], yr = r[i];
            if (toneOn)
            {
                yl = tone[0].process(yl);
                yr = tone[1].process(yr);
            }
            if (noisy)
            {
                const bool popNow = popGain > 0.0f && rng.uni() < pPop;
                const bool crackleNow = crackleGain > 0.0f && rng.uni() < pCrackle;
                float w[2];
                for (int c = 0; c < 2; c++)
                {
                    float sum = 0.0f;
                    if (popNow)
                    {
                        const float size = rng.uni(), inv = 1.0f - size;
                        pop[c].highpass(200.0f + 3800.0f * inv * inv, 0.7f + 0.8f * size);
                        sum += pop[c].process(rng.bi() * popGain);
                        popLive[c] = true;
                        popQuiet[c] = 0;
                    }
                    else if (popLive[c])
                    {
                        // ringing out: stop once it has died away (saves the filter)
                        const float y = pop[c].process(0.0f);
                        sum += y;
                        if (fabsf(y) < 1e-6f && ++popQuiet[c] > 64)
                        {
                            popLive[c] = false;
                            pop[c].reset();
                        }
                    }
                    if (crackleGain > 0.0f)
                    {
                        float& lv = crackleLevel[c];
                        if (crackleNow)
                        {
                            const float u = rng.uni();
                            lv += u * u * sqrtf(u) * 1.2f; // u^2.5
                            lv = lv > 2.0f ? 2.0f : lv;
                        }
                        if (lv > 1e-6f)
                        {
                            lv *= 0.992f;
                            sum += crackle[c].process(rng.bi() * crackleGain * lv);
                        }
                        else if (lv != 0.0f)
                        {
                            // the last of it rings out of the filter, then it rests (no work)
                            lv = 0.0f;
                            crackle[c].reset();
                        }
                    }
                    if (hissGain > 0.0f)
                        sum += pink[c].next(rng.bi()) * hissGain;
                    if (rumbleGain > 0.0f)
                    {
                        // under 70 Hz: worked out every 8 samples (a random walk 8 steps at once,
                        // the same spread), the steps between drawn straight
                        if (rumbleCtrl == 0)
                        {
                            float step = 0.0f;
                            for (int k = 0; k < 2; k++)
                                step += rng.bi();
                            brown[c] = clampf(brown[c] + step * 0.02f * 1.7320508f, -0.95f, 0.95f);
                            rumbleFrom[c] = rumbleTo[c];
                            rumbleTo[c] = rumble[c].process(brown[c] * rumbleGain);
                        }
                        sum += rumbleTo[c] + (rumbleFrom[c] - rumbleTo[c]) * ((float)rumbleCtrl * (1.0f / kControl));
                    }
                    w[c] = highShelf[c].process(lowShelf[c].process(sum));
                }
                rumbleCtrl = rumbleCtrl == 0 ? kControl - 1 : rumbleCtrl - 1;
                const float wl = w[0] * (1.0f - kCrosstalk) + w[1] * kCrosstalk;
                const float wr = w[1] * (1.0f - kCrosstalk) + w[0] * kCrosstalk;
                yl += wl * noiseGain;
                yr += wr * noiseGain;
            }
            l[i] = yl;
            r[i] = yr;
        }
    }
};

// ---------------------------------------------------------------- Lo-fi (Airwindows DeRez3)
struct Lofi
{
    float rezA = 1.0f, rezB = 1.0f, bitA = 16.0f, bitB = 16.0f, wetA = 1.0f, wetB = 1.0f;
    float bezCycle = 0.0f, sampL = 0.0f, sampR = 0.0f, AL = 0, BL = 0, CL = 0, AR = 0, BR = 0, CR = 0;
    Biquad toneA[2], toneB[2];
    bool toneOn = false;
    uint8_t key[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    float rezTarget = 1.0f, bitTarget = 16.0f, wetTarget = 1.0f;

    void configure(const uint8_t p[4])
    {
        if (memcmp(p, key, 4) == 0)
            return;
        memcpy(key, p, 4);
        const float rate = p[0] / 10.0f, bits = p[1] / 10.0f, tone = p[2] / 10.0f, mix = p[3] / 10.0f;
        // DeRez3's A: rez = A^3 (1 = every sample); 10 = about 2 kHz
        const float A = 1.0f - 0.643f * rate;
        rezTarget = A * A * A;
        // its B: bits = B * 15 + 1; 0 = 16 bits (untouched) .. 10 = 4 bits
        bitTarget = 16.0f - 12.0f * bits;
        wetTarget = mix;
        const float cut = 18000.0f * powf(2.0f, -2.6f * tone);
        for (int c = 0; c < 2; c++)
        {
            toneA[c].lowpass(cut, 0.6f);
            toneB[c].lowpass(cut, 0.9f);
        }
        toneOn = tone > 0.0f;
    }

    void process(float* l, float* r, int n)
    {
        rezA = rezB;
        rezB = rezTarget;
        bitA = bitB;
        bitB = bitTarget;
        wetA = wetB;
        wetB = wetTarget;
        const bool crush = bitA < 15.99f || bitB < 15.99f;
        const float bf = exp2f(bitB); // (the block's target; once a block)
        const float half = 0.5f / bf;
        const float invBf = 1.0f / bf;
        const float inv = 1.0f / (float)(n > 0 ? n : 1);
        for (int i = 0; i < n; i++)
        {
            const float t = (float)(n - 1 - i) * inv; // the plugin's ramp across the block
            float rez = rezA * t + rezB * (1.0f - t);
            const float wet = wetA * t + wetB * (1.0f - t);
            if (rez < 0.0005f)
                rez = 0.0005f;
            const float dryL = l[i], dryR = r[i];
            float xl = dryL, xr = dryR;
            if (crush)
            {
                xl = floorf(xl * bf + half) * invBf;
                xr = floorf(xr * bf + half) * invBf;
            }
            if (rez >= 0.999f)
            {
                // Rate 0: no rate reduction at all (DeRez3 would still average two samples)
                float yl = xl, yr = xr;
                if (toneOn)
                {
                    yl = toneB[0].process(toneA[0].process(yl));
                    yr = toneB[1].process(toneA[1].process(yr));
                }
                AL = BL = CL = xl;
                AR = BR = CR = xr;
                bezCycle = 0.0f;
                l[i] = yl * wet + dryL * (1.0f - wet);
                r[i] = yr * wet + dryR * (1.0f - wet);
                continue;
            }
            bezCycle += rez;
            sampL += xl * rez;
            sampR += xr * rez;
            if (bezCycle > 1.0f)
            {
                bezCycle -= 1.0f;
                CL = BL;
                BL = AL;
                AL = xl;
                sampL = 0.0f;
                CR = BR;
                BR = AR;
                AR = xr;
                sampR = 0.0f;
            }
            const float cy = bezCycle;
            const float CBL = CL * (1.0f - cy) + BL * cy, CBR = CR * (1.0f - cy) + BR * cy;
            const float BAL = BL * (1.0f - cy) + AL * cy, BAR = BR * (1.0f - cy) + AR * cy;
            float yl = (BL + CBL * (1.0f - cy) + BAL * cy) * 0.5f;
            float yr = (BR + CBR * (1.0f - cy) + BAR * cy) * 0.5f;
            if (toneOn)
            {
                yl = toneB[0].process(toneA[0].process(yl));
                yr = toneB[1].process(toneA[1].process(yr));
            }
            l[i] = yl * wet + dryL * (1.0f - wet);
            r[i] = yr * wet + dryR * (1.0f - wet);
        }
    }
};

} // namespace colour
} // namespace master
} // namespace gibgob

#endif
