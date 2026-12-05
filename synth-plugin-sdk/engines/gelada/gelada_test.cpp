// GELADA DSP tests (host): voicings, locks, pitch, band limiting, levels, CPU.
//   g++ -O2 -std=c++20 -I.. gelada_test.cpp -o t && ./t
#include "gelada/gelada_dsp.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace gelada;

static int fails = 0;
#define CHECK(c, ...)                                                                                        \
    do                                                                                                       \
    {                                                                                                        \
        if (!(c))                                                                                            \
        {                                                                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                      \
            printf(__VA_ARGS__);                                                                             \
            printf("\n");                                                                                    \
            fails++;                                                                                         \
        }                                                                                                    \
    } while (0)

static void sounding(const Voicing& v, std::vector<float>& out)
{
    out.clear();
    for (int i = 0; i < v.count; ++i)
        if (v.level[i] > 0.99f)
            out.push_back(v.semis[i]);
    std::sort(out.begin(), out.end());
}

static void testVoicings()
{
    Params p;
    Lock none;
    Voicing v;
    std::vector<float> s;
    p.type = kUnisonTypes + 1; // Major
    CHECK(std::string(chordShapes()[p.type].name) == "Major", "type 4 is Major");
    // root position at 0.25
    chordFor(p, none, 0.25f, v);
    sounding(v, s);
    CHECK(s.size() == 4 && s[0] == 0 && s[1] == 4 && s[2] == 7 && s[3] == 12, "Major root position");
    // the root alone at 0
    chordFor(p, none, 0.0f, v);
    CHECK(v.level[0] == 1.0f && v.level[1] == 0.0f && v.level[3] == 0.0f, "root alone at 0");
    // first inversion: the root an octave up
    chordFor(p, none, 0.25f + 0.5f / 3.0f, v);
    sounding(v, s);
    CHECK(s.size() == 4 && s[0] == 4 && s[3] == 12, "1st inversion: %g %g %g %g", s[0], s[1], s[2], s[3]);
    // all the way through the inversions: never a note above 2 octaves, always 4 notes at the steps
    for (int k = 0; k <= 3; ++k)
    {
        chordFor(p, none, 0.25f + 0.5f * k / 3.0f, v);
        sounding(v, s);
        CHECK(s.size() == 4, "inversion %d: 4 notes (%zu)", k, s.size());
        for (float x : s)
            CHECK(x >= -12 && x <= 24, "inversion %d in range (%g)", k, x);
    }
    // the dip between: the moving note fades through silence (no pitch jump heard)
    chordFor(p, none, 0.25f + 0.25f / 3.0f, v);
    float minLev = 1.0f;
    for (int i = 0; i < v.count; ++i)
        minLev = std::min(minLev, v.level[i]);
    CHECK(minLev < 0.01f, "half way: the moving note silent (%g)", minLev);
    // the open end: drop 2 and wider, still the same pitch classes
    for (float b : { 0.8f, 0.9f, 1.0f })
    {
        chordFor(p, none, b, v);
        for (int i = 0; i < v.count; ++i)
        {
            const int pc = (((int)v.semis[i]) % 12 + 12) % 12;
            CHECK(pc == 0 || pc == 4 || pc == 7, "open %g: pitch class %d", b, pc);
        }
    }
    // continuity: walking Balance never jumps a note that is sounding by more than an octave
    Voicing prev;
    chordFor(p, none, 0.0f, prev);
    for (int i = 1; i <= 1000; ++i)
    {
        chordFor(p, none, i / 1000.0f, v);
        for (int k = 0; k < 4; ++k)
            if (v.level[k] > 0.05f && prev.level[k] > 0.05f)
                CHECK(std::fabs(v.semis[k] - prev.semis[k]) < 0.01f, "balance %g: note %d jumps while heard", i / 1000.0f, k);
        prev = v;
    }
    // unison: copies at 0, fading in
    p.type = 2; // x4
    chordFor(p, none, 0.25f, v);
    CHECK(v.count == 4 && v.semis[3] == 0 && v.level[3] > 0.99f, "unison x4");
    chordFor(p, none, 0.0f, v);
    CHECK(v.level[1] == 0.0f, "unison: copies out at 0");
    // every type: 4 notes, ascending, in 3 octaves
    for (int t = kUnisonTypes; t < kTypeCount; ++t)
    {
        const ChordShape& c = chordShapes()[t];
        for (int i = 1; i < 4; ++i)
            CHECK(c.notes[i] > c.notes[i - 1] && c.notes[i] <= 36, "type %s ascending", c.name);
    }
    // a lock: its notes, whatever the Type
    Lock lk;
    CHECK(lockCC(lk, kLockIntervalCC + 0, 3) && lockCC(lk, kLockIntervalCC + 1, 7) && lockCC(lk, kLockIntervalCC + 2, 10) &&
            lockCC(lk, kLockIntervalCC + 3, 14) && lockCC(lk, kLockCountCC, 5),
          "lock CCs taken");
    CHECK(!lockCC(lk, 74, 5), "other CCs left alone");
    p.type = kUnisonTypes; // minor
    chordFor(p, lk, 0.25f, v);
    sounding(v, s);
    CHECK(s.size() == 5 && s[0] == 0 && s[1] == 3 && s[2] == 7 && s[3] == 10 && s[4] == 14, "lock: m9 from CCs");
    lockCC(lk, kLockCountCC, 0);
    chordFor(p, lk, 0.25f, v);
    sounding(v, s);
    CHECK(s.size() == 4 && s[1] == 3, "lock off: the Type again");
    lockCC(lk, kLockCountCC, 99);
    CHECK(lk.count == kMaxOsc, "lock count capped");
}

struct Out
{
    std::vector<float> l, r;
};

static Out play(const Params& p, float note, float seconds, float offAt = 1e9f, float vel = 0.8f)
{
    Voice v;
    v.init(3);
    v.noteOn(p, note, vel);
    const int n = (int)(seconds * kSampleRate);
    Out o;
    o.l.assign(n, 0.0f);
    o.r.assign(n, 0.0f);
    for (int s = 0; s < n; s += 128)
    {
        if (s / kSampleRate >= offAt && s / kSampleRate < offAt + 128 / kSampleRate)
            v.noteOff(p);
        v.render(p, 0.0f, 120.0f, &o.l[s], &o.r[s], std::min(128, n - s));
    }
    return o;
}

// the frequency of the strongest of a few candidates (Goertzel)
static float power(const std::vector<float>& x, int from, int len, float hz)
{
    const float w = 2.0f * 3.14159265f * hz / kSampleRate;
    const float c = 2.0f * cosf(w);
    float s1 = 0, s2 = 0;
    for (int i = from; i < from + len; ++i)
    {
        const float win = 0.5f - 0.5f * cosf(2.0f * 3.14159265f * (i - from) / len);
        const float s0 = x[i] * win + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}

static void testSound()
{
    CHECK(Tables::acquire(), "tables made");
    // a sine Major chord at A3 (57): its four notes are there, others not
    Params p;
    p.wave = 0.0f;
    p.waveSpread = 0.0f;
    p.detune = 0.0f;
    p.cutoff = 18000.0f;
    p.filterEnv = 0.0f;
    p.lfo[0].amount = 0.0f;
    p.balance = 0.25f;
    Out o = play(p, 57.0f, 1.0f);
    const float f0 = 220.0f;
    const float on[4] = { f0, f0 * powf(2.0f, 4 / 12.0f), f0 * powf(2.0f, 7 / 12.0f), f0 * 2.0f };
    const float off[3] = { f0 * powf(2.0f, 3 / 12.0f), f0 * powf(2.0f, 5 / 12.0f), f0 * powf(2.0f, 10 / 12.0f) };
    float minOn = 1e30f, maxOff = 0.0f;
    for (float f : on)
        minOn = std::min(minOn, power(o.l, 8820, 16384, f) + power(o.r, 8820, 16384, f));
    for (float f : off)
        maxOff = std::max(maxOff, power(o.l, 8820, 16384, f) + power(o.r, 8820, 16384, f));
    CHECK(minOn > 50.0f * maxOff, "sine Major: chord tones %g vs others %g", minOn, maxOff);
    // levels: a chord about as loud as one note (no clipping, not quiet)
    float peak = 0, rms = 0;
    for (size_t i = 0; i < o.l.size(); ++i)
    {
        peak = std::max(peak, std::fabs(o.l[i]));
        rms += o.l[i] * o.l[i];
    }
    rms = sqrtf(rms / o.l.size());
    CHECK(peak < 0.95f && rms > 0.03f, "chord level: peak %g rms %g", peak, rms);
    // every wave, every type, high and low notes, full reso: finite, bounded
    for (int w = 0; w <= 7; ++w)
        for (int t = 0; t < kTypeCount; t += 4)
            for (float note : { 24.0f, 60.0f, 96.0f, 115.0f })
            {
                Params q;
                q.wave = w / 7.0f;
                q.type = (uint8_t)t;
                q.reso = 1.0f;
                q.drive = 1.0f;
                q.balance = 1.0f;
                q.detune = 1.0f;
                Out x = play(q, note, 0.3f);
                float pk = 0;
                bool finite = true;
                for (float s : x.l)
                {
                    finite = finite && std::isfinite(s);
                    pk = std::max(pk, std::fabs(s));
                }
                CHECK(finite && pk < 3.0f, "wave %d type %d note %g: peak %g", w, t, note, pk);
            }
    // band limiting: a saw at a high note leaves little energy away from its harmonics; Raw folds back
    auto alias = [&](bool raw) {
        Params q;
        q.wave = 3.0f / 7.0f; // saw
        q.waveSpread = 0;
        q.type = 0; // unison x2 ..
        q.balance = 0.0f; // .. the root alone
        q.detune = 0;
        q.cutoff = 19000.0f;
        q.filterEnv = 0;
        q.lfo[0].amount = 0;
        q.raw = raw ? 1 : 0;
        q.drive = 0.0f;
        q.volume = 0.28f; // under the output's knee
        Out x = play(q, 100.0f, 0.6f); // 2637 Hz
        const float fh = 440.0f * powf(2.0f, (100 - 69) / 12.0f);
        float harm = 0, other = 0;
        for (int b = 0; b < 200; ++b)
        {
            const float f = 100.0f + b * 105.0f;
            const float k = f / fh;
            const float pw = power(x.l, 4410, 16384, f);
            if (std::fabs(k - std::round(k)) < 0.03f)
                harm += pw;
            else
                other += pw;
        }
        return other / harm;
    };
    const float clean = alias(false), raw = alias(true);
    CHECK(clean < 0.01f, "band limited: aliasing %g", clean);
    CHECK(raw > clean * 3.0f, "raw aliases more (%g vs %g)", raw, clean);
    // release: silent and done after the release
    Params r;
    r.release = 0.2f;
    Voice v;
    v.init(1);
    v.noteOn(r, 60, 0.8f);
    std::vector<float> L(128), R(128);
    for (int i = 0; i < 100; ++i)
        v.render(r, 0, 120, L.data(), R.data(), 128);
    v.noteOff(r);
    for (int i = 0; i < 400 && v.active(); ++i)
    {
        std::fill(L.begin(), L.end(), 0.0f);
        v.render(r, 0, 120, L.data(), R.data(), 128);
    }
    CHECK(!v.active(), "voice ends after its release");
    // CPU: 6 oscillators, 4 voices
    {
        Params q;
        Lock lk;
        lk.count = 6;
        for (int i = 0; i < 5; ++i)
            lk.interval[i] = (uint8_t)(3 + 4 * i);
        q.lock = lk;
        Voice vs[4];
        for (int k = 0; k < 4; ++k)
        {
            vs[k].init(k);
            vs[k].noteOn(q, 48.0f + 3 * k, 0.8f);
        }
        const int blocks = 44100 * 4 / 128;
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
            for (auto& x : vs)
                x.render(q, 0, 120, L.data(), R.data(), 128);
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        printf("cpu: 4 voices x 6 oscillators, 4 s of audio in %.3f s (host)\n", sec);
    }
}

int main()
{
    testVoicings();
    testSound();
    if (fails)
    {
        printf("gelada_test: %d failures\n", fails);
        return 1;
    }
    printf("gelada_test: all passed\n");
    return 0;
}
