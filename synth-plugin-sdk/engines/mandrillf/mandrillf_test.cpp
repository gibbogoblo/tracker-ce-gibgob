// MANDRILL F DSP tests (host):
//   g++ -O2 -std=c++20 -Wall -include algorithm -I.. mandrillf_test.cpp -o t && ./t
#include "mandrillf/mandrillf_dsp.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace manf;

static int fails = 0;
#define CHECK(c)                                                                                   \
    do                                                                                             \
    {                                                                                              \
        if (!(c))                                                                                  \
        {                                                                                          \
            printf("FAIL line %d: %s\n", __LINE__, #c);                                            \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static std::vector<float> play(const Params& p, float note, float seconds, float vel = 0.8f, float hold = -1.0f)
{
    Voice v;
    v.init(3);
    v.noteOn(p, note, vel);
    const int n = (int)(seconds * 44100.0f);
    std::vector<float> L(n, 0.0f), R(n, 0.0f);
    const int off = hold < 0 ? n : (int)(hold * 44100.0f);
    for (int s = 0; s < n; s += 64)
    {
        if (s >= off && s < off + 64)
            v.noteOff(p);
        v.render(p, 0.0f, 120.0f, &L[s], &R[s], std::min(64, n - s));
    }
    for (int i = 0; i < n; ++i)
        L[i] += R[i];
    return L;
}

// energy at f (Hann window) over [from, from + len)
static double goertzel(const std::vector<float>& x, int from, int len, double f)
{
    const double w = 2.0 * M_PI * f / 44100.0, c = 2.0 * cos(w);
    double s1 = 0, s2 = 0;
    for (int i = 0; i < len; ++i)
    {
        const double h = 0.5 - 0.5 * cos(2.0 * M_PI * i / (len - 1));
        const double s0 = x[from + i] * h + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}

static double db(double a, double b)
{
    return 10.0 * log10((a + 1e-30) / (b + 1e-30));
}

static Params clean()
{
    Params p;
    p.filterMode = kFilterOff;
    p.chorus = 0.0f;
    p.reverbType = morph::kReverbOff;
    p.velIndex = 0.0f;
    p.attack = 0.001f;
    p.sustain = 1.0f;
    return p;
}

int main()
{
    // 1. no modulation: a pure tone (A3, 220 Hz), nothing at 660
    {
        Params p = clean();
        p.op[1].level = 0.0f;
        auto x = play(p, 57, 0.5f);
        const double f0 = goertzel(x, 8000, 8192, 220.0), f3 = goertzel(x, 8000, 8192, 660.0);
        printf("pure: 660 Hz %.1f dB under 220 Hz\n", db(f0, f3));
        CHECK(db(f0, f3) > 60.0);
    }
    // 2. op 2 at x2 on op 1 (Stack): sidebands at 220 + 440 k (660 Hz rises with the Index)
    {
        Params p = clean();
        p.op[1] = OpParams{ 7, 0.8f, kDecayHold, kShapeSine };
        p.index = 0.2f;
        auto lo = play(p, 57, 0.5f);
        p.index = 0.8f;
        auto hi = play(p, 57, 0.5f);
        const double a = db(goertzel(lo, 8000, 8192, 660.0), goertzel(lo, 8000, 8192, 220.0));
        const double b = db(goertzel(hi, 8000, 8192, 660.0), goertzel(hi, 8000, 8192, 220.0));
        printf("sidebands: 660 Hz vs 220 Hz %.1f dB at Index 0.2, %.1f dB at 0.8\n", a, b);
        CHECK(b > a + 6.0 && a > -40.0);
        // nothing between the sidebands (440 Hz apart from 220: 440 is not one)
        CHECK(db(goertzel(hi, 8000, 8192, 220.0), goertzel(hi, 8000, 8192, 440.0)) > 40.0);
    }
    // 3. the depth is held back up the keyboard (no fold back)
    {
        Params p = clean();
        p.op[1] = OpParams{ 22, 1.0f, kDecayHold, kShapeSine }; // x8
        p.index = 1.0f;
        Voice v;
        v.init(1);
        float L[64] = {}, R[64] = {};
        v.noteOn(p, 36, 1.0f);
        v.render(p, 0, 120, L, R, 64);
        const float low = v.depthOf(1);
        v.noteOn(p, 96, 1.0f);
        v.render(p, 0, 120, L, R, 64);
        const float high = v.depthOf(1);
        printf("depth of op 2 (x8, full): C2 %.2f turns, C7 %.3f turns\n", low, high);
        CHECK(low > 1.5f && high < 0.2f);
    }
    // 4. every algorithm, shape and extreme: finite and bounded, at the bottom and the top
    {
        int bad = 0;
        float worst = 0.0f;
        for (int a = 0; a < kAlgCount; ++a)
            for (int sh = 0; sh < kShapeCount; ++sh)
                for (int note : { 24, 60, 108 })
                    for (int extreme = 0; extreme < 2; ++extreme)
                    {
                        Params p;
                        p.algorithm = (uint8_t)a;
                        for (int i = 0; i < kOps; ++i)
                            p.op[i] = OpParams{ (uint8_t)(i * 9 % kRatioCount), 1.0f, kDecayHold, (uint8_t)sh };
                        p.index = 1.0f;
                        p.feedback = extreme ? 1.0f : 0.3f;
                        p.fold = extreme ? 1.0f : 0.0f;
                        p.drive = extreme ? 1.0f : 0.0f;
                        p.crush = extreme ? 1.0f : 0.0f;
                        p.reso = extreme ? 1.0f : 0.2f;
                        p.punch = extreme ? 48.0f : 0.0f;
                        p.volume = 1.5f;
                        auto x = play(p, (float)note, 0.4f, 1.0f);
                        for (float s : x)
                        {
                            if (!std::isfinite(s))
                                bad++;
                            worst = std::max(worst, std::fabs(s));
                        }
                    }
        printf("bounds: %d non-finite, loudest %.3f (2 channels summed)\n", bad, worst);
        CHECK(bad == 0 && worst <= 2.0f);
    }
    // 5. the init sound is heard and ends after the release
    {
        Params p;
        Voice v;
        v.init(9);
        v.noteOn(p, 48, 0.8f);
        float L[64], R[64];
        double e = 0;
        for (int b = 0; b < 300; ++b)
        {
            std::fill(L, L + 64, 0.0f);
            std::fill(R, R + 64, 0.0f);
            v.render(p, 0, 120, L, R, 64);
            for (int i = 0; i < 64; ++i)
                e += L[i] * L[i];
        }
        v.noteOff(p);
        int b = 0;
        for (; b < 4000 && v.active(); ++b)
            v.render(p, 0, 120, L, R, 64);
        printf("init: rms %.3f, ends %.2f s after the key\n", sqrt(e / (300 * 64)), b * 64 / 44100.0);
        CHECK(e > 1.0 && !v.active());
    }
    // 6. the operators' decay: a pluck's brightness falls (660 Hz sideband early vs late)
    {
        Params p = clean();
        p.op[1] = OpParams{ 7, 0.9f, 0.08f, kShapeSine };
        p.index = 0.9f;
        auto x = play(p, 57, 1.0f);
        const double early = db(goertzel(x, 300, 2048, 660.0), goertzel(x, 300, 2048, 220.0));
        const double late = db(goertzel(x, 30000, 2048, 660.0), goertzel(x, 30000, 2048, 220.0));
        printf("op decay: 660 Hz vs 220 Hz %.1f dB early, %.1f dB late\n", early, late);
        CHECK(early > late + 20.0);
    }
    // 7. CPU: 8 voices, Stack with feedback, fold, drive, filter, crush
    {
        Params p;
        p.feedback = 0.5f;
        p.fold = 0.4f;
        p.drive = 0.4f;
        p.crush = 0.3f;
        for (int i = 0; i < kOps; ++i)
            p.op[i] = OpParams{ (uint8_t)(3 + i * 4), 0.7f, kDecayHold, kShapeSine };
        Voice v[8];
        for (int k = 0; k < 8; ++k)
        {
            v[k].init(k + 1);
            v[k].noteOn(p, 40.0f + k * 5, 0.8f);
        }
        float L[64], R[64];
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 4 * 44100 / 64; ++b)
            for (auto& x : v)
                x.render(p, 0, 120, L, R, 64);
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        printf("cpu: 8 voices x 4 operators, 4 s of audio in %.3f s (host)\n", t);
    }
    printf(fails ? "mandrillf_test: %d FAILED\n" : "mandrillf_test: all passed\n", fails);
    return fails ? 1 : 0;
}
