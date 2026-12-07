// GibGob OS autotune DSP (core/source/gibgob/AutotuneFx): does it land on the right note?
#include "gibgob/AutotuneFx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

using namespace gibgob::autotune;

static int failures = 0;
#define CHECK(c, ...)                                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(c))                                                                                                      \
        {                                                                                                              \
            printf("FAIL line %d: ", __LINE__);                                                                        \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static Tuner::Memory s_mem;
constexpr int kRate = 44100;
constexpr int kBlock = 128;

static float noteHz(float note) { return 440.0f * powf(2.0f, (note - 69.0f) / 12.0f); }

// a voice-like tone: a few harmonics, falling off
static std::vector<int16_t> tone(float hz, float seconds, float amp = 0.3f, float vibratoCents = 0.0f)
{
    std::vector<int16_t> out((size_t)(seconds * kRate));
    double ph = 0.0;
    for (size_t i = 0; i < out.size(); i++)
    {
        const float vib = powf(2.0f, vibratoCents / 1200.0f * sinf(2.0f * (float)M_PI * 5.5f * i / kRate));
        ph += hz * vib / kRate;
        float v = 0.0f;
        for (int h = 1; h <= 8; h++)
            v += sinf(2.0f * (float)M_PI * (float)(ph * h)) / (float)(h * h) * (h == 1 ? 1.0f : 1.6f);
        out[i] = (int16_t)(v * amp * 22000.0f);
    }
    return out;
}

static std::vector<int16_t> run(Tuner& t, std::vector<int16_t> x, const Settings& s, uint16_t harmony = 0,
                                std::vector<int16_t>* right = nullptr)
{
    for (size_t i = 0; i + kBlock <= x.size(); i += kBlock)
        t.process(&x[i], right ? &(*right)[i] : nullptr, kBlock, s, harmony);
    return x;
}

// pitch of x[from, from + len) by autocorrelation, refined
static float measure(const std::vector<int16_t>& x, size_t from, size_t len)
{
    int bestLag = 0;
    double best = -1e30;
    std::vector<double> c(kRate / 50 + 2, 0.0);
    for (int lag = kRate / 1500; lag <= kRate / 50; lag++)
    {
        double s = 0, e1 = 0, e2 = 0;
        for (size_t i = from; i < from + len; i++)
        {
            s += (double)x[i] * x[i + lag];
            e1 += (double)x[i] * x[i];
            e2 += (double)x[i + lag] * x[i + lag];
        }
        c[lag] = s / sqrt(e1 * e2 + 1e-9);
    }
    // the first strong peak (not an octave below)
    double top = 0;
    for (int lag = kRate / 1500; lag <= kRate / 50; lag++)
        top = c[lag] > top ? c[lag] : top;
    for (int lag = kRate / 1500 + 1; lag < kRate / 50; lag++)
        if (c[lag] > 0.9 * top && c[lag] >= c[lag - 1] && c[lag] >= c[lag + 1])
        {
            bestLag = lag;
            break;
        }
    (void)best;
    if (bestLag == 0)
        return 0;
    const double a = c[bestLag - 1], b = c[bestLag], d = c[bestLag + 1];
    const double den = a - 2 * b + d;
    const double shift = fabs(den) > 1e-12 ? 0.5 * (a - d) / den : 0;
    return (float)(kRate / (bestLag + shift));
}

static float cents(float a, float b) { return 1200.0f * log2f(a / b); }

static float lands(float inHz, const Settings& s, uint16_t harmony = 0, float seconds = 1.0f)
{
    Tuner t;
    t.init(&s_mem);
    auto y = run(t, tone(inHz, seconds), s, harmony);
    return measure(y, y.size() - 8000, 4096);
}

int main()
{
    Settings hard;
    hard.amount = 100;
    hard.speed = 0;

    // scale masks
    CHECK(allowedNotes(kMajor, 0, 0) == 0x0AB5, "C major mask %03x", allowedNotes(kMajor, 0, 0));
    CHECK(allowedNotes(kMinor, 9, 0) == allowedNotes(kMajor, 0, 0), "A minor = C major notes");
    CHECK(allowedNotes(kChords, 0, 0) == 0x0FFF, "no chord: every note");
    CHECK(allowedNotes(kChords, 5, 0x0091) == 0x0091, "chords: the harmony, key ignored");

    // chromatic: 452 Hz goes to A 440
    {
        float f = lands(452.0f, hard);
        printf("chromatic 452 Hz -> %.2f Hz\n", f);
        CHECK(fabsf(cents(f, 440.0f)) < 8.0f, "452 -> %.2f, want 440", f);
    }
    // in tune already: stays
    {
        float f = lands(440.0f, hard);
        CHECK(fabsf(cents(f, 440.0f)) < 5.0f, "440 stays: %.2f", f);
    }
    // C major: between C# and D, goes to D (C# not in the key)
    {
        Settings s = hard;
        s.scale = kMajor;
        s.key = 0;
        float f = lands(285.0f, s);
        printf("C major 285 Hz -> %.2f Hz (D %.2f)\n", f, noteHz(62));
        CHECK(fabsf(cents(f, noteHz(62))) < 8.0f, "C major 285 -> %.2f", f);
        // a hair above C# goes down to C when C is nearer than D
        f = lands(272.0f, s);
        CHECK(fabsf(cents(f, noteHz(60))) < 8.0f, "C major 272 -> %.2f (C)", f);
    }
    // A minor pentatonic: 360 Hz (F#4 is 370) goes to E or G: G 392 is 1.47 st, E 329.6 is 1.53 st
    {
        Settings s = hard;
        s.scale = kPentaMinor;
        s.key = 9;
        float f = lands(360.0f, s);
        printf("A minor penta 360 Hz -> %.2f Hz\n", f);
        CHECK(fabsf(cents(f, noteHz(67))) < 8.0f, "penta 360 -> %.2f (G)", f);
    }
    // chords: E G B sounding, 400 Hz -> G 392; with only A sounding -> A 440
    {
        Settings s = hard;
        s.scale = kChords;
        uint16_t egb = (1 << 4) | (1 << 7) | (1 << 11);
        float f = lands(400.0f, s, egb);
        printf("chords EGB 400 Hz -> %.2f Hz\n", f);
        CHECK(fabsf(cents(f, noteHz(67))) < 8.0f, "chords 400 -> %.2f (G)", f);
        f = lands(415.0f, s, 1 << 9);
        CHECK(fabsf(cents(f, 440.0f)) < 8.0f, "chord A 415 -> %.2f", f);
    }
    // low voice: 100 Hz -> G2 98
    {
        float f = lands(100.0f, hard, 0, 1.5f);
        printf("chromatic 100 Hz -> %.2f Hz\n", f);
        CHECK(fabsf(cents(f, noteHz(43))) < 8.0f, "100 -> %.2f (98)", f);
    }
    // high: 700 Hz -> F5 698.5 (in tune already) / 720 -> F#5 740
    {
        float f = lands(725.0f, hard);
        printf("chromatic 725 Hz -> %.2f Hz\n", f);
        CHECK(fabsf(cents(f, noteHz(78))) < 10.0f, "725 -> %.2f (740)", f);
    }
    // amount 50: half the correction (in semitones)
    {
        Settings s = hard;
        s.amount = 50;
        float f = lands(452.0f, s);
        const float want = 452.0f * powf(2.0f, 0.5f * cents(440.0f, 452.0f) / 1200.0f);
        printf("amount 50: 452 Hz -> %.2f Hz (want %.2f)\n", f, want);
        CHECK(fabsf(cents(f, want)) < 6.0f, "amount 50 -> %.2f", f);
    }
    // speed: slow glides, then lands
    {
        Settings s = hard;
        s.speed = 100;
        Tuner t;
        t.init(&s_mem);
        auto y = run(t, tone(452.0f, 2.0f), s);
        float early = measure(y, 2200, 2048);  // ~50 ms in
        float late = measure(y, y.size() - 8000, 4096);
        printf("speed 100: early %.2f Hz, late %.2f Hz\n", early, late);
        CHECK(fabsf(cents(early, 452.0f)) < 20.0f, "slow: barely moved yet (%.2f)", early);
        CHECK(fabsf(cents(late, 440.0f)) < 8.0f, "slow: lands (%.2f)", late);
    }
    // hard tune flattens vibrato, slow tune keeps it
    {
        auto spread = [](const Settings& s) {
            Tuner t;
            t.init(&s_mem);
            auto y = run(t, tone(440.0f, 2.0f, 0.3f, 40.0f), s);
            float lo = 1e9f, hi = 0;
            for (size_t at = 22050; at + 2048 + 900 < y.size(); at += 1100)
            {
                float f = measure(y, at, 1024);
                if (f > 0)
                {
                    lo = f < lo ? f : lo;
                    hi = f > hi ? f : hi;
                }
            }
            return cents(hi, lo);
        };
        Settings slow = hard;
        slow.speed = 60;
        Settings off = hard;
        off.amount = 0;
        float inSpread = spread(off), hardSpread = spread(hard), slowSpread = spread(slow);
        printf("vibrato: input %.1f cents wide, hard tune leaves %.1f, slow tune %.1f\n", inSpread, hardSpread,
               slowSpread);
        CHECK(hardSpread < inSpread * 0.5f && slowSpread > inSpread * 0.8f, "vibrato handling");
    }
    // a sine at a steady pitch keeps a steady level (the two heads stay in phase)
    {
        Tuner t;
        t.init(&s_mem);
        std::vector<int16_t> x((size_t)kRate);
        for (size_t i = 0; i < x.size(); i++)
            x[i] = (int16_t)(8000 * sinf(2 * (float)M_PI * 452.0f * i / kRate));
        auto y = run(t, x, hard);
        float lo = 1e9f, hi = 0;
        for (size_t b = kRate / 2; b + 512 <= y.size(); b += 512)
        {
            double e = 0;
            for (int i = 0; i < 512; i++)
                e += (double)y[b + i] * y[b + i];
            float rms = sqrtf((float)(e / 512));
            lo = rms < lo ? rms : lo;
            hi = rms > hi ? rms : hi;
        }
        printf("sine level ripple while shifting: %.2f dB\n", 20 * log10f(hi / lo));
        CHECK(hi / lo < 1.26f, "level ripple %.2f dB", 20 * log10f(hi / lo));
    }
    // noise: no correction runaway, level about the same, stereo channels both processed
    {
        Tuner t;
        t.init(&s_mem);
        std::vector<int16_t> l((size_t)kRate), r((size_t)kRate);
        srand(1);
        double el = 0;
        for (size_t i = 0; i < l.size(); i++)
        {
            l[i] = (int16_t)((rand() % 16001) - 8000);
            r[i] = (int16_t)(l[i] / 2);
            el += (double)l[i] * l[i];
        }
        auto y = run(t, l, hard, 0, &r);
        double eo = 0, er = 0;
        for (size_t i = 0; i < y.size(); i++)
        {
            eo += (double)y[i] * y[i];
            er += (double)r[i] * r[i];
        }
        printf("noise: level %.2f dB, right/left %.2f dB, correction %.2f st\n", 10 * log10(eo / el),
               10 * log10(er / eo), t.correction());
        CHECK(fabs(10 * log10(eo / el)) < 3.0, "noise level");
        CHECK(fabs(10 * log10(er / eo) + 6.02) < 1.0, "right channel processed alike");
        CHECK(fabsf(t.correction()) <= 6.0f, "correction bounded");
    }
    // silence in, silence out
    {
        Tuner t;
        t.init(&s_mem);
        std::vector<int16_t> z((size_t)kRate / 2, 0);
        auto y = run(t, z, hard);
        int peak = 0;
        for (auto v : y)
            peak = abs(v) > peak ? abs(v) : peak;
        CHECK(peak == 0 && !t.voiced(), "silence");
    }

    if (failures)
    {
        printf("autotune_test: %d FAILED\n", failures);
        return 1;
    }
    printf("autotune_test: all passed\n");
    return 0;
}
