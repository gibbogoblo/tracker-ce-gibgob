// HOWLER DSP tests (on the computer):
//   g++ -O2 -std=c++20 -I.. howler_test.cpp -o t && ./t [preview-dir]
// With a directory: also writes WAV previews (acid lines, the mellow bass, the drives).
#include "howler/howler_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace howl;

static int failures = 0;
#define CHECK(c, ...)                                                                                        \
    do                                                                                                       \
    {                                                                                                        \
        if (!(c))                                                                                            \
        {                                                                                                    \
            printf("FAIL line %d: %s  ", __LINE__, #c);                                                       \
            printf(__VA_ARGS__);                                                                             \
            printf("\n");                                                                                    \
            failures++;                                                                                      \
        }                                                                                                    \
    } while (0)

struct Step
{
    int note;     // 0: rest
    bool accent;
    bool slide;   // slides into the next note
};

// a 303 style sequencer: a step's note starts at the step, ends half way through it, or carries on
// (no note off) into the next one when it slides
static std::vector<float> play(const Params& p, const Step* steps, int count, int loops, float bpm = 130.0f)
{
    Voice v;
    v.init();
    const int stepLen = (int)(44100.0f * 15.0f / bpm);
    std::vector<float> out;
    bool sliding = false;
    for (int l = 0; l < loops; l++)
        for (int s = 0; s < count; s++)
        {
            const Step& st = steps[s];
            if (st.note > 0)
                v.noteOn(p, (float)st.note, st.accent ? 1.0f : 0.69f, sliding);
            sliding = st.note > 0 && st.slide;
            for (int at = 0; at < stepLen; at += 32)
            {
                if (at >= stepLen / 2 && at - 32 < stepLen / 2 && st.note > 0 && !st.slide)
                    v.noteOff();
                float L[32] = {}, R[32] = {};
                const int n = std::min(32, stepLen - at);
                v.render(p, 0.0f, bpm, L, R, n);
                for (int i = 0; i < n; i++)
                    out.push_back(0.5f * (L[i] + R[i]));
            }
        }
    return out;
}

static std::vector<float> holdNote(const Params& p, int nn, float vel, float holdSec, float totalSec)
{
    Voice v;
    v.init();
    v.noteOn(p, (float)nn, vel, false);
    std::vector<float> out;
    const int total = (int)(totalSec * 44100), hold = (int)(holdSec * 44100);
    for (int s = 0; s < total; s += 32)
    {
        if (s >= hold && s - 32 < hold)
            v.noteOff();
        float L[32] = {}, R[32] = {};
        const int n = std::min(32, total - s);
        v.render(p, 0.0f, 120.0f, L, R, n);
        for (int i = 0; i < n; i++)
            out.push_back(0.5f * (L[i] + R[i]));
    }
    return out;
}

static float rms(const std::vector<float>& x, int from, int to)
{
    double e = 0;
    to = std::min(to, (int)x.size());
    for (int i = from; i < to; ++i)
        e += (double)x[i] * x[i];
    return (float)std::sqrt(e / std::max(1, to - from));
}
static float peak(const std::vector<float>& x)
{
    float m = 0;
    for (float v : x)
        m = std::max(m, std::fabs(v));
    return m;
}
static bool finite(const std::vector<float>& x)
{
    for (float v : x)
        if (!std::isfinite(v))
            return false;
    return true;
}
// pitch by autocorrelation: the best lag around the expected one
static float pitchOf(const std::vector<float>& x, int from, int to, float expect = 110.0f)
{
    double best = -2;
    double bestLag = 0;
    const int lo = (int)(44100.0f / expect / 1.4f), hi = (int)(44100.0f / expect * 1.4f);
    std::vector<double> rr(hi + 2, 0.0);
    for (int lag = lo - 1; lag <= hi + 1; lag++)
    {
        double num = 0, d0 = 0, d1 = 0;
        for (int i = from; i + lag < to && i < from + 8000; i++)
        {
            num += (double)x[i] * x[i + lag];
            d0 += (double)x[i] * x[i];
            d1 += (double)x[i + lag] * x[i + lag];
        }
        rr[lag] = num / std::sqrt(d0 * d1 + 1e-12);
    }
    for (int lag = lo; lag <= hi; lag++)
        if (rr[lag] > best)
        {
            best = rr[lag];
            const double a = rr[lag - 1], b = rr[lag], c = rr[lag + 1];
            const double d = a - 2 * b + c;
            bestLag = lag + (d != 0 ? 0.5 * (a - c) / d : 0.0);
        }
    return bestLag > 0 ? (float)(44100.0 / bestLag) : 0.0f;
}
// the level of one frequency (Goertzel)
static float toneLevel(const std::vector<float>& x, int from, int to, float hz)
{
    const double w = 2 * M_PI * hz / 44100.0, c = 2 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (int i = from; i < to; i++)
    {
        const double s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return (float)(std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / (to - from));
}

// a rough brightness: the share of the first difference's energy
static float brightness(const std::vector<float>& x, int from, int to)
{
    double e = 0, d = 0;
    to = std::min(to, (int)x.size());
    for (int i = from + 1; i < to; ++i)
    {
        e += (double)x[i] * x[i];
        const double df = x[i] - x[i - 1];
        d += df * df;
    }
    return (float)(d / (e + 1e-12));
}

static void writeWav(const char* path, const std::vector<float>& m)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    const uint32_t n = (uint32_t)m.size(), bytes = n * 4;
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16(2);
    u32(44100);
    u32(44100 * 4);
    u16(4);
    u16(16);
    fwrite("data", 1, 4, f);
    u32(bytes);
    for (uint32_t i = 0; i < n; ++i)
    {
        const int16_t a = (int16_t)std::lround(std::clamp(m[i], -1.0f, 1.0f) * 32000.0f);
        fwrite(&a, 2, 1, f);
        fwrite(&a, 2, 1, f);
    }
    fclose(f);
}

// the classic: accents and slides
static const Step kAcid[16] = {
    { 36, true, false }, { 36, false, false }, { 48, false, true }, { 36, false, false },
    { 39, true, false }, { 0, false, false },  { 36, false, true }, { 43, false, false },
    { 36, false, false }, { 48, true, true },  { 46, false, false }, { 36, false, false },
    { 41, true, false }, { 36, false, true },  { 39, false, false }, { 0, false, false },
};

int main(int argc, char** argv)
{
    const char* dir = argc > 1 ? argv[1] : nullptr;
    Params p;

    // pitch: A2 (110 Hz) on the saw, and with the square, with the filter open
    {
        Params q = p;
        q.cutoff = 3000.0f;
        q.envMod = 0.0f;
        q.reso = 0.0f;
        auto x = holdNote(q, 45, 0.7f, 1.0f, 1.0f);
        const float f = pitchOf(x, 8000, 30000);
        printf("pitch saw: %.1f Hz\n", f);
        CHECK(std::fabs(f - 110.0f) < 1.5f, "%.2f", f);
        q.wave = 1.0f;
        x = holdNote(q, 45, 0.7f, 1.0f, 1.0f);
        const float f2 = pitchOf(x, 8000, 30000);
        printf("pitch square: %.1f Hz\n", f2);
        CHECK(std::fabs(f2 - 110.0f) < 1.5f, "%.2f", f2);
        q.wave = 0.0f;
        q.tune = 12.0f;
        x = holdNote(q, 45, 0.7f, 1.0f, 1.0f);
        const float f3 = pitchOf(x, 8000, 30000, 220.0f);
        CHECK(std::fabs(f3 - 220.0f) < 3.0f, "tune +12: %.2f", f3);
        // the sub: an octave down in it
        q.tune = 0.0f;
        const float noSub = toneLevel(x, 8000, 30000, 55.0f);
        q.sub = 1.0f;
        x = holdNote(q, 45, 0.7f, 1.0f, 1.0f);
        const float withSub = toneLevel(x, 8000, 30000, 55.0f);
        printf("55 Hz: %.4f without the sub, %.4f with it\n", noSub, withSub);
        CHECK(withSub > 10.0f * noSub + 0.002f, "no sub");
    }

    // a slide: the pitch moves over (no new envelope), a jump without it
    {
        Params q = p;
        q.cutoff = 2500.0f;
        q.envMod = 0.0f;
        q.reso = 0.0f;
        q.ampDecay = Params::kAmpDecayHold;
        Voice v;
        v.init();
        v.noteOn(q, 45.0f, 0.7f, false);
        std::vector<float> x;
        auto run = [&](int frames)
        {
            for (int s = 0; s < frames; s += 32)
            {
                float L[32] = {}, R[32] = {};
                v.render(q, 0.0f, 120.0f, L, R, 32);
                for (int i = 0; i < 32; i++)
                    x.push_back(L[i] + R[i]);
            }
        };
        run(22050);
        const float lvlBefore = rms(x, 18000, 22050);
        v.noteOn(q, 57.0f, 0.7f, true); // an octave up, sliding
        run(1024);
        run(22050);
        const float fEnd = pitchOf(x, (int)x.size() - 9000, (int)x.size(), 220.0f);
        // during the slide's first ms the pitch is still near the start
        const float fMid = pitchOf(x, 22050, 22050 + 900, 150.0f);
        printf("slide: ends %.1f Hz, early %.1f Hz, level %.3f -> %.3f\n", fEnd, fMid, lvlBefore, rms(x, 22050, 22050 + 2000));
        CHECK(std::fabs(fEnd - 220.0f) < 3.0f, "%.2f", fEnd);
        CHECK(fMid < 200.0f, "slide too fast: %.1f", fMid);
        // no new amp envelope: the level does not jump up
        CHECK(rms(x, 22050, 22050 + 2000) < lvlBefore * 1.6f, "slide retriggered");
    }

    // accent: louder and brighter than a normal note
    {
        auto n = holdNote(p, 36, 0.69f, 0.2f, 0.3f);
        auto a = holdNote(p, 36, 1.0f, 0.2f, 0.3f);
        const float rn = rms(n, 0, 6000), ra = rms(a, 0, 6000);
        const float bn = brightness(n, 200, 4000), ba = brightness(a, 200, 4000);
        printf("accent: level %.3f -> %.3f, brightness %.4f -> %.4f\n", rn, ra, bn, ba);
        CHECK(ra > rn * 1.4f, "accent not louder");
        CHECK(ba > bn * 1.1f, "accent not brighter");
    }

    // env mod and decay: the filter opens on the note and closes over the decay
    {
        Params q = p;
        q.envMod = 1.0f;
        q.decay = 0.5f;
        q.ampDecay = Params::kAmpDecayHold;
        auto x = holdNote(q, 36, 0.69f, 1.0f, 1.0f);
        const float early = brightness(x, 300, 3000), late = brightness(x, 30000, 40000);
        printf("env sweep: brightness %.4f early, %.4f late\n", early, late);
        CHECK(early > late * 2.0f, "the filter does not sweep");
    }

    // every filter type, every drive type, at full resonance: finite, bounded, no stuck voice
    for (int ft = 0; ft < kFilterTypeCount; ft++)
        for (int dt = -1; dt < kDriveTypeCount; dt++)
        {
            Params q = p;
            q.filterType = (uint8_t)ft;
            q.reso = 1.0f;
            q.envMod = 1.0f;
            q.accent = 1.0f;
            q.sub = 0.5f;
            q.wave = 0.5f;
            if (dt >= 0)
            {
                q.driveType = (uint8_t)dt;
                q.drive = 1.0f;
            }
            auto x = play(q, kAcid, 16, 2);
            const float pk = peak(x), r = rms(x, 0, (int)x.size());
            printf("filter %d drive %d: peak %.2f rms %.3f\n", ft, dt, pk, r);
            CHECK(finite(x), "not finite");
            CHECK(pk <= 1.0f, "too loud %.2f", pk);
            CHECK(r > 0.03f, "too quiet %.3f", r);
        }

    // the drive keeps the level roughly where it was
    {
        Params q = p;
        auto clean = play(q, kAcid, 16, 1);
        for (int dt = 0; dt < kDriveTypeCount; dt++)
        {
            q.driveType = (uint8_t)dt;
            q.drive = 0.6f;
            auto d = play(q, kAcid, 16, 1);
            const float ratio = rms(d, 0, (int)d.size()) / rms(clean, 0, (int)clean.size());
            printf("drive %d at 60%%: level x%.2f, brightness %.4f (clean %.4f)\n", dt, ratio,
                   brightness(d, 0, (int)d.size()), brightness(clean, 0, (int)clean.size()));
            CHECK(ratio > 0.5f && ratio < 2.0f, "drive level x%.2f", ratio);
        }
    }

    // a released note ends (the voice goes idle), a held one with Hold keeps sounding
    {
        Voice v;
        v.init();
        v.noteOn(p, 36.0f, 0.69f, false);
        float L[32], R[32];
        for (int s = 0; s < 4410; s += 32)
            v.render(p, 0, 120, L, R, 32);
        v.noteOff();
        for (int s = 0; s < 44100; s += 32)
            v.render(p, 0, 120, L, R, 32);
        CHECK(!v.active(), "voice did not end");
        Params q = p;
        q.ampDecay = Params::kAmpDecayHold;
        auto x = holdNote(q, 36, 0.69f, 3.0f, 3.0f);
        CHECK(rms(x, 120000, 130000) > 0.02f, "held note faded: %.4f", rms(x, 120000, 130000));
    }

    // the LFO with Hold on the cutoff: within a note the brightness stays put
    {
        Params q = p;
        q.envMod = 0.0f;
        q.ampDecay = Params::kAmpDecayHold;
        q.lfo.shape = morph::kLfoSawUp;
        q.lfo.rateHz = 3.0f;
        q.lfo.trig = morph::kLfoTrigHold;
        q.lfoDest = kLfoCutoff;
        q.lfoAmount = 0.8f;
        auto x = holdNote(q, 36, 0.69f, 1.0f, 1.0f);
        const float a = brightness(x, 4000, 9000), b = brightness(x, 30000, 35000);
        printf("LFO hold: brightness %.4f / %.4f\n", a, b);
        CHECK(std::fabs(a - b) < 0.25f * a, "held LFO moved the cutoff");
    }

    if (dir)
    {
        char path[512];
        auto save = [&](const char* name, const std::vector<float>& x)
        {
            snprintf(path, sizeof(path), "%s/%s.wav", dir, name);
            writeWav(path, x);
        };
        Params q = p;
        save("howler_acid_classic", play(q, kAcid, 16, 4));
        q.reso = 0.95f;
        q.envMod = 0.85f;
        q.cutoff = 350.0f;
        q.decay = 0.25f;
        save("howler_acid_squelch", play(q, kAcid, 16, 4));
        q.driveType = kDriveDistortion;
        q.drive = 0.7f;
        q.tone = 0.6f;
        save("howler_acid_aggressive", play(q, kAcid, 16, 4));
        q.driveType = kDriveFuzz;
        q.drive = 0.6f;
        q.wave = 1.0f;
        save("howler_acid_fuzz_square", play(q, kAcid, 16, 4));
        // a mellow bass: Ladder 12, little env, held notes with a release, square + sub
        Params m;
        m.filterType = kFilterLadder12;
        m.cutoff = 600.0f;
        m.reso = 0.15f;
        m.envMod = 0.15f;
        m.decay = 0.6f;
        m.wave = 0.6f;
        m.sub = 0.5f;
        m.ampDecay = Params::kAmpDecayHold;
        m.release = 0.12f;
        m.attack = 0.004f;
        static const Step kBass[16] = {
            { 33, false, false }, { 0, false, false }, { 33, false, false }, { 0, false, false },
            { 36, false, false }, { 0, false, false }, { 0, false, false },  { 31, false, false },
            { 33, false, false }, { 0, false, false }, { 40, false, true },  { 38, false, false },
            { 36, false, false }, { 0, false, false }, { 31, false, false }, { 0, false, false },
        };
        save("howler_mellow_bass", play(m, kBass, 16, 4, 92.0f));
        printf("previews in %s\n", dir);
    }

    printf(failures ? "HOWLER TESTS: %d FAILED\n" : "ALL HOWLER TESTS PASSED\n", failures);
    return failures != 0;
}
