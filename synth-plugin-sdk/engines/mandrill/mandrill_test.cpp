// MANDRILL DSP tests (on the computer):
//   g++ -O2 -std=c++20 -I.. mandrill_test.cpp -o t && ./t [preview-dir]
// With a directory: also writes WAV previews (metal hits, the SOPHIE "pew", bounces, chaos...).
#include "mandrill/mandrill_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace mand;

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

static std::vector<float> hit(const Params& p, int nn, float vel, float holdSec, float totalSec, uint32_t seed = 3,
                              bool* ended = nullptr)
{
    Voice v;
    v.init(seed);
    v.noteOn(p, (float)nn, vel);
    std::vector<float> out;
    const int total = (int)(totalSec * 44100), hold = (int)(holdSec * 44100);
    for (int s = 0; s < total; s += 32)
    {
        if (s >= hold && s - 32 < hold)
            v.noteOff();
        float L[32] = {}, R[32] = {};
        const int n = std::min(32, total - s);
        v.render(p, 0.0f, 170.0f, L, R, n);
        for (int i = 0; i < n; i++)
            out.push_back(0.5f * (L[i] + R[i]));
    }
    if (ended)
        *ended = !v.active();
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
static float peakOf(const std::vector<float>& x)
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
    return (float)(std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / (to - from));
}
// the strongest frequency between lo and hi (1 Hz steps, Goertzel)
static float strongest(const std::vector<float>& x, int from, int to, float lo, float hi)
{
    float best = 0, bestF = 0;
    for (float f = lo; f <= hi; f += 1.0f)
    {
        const float l = toneLevel(x, from, to, f);
        if (l > best)
        {
            best = l;
            bestF = f;
        }
    }
    return bestF;
}

static void writeWav(const char* path, const std::vector<float>& L, const std::vector<float>& R)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    const uint32_t n = (uint32_t)L.size(), bytes = n * 4;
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
        const int16_t a = (int16_t)std::lround(std::clamp(L[i], -1.0f, 1.0f) * 32000.0f);
        const int16_t b = (int16_t)std::lround(std::clamp(R[i], -1.0f, 1.0f) * 32000.0f);
        fwrite(&a, 2, 1, f);
        fwrite(&b, 2, 1, f);
    }
    fclose(f);
}

// a little 4-voice instrument with a 16-step pattern (note 0: rest), for the previews
struct Kit
{
    Voice v[4];
    int next = 0;
    Kit()
    {
        for (int k = 0; k < 4; k++)
            v[k].init(11 + 7 * k);
    }
    void pattern(const Params& p, const int* notes, const float* vels, int steps, float bpm, int loops,
                 std::vector<float>& L, std::vector<float>& R, float gateFrac = 0.4f)
    {
        const int stepLen = (int)(44100.0f * 15.0f / bpm);
        for (int l = 0; l < loops; l++)
            for (int s = 0; s < steps; s++)
            {
                int cur = -1;
                if (notes[s] > 0)
                {
                    cur = next;
                    v[cur].noteOn(p, (float)notes[s], vels[s]);
                    next = (next + 1) & 3;
                }
                for (int at = 0; at < stepLen; at += 32)
                {
                    if (cur >= 0 && at >= (int)(stepLen * gateFrac) && at - 32 < (int)(stepLen * gateFrac))
                        v[cur].noteOff();
                    float a[32] = {}, b[32] = {};
                    const int n = std::min(32, stepLen - at);
                    for (auto& vo : v)
                        vo.render(p, 0.0f, bpm, a, b, n);
                    for (int i = 0; i < n; i++)
                    {
                        L.push_back(a[i]);
                        R.push_back(b[i]);
                    }
                }
            }
    }
};

int main(int argc, char** argv)
{
    const char* dir = argc > 1 ? argv[1] : nullptr;
    Params p;

    // every material, every filter, the mangle on and off: finite, bounded, audible, it ends
    for (int m = 0; m < kMaterialCount; m++)
        for (int f = 0; f < kFilterModeCount; f++)
        {
            Params q = p;
            q.material = (float)m;
            q.filterMode = (uint8_t)f;
            q.reso = 0.9f;
            q.cutoff = f == kFilterHigh ? 300.0f : 4000.0f; // (a high pass above a low note: quiet)
            q.fold = f == 1 ? 0.8f : 0.0f;
            q.crush = f == 2 ? 0.7f : 0.0f;
            q.ring = f == 3 ? 0.8f : 0.0f;
            q.decay = 3.0f;
            bool ended = false;
            auto x = hit(q, 48, 1.0f, 0.3f, 4.0f, 3, &ended);
            const float pk = peakOf(x), r = rms(x, 0, 22050);
            printf("material %d filter %d: peak %.2f rms %.3f %s\n", m, f, pk, r, ended ? "ends" : "STILL ON");
            CHECK(finite(x), "not finite");
            CHECK(pk <= 1.0f, "peak %.2f", pk);
            CHECK(r > 0.01f, "silent %.4f", r);
            CHECK(ended, "never ends");
        }

    // the body rings at the material's overtones: a bar's first two at 1 and 2.756 of the note
    {
        Params q = p;
        q.body = 1.0f;
        q.drop = 0.0f;
        q.decay = 2.0f;
        q.damp = 0.0f;
        q.tone = 1.0f;
        q.ampDecay = Params::kAmpDecayHold;
        auto x = hit(q, 57, 0.8f, 2.0f, 1.0f); // 220 Hz
        const float f1 = strongest(x, 11025, 33075, 200, 240);
        const float f2 = strongest(x, 11025, 33075, 560, 650);
        printf("bar overtones: %.0f Hz, %.0f Hz (expect 220, 606)\n", f1, f2);
        CHECK(std::fabs(f1 - 220.0f) < 3.0f, "%.1f", f1);
        CHECK(std::fabs(f2 - 606.3f) < 5.0f, "%.1f", f2);
        // stretch pulls the second overtone up, the first stays
        q.stretch = 1.0f;
        x = hit(q, 57, 0.8f, 2.0f, 1.0f);
        const float g1 = strongest(x, 11025, 33075, 200, 240);
        const float g2 = strongest(x, 11025, 33075, 650, 1300);
        printf("stretched: %.0f Hz, %.0f Hz\n", g1, g2);
        CHECK(std::fabs(g1 - 220.0f) < 3.0f, "%.1f", g1);
        CHECK(g2 > 700.0f, "%.1f", g2);
    }

    // a longer decay rings longer, at about the same strike level
    {
        Params q = p;
        q.body = 1.0f; // (the bare FM sustains with the amp)
        q.decay = 0.3f;
        auto a = hit(q, 48, 0.9f, 3.0f, 3.0f);
        q.decay = 2.5f;
        auto b = hit(q, 48, 0.9f, 3.0f, 3.0f);
        printf("decay 0.3 / 2.5 s: early %.3f / %.3f, at 1 s %.4f / %.4f\n", rms(a, 0, 4410), rms(b, 0, 4410),
               rms(a, 44100, 48510), rms(b, 44100, 48510));
        CHECK(rms(b, 44100, 48510) > 5.0f * rms(a, 44100, 48510), "decay does nothing");
        CHECK(rms(b, 0, 4410) < 4.0f * rms(a, 0, 4410) && rms(a, 0, 4410) < 4.0f * rms(b, 0, 4410), "strike level depends on decay");
    }

    // the drop: the pitch starts high and falls to the note
    {
        Params q = p;
        q.body = 0.0f; // the bare FM shows the pitch
        q.fmAmount = 0.0f;
        q.drop = 24.0f;
        q.dropTime = 0.2f;
        q.ampDecay = Params::kAmpDecayHold;
        auto x = hit(q, 57, 0.8f, 1.0f, 1.0f);
        const float early = strongest(x, 200, 1200, 300, 1000), late = strongest(x, 30000, 40000, 150, 400);
        printf("drop: early %.0f Hz, late %.0f Hz\n", early, late);
        CHECK(early > 400.0f, "%.0f", early);
        CHECK(std::fabs(late - 220.0f) < 4.0f, "%.0f", late);
    }

    // bounces: several strikes, each sooner and softer
    {
        Params q = p;
        q.bounce = 0.6f;
        q.bounceTime = 0.15f;
        q.decay = 0.15f;
        q.ampDecay = Params::kAmpDecayHold;
        auto x = hit(q, 60, 0.9f, 2.0f, 1.5f);
        int onsets = 0;
        float prev = 0;
        for (int w = 0; w + 441 < (int)x.size(); w += 441)
        {
            const float r = rms(x, w, w + 441);
            if (r > prev * 1.8f && r > 0.01f)
                onsets++;
            prev = r;
        }
        printf("bounce: %d strikes\n", onsets);
        CHECK(onsets >= 3, "%d", onsets);
    }

    // mutate: two hits of the same note differ; without it they match
    {
        Params q = p;
        auto a = hit(q, 48, 0.9f, 0.5f, 0.5f, 3), b = hit(q, 48, 0.9f, 0.5f, 0.5f, 9);
        double d0 = 0;
        for (size_t i = 0; i < a.size(); i++)
            d0 += std::fabs(a[i] - b[i]);
        q.mutate = 0.8f;
        auto c = hit(q, 48, 0.9f, 0.5f, 0.5f, 3), d = hit(q, 48, 0.9f, 0.5f, 0.5f, 9);
        double d1 = 0;
        for (size_t i = 0; i < c.size(); i++)
            d1 += std::fabs(c[i] - d[i]);
        printf("mutate: difference %.2f without, %.2f with\n", d0, d1);
        CHECK(d1 > 10.0 * (d0 + 0.01), "mutate does nothing");
    }

    // chaos on the pitch: the sound wanders, still finite and bounded at audio rate
    {
        Params q = p;
        q.chaosDest = kModPitch;
        q.chaosAmount = 0.5f;
        q.chaosRate = 2000.0f;
        q.ampDecay = Params::kAmpDecayHold;
        auto x = hit(q, 48, 0.9f, 1.0f, 1.0f);
        CHECK(finite(x) && peakOf(x) <= 1.0f, "chaos broke it");
    }

    // a released note goes quiet and the voice ends
    {
        bool ended = false;
        hit(p, 48, 0.9f, 0.1f, 3.5f, 3, &ended);
        CHECK(ended, "the voice did not end");
    }

    if (dir)
    {
        char path[512];
        auto save = [&](const char* name, std::vector<float>& L, std::vector<float>& R)
        {
            snprintf(path, sizeof(path), "%s/%s.wav", dir, name);
            writeWav(path, L, R);
        };
        static const int kJungle[16] = { 48, 0, 0, 55, 0, 48, 60, 0, 0, 48, 0, 63, 48, 0, 72, 0 };
        static const float kVel[16] = { 1, 0, 0, .7f, 0, .8f, 1, 0, 0, .6f, 0, .9f, 1, 0, .8f, 0 };
        // 1: the default: a clang with a rubbery drop
        {
            Kit k;
            std::vector<float> L, R;
            k.pattern(p, kJungle, kVel, 16, 170, 4, L, R);
            save("mandrill_default", L, R);
        }
        // 2: SOPHIE-style plastic: bell into a long drop, short decay, fold
        {
            Params q = p;
            q.material = 2.3f;
            q.drop = 30.0f;
            q.dropTime = 0.12f;
            q.decay = 0.25f;
            q.fold = 0.45f;
            q.fmAmount = 0.35f;
            q.click = 0.6f;
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, kJungle, kVel, 16, 140, 4, L, R);
            save("mandrill_plastic_pew", L, R);
        }
        // 3: bouncing metal, gong, mutate
        {
            Params q = p;
            q.material = 3.0f;
            q.bounce = 0.7f;
            q.bounceTime = 0.11f;
            q.mutate = 0.5f;
            q.decay = 1.2f;
            static const int n[16] = { 50, 0, 0, 0, 0, 0, 0, 0, 57, 0, 0, 0, 0, 0, 0, 0 };
            static const float v[16] = { 1, 0, 0, 0, 0, 0, 0, 0, .8f, 0, 0, 0, 0, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 120, 3, L, R, 0.9f);
            save("mandrill_bouncing_gong", L, R);
        }
        // 4: alien chaos: chaos on the ratio, crush, band pass
        {
            Params q = p;
            q.material = 4.0f;
            q.chaosDest = kModRatio;
            q.chaosAmount = 0.6f;
            q.chaosRate = 40.0f;
            q.crush = 0.45f;
            q.filterMode = kFilterBand;
            q.cutoff = 1800.0f;
            q.reso = 0.6f;
            q.spin = 0.7f;
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, kJungle, kVel, 16, 170, 4, L, R);
            save("mandrill_alien_chaos", L, R);
        }
        // 5: a long FM bell with spin and the LFO on the stretch (held)
        {
            Params q = p;
            q.material = 2.0f;
            q.ratio = 3.5f;
            q.fmAmount = 0.4f;
            q.fmDecay = 0.8f;
            q.drop = 0.0f;
            q.decay = 4.0f;
            q.spin = 0.6f;
            q.body = 0.5f;
            q.lfo.rateHz = 0.5f;
            q.lfoDest = kModStretch;
            q.lfoAmount = 0.4f;
            static const int n[16] = { 60, 0, 0, 0, 0, 0, 0, 0, 67, 0, 0, 0, 0, 0, 0, 0 };
            static const float v[16] = { .9f, 0, 0, 0, 0, 0, 0, 0, .7f, 0, 0, 0, 0, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 90, 2, L, R, 0.9f);
            save("mandrill_spinning_bell", L, R);
        }
        // 6: a ring-modded, folded reese-ish metal stab (low notes)
        {
            Params q = p;
            q.material = 0.5f;
            q.ratio = 1.01f;
            q.fmAmount = 0.8f;
            q.fmDecay = 0.3f;
            q.feedback = 0.7f;
            q.ring = 0.5f;
            q.ringRatio = 0.5f;
            q.fold = 0.3f;
            q.filterMode = kFilterLow;
            q.cutoff = 900.0f;
            q.reso = 0.5f;
            q.drop = 5.0f;
            q.body = 0.4f;
            static const int n[16] = { 36, 0, 0, 36, 0, 0, 39, 0, 0, 0, 34, 0, 36, 0, 0, 0 };
            static const float v[16] = { 1, 0, 0, .8f, 0, 0, .9f, 0, 0, 0, .9f, 0, 1, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 172, 4, L, R, 0.6f);
            save("mandrill_folded_stab", L, R);
        }
        printf("previews in %s\n", dir);
    }

    printf(failures ? "MANDRILL TESTS: %d FAILED\n" : "ALL MANDRILL TESTS PASSED\n", failures);
    return failures != 0;
}
