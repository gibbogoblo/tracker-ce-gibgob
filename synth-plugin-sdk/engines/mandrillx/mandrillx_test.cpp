// MANDRILL X DSP tests (on the computer):
//   g++ -O2 -std=c++20 -I.. mandrillx_test.cpp -o t && ./t [preview-dir]
// With a directory: also writes WAV previews (zaps, snarling pipes, shredded metal...).
#include "mandrillx/mandrillx_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace mandx;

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

    // every filter, every drive, bitmash and shred on and off: finite, bounded, audible, it ends
    for (int f = 0; f < kFilterModeCount; f++)
        for (int d = -1; d < kDriveTypeCount; d++)
        {
            Params q = p;
            q.filterMode = (uint8_t)f;
            q.cutoff = f == kFilterHigh ? 300.0f : 5000.0f;
            q.reso = 0.95f;
            q.scream = 1.0f;
            if (d >= 0)
            {
                q.driveType = (uint8_t)d;
                q.drive = 1.0f;
            }
            else
                q.drive = 0.0f;
            q.bitmash = d == 1 ? 0.8f : 0.0f;
            q.shred = d == 2 ? 0.9f : 0.0f;
            q.rattle = 1.0f;
            q.pipeDecay = 3.0f;
            bool ended = false;
            auto x = hit(q, 40, 1.0f, 0.3f, 4.0f, 3, &ended);
            const float pk = peakOf(x), r = rms(x, 0, 22050);
            printf("filter %d drive %d: peak %.2f rms %.3f %s\n", f, d, pk, r, ended ? "ends" : "STILL ON");
            CHECK(finite(x), "not finite");
            CHECK(pk <= 1.0f, "peak %.2f", pk);
            CHECK(r > 0.01f, "silent %.4f", r);
            CHECK(ended, "never ends");
        }

    // the pipe rings at the note (no stiffness); stiffness pulls its overtones sharp
    {
        Params q = p;
        q.pipe = 1.0f;
        q.stiffness = 0.0f;
        q.rattle = 0.0f;
        q.drive = 0.0f;
        q.scream = 0.0f;
        q.cutoff = 18000.0f;
        q.filterEnv = 0.0f;
        q.damp = 0.0f;
        q.pipeDecay = 2.0f;
        q.pitchSnap = 0.0f;
        auto x = hit(q, 57, 0.8f, 2.0f, 1.0f);
        const float f1 = strongest(x, 8000, 30000, 190, 250), h2 = strongest(x, 8000, 30000, 400, 480);
        printf("pipe: %.0f Hz, 2nd %.0f Hz (expect 220, 440)\n", f1, h2);
        CHECK(std::fabs(f1 - 220.0f) < 6.0f, "%.1f", f1);
        CHECK(std::fabs(h2 - 440.0f) < 10.0f, "%.1f", h2);
        q.stiffness = 1.0f;
        x = hit(q, 57, 0.8f, 2.0f, 1.0f);
        const float g1 = strongest(x, 8000, 30000, 190, 250), g2 = strongest(x, 8000, 30000, 400, 560);
        printf("stiff pipe: %.0f Hz, 2nd %.0f Hz (sharp of %.0f)\n", g1, g2, 2 * g1);
        CHECK(std::fabs(g1 - 220.0f) < 12.0f, "%.1f", g1);
        CHECK(g2 > 2.0f * g1 + 8.0f, "stiffness does not stretch: %.1f", g2);
    }

    // the sweep: bright at the strike, darker after
    {
        Params q = p;
        q.pipe = 0.0f;
        q.drive = 0.0f;
        q.scream = 0.0f;
        q.filterEnv = 0.0f;
        q.cutoff = 18000.0f;
        q.sweep = 3.0f;
        q.snap = 0.1f;
        auto x = hit(q, 45, 0.8f, 1.0f, 0.6f);
        const float early = brightness(x, 100, 1500), late = brightness(x, 15000, 20000);
        printf("sweep: brightness %.3f at the strike, %.3f later\n", early, late);
        CHECK(early > 1.5f * late, "no sweep");
    }

    // the pipe's decay: longer rings longer
    {
        Params q = p;
        q.pipe = 1.0f;
        q.pipeDecay = 0.2f;
        auto a = hit(q, 45, 0.9f, 3.0f, 2.0f);
        q.pipeDecay = 2.0f;
        auto b = hit(q, 45, 0.9f, 3.0f, 2.0f);
        printf("pipe decay 0.2 / 2 s: at 0.7 s %.4f / %.4f\n", rms(a, 30870, 35280), rms(b, 30870, 35280));
        CHECK(rms(b, 30870, 35280) > 5.0f * rms(a, 30870, 35280), "decay does nothing");
    }

    // the step sequence on the pitch: the pitch jumps between steps
    {
        Params q = p;
        q.pipe = 0.0f;
        q.drive = 0.0f;
        q.scream = 0.0f;
        q.sweep = 0.0f;
        q.pitchSnap = 0.0f;
        q.stepDest = kModPitch;
        q.stepAmount = 1.0f;
        q.stepRate = 9; // 1/16 at 120 BPM: 125 ms
        auto x = hit(q, 57, 0.8f, 1.0f, 1.0f);
        const float a = strongest(x, 1000, 5000, 80, 900), b = strongest(x, 6600, 10600, 80, 900);
        printf("steps: %.0f Hz then %.0f Hz\n", a, b);
        CHECK(std::fabs(a - b) > 5.0f, "steps do nothing");
    }

    // follow on the cutoff, shred, bitmash: finite and bounded
    {
        Params q = p;
        q.followDest = kModCutoff;
        q.followAmount = -1.0f;
        q.shred = 1.0f;
        q.bitmash = 1.0f;
        q.drive = 1.0f;
        q.driveType = kDriveRectify;
        auto x = hit(q, 36, 1.0f, 1.0f, 1.5f);
        CHECK(finite(x) && peakOf(x) <= 1.0f, "broke");
    }

    {
        bool ended = false;
        hit(p, 48, 0.9f, 0.1f, 3.0f, 3, &ended);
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
        static const int kJungle[16] = { 40, 0, 0, 47, 0, 40, 52, 0, 0, 40, 0, 55, 40, 0, 64, 0 };
        static const float kVel[16] = { 1, 0, 0, .7f, 0, .8f, 1, 0, 0, .6f, 0, .9f, 1, 0, .8f, 0 };
        {
            Kit k;
            std::vector<float> L, R;
            k.pattern(p, kJungle, kVel, 16, 170, 4, L, R);
            save("mandrillx_default", L, R);
        }
        // a sync zap with a screaming band pass
        {
            Params q = p;
            q.pipe = 0.25f;
            q.sweep = 4.0f;
            q.snap = 0.08f;
            q.sync = 1.5f;
            q.shape = 0.8f;
            q.filterMode = kFilterBand;
            q.cutoff = 1500.0f;
            q.reso = 0.8f;
            q.scream = 0.8f;
            q.filterEnv = 0.6f;
            q.drive = 0.5f;
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, kJungle, kVel, 16, 172, 4, L, R);
            save("mandrillx_scream_zap", L, R);
        }
        // a snarling rattle pipe: metal snare / trash hit
        {
            Params q = p;
            q.pipe = 0.9f;
            q.rattle = 0.9f;
            q.stiffness = 0.8f;
            q.pipeRatio = 2.0f;
            q.noise = 0.8f;
            q.pipeDecay = 0.4f;
            q.drive = 0.6f;
            q.driveType = kDriveFold;
            static const int n[16] = { 0, 0, 0, 0, 50, 0, 0, 0, 0, 0, 0, 0, 50, 0, 0, 50 };
            static const float v[16] = { 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, .6f };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 174, 4, L, R);
            save("mandrillx_rattle_snare", L, R);
        }
        // a spring boing: very stiff pipe, long decay, low notes
        {
            Params q = p;
            q.pipe = 1.0f;
            q.stiffness = 1.0f;
            q.rattle = 0.1f;
            q.pipeDecay = 2.5f;
            q.damp = 0.1f;
            q.drive = 0.2f;
            q.strike = 0.005f;
            static const int n[16] = { 33, 0, 0, 0, 0, 0, 0, 0, 40, 0, 0, 0, 0, 0, 0, 0 };
            static const float v[16] = { 1, 0, 0, 0, 0, 0, 0, 0, .8f, 0, 0, 0, 0, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 120, 3, L, R, 0.9f);
            save("mandrillx_spring_boing", L, R);
        }
        // shredded bitmash: steps on the sync, shred and bitmash, rectified
        {
            Params q = p;
            q.stepDest = kModSync;
            q.stepAmount = 0.8f;
            q.stepRate = 11;
            q.shred = 0.6f;
            q.shredSize = 0.015f;
            q.bitmash = 0.5f;
            q.driveType = kDriveRectify;
            q.drive = 0.5f;
            q.ampDecay = Params::kAmpDecayHold;
            static const int n[16] = { 36, 0, 0, 0, 0, 0, 0, 0, 43, 0, 0, 0, 39, 0, 0, 0 };
            static const float v[16] = { 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 170, 4, L, R, 0.95f);
            save("mandrillx_shred_mash", L, R);
        }
        // a neuro-ish growl: low, xmod, follow on the cutoff, steps on the shape, scream low pass
        {
            Params q = p;
            q.pipe = 0.3f;
            q.xmod = 0.8f;
            q.sync = 1.02f;
            q.sweep = 0.5f;
            q.shape = 0.6f;
            q.filterMode = kFilterLow;
            q.cutoff = 700.0f;
            q.reso = 0.7f;
            q.scream = 0.9f;
            q.followDest = kModCutoff;
            q.followAmount = 0.6f;
            q.stepDest = kModShape;
            q.stepAmount = 0.7f;
            q.stepRate = 9;
            q.drive = 0.4f;
            q.ampDecay = Params::kAmpDecayHold;
            static const int n[16] = { 31, 0, 0, 0, 0, 0, 31, 0, 0, 0, 34, 0, 0, 0, 0, 0 };
            static const float v[16] = { 1, 0, 0, 0, 0, 0, .9f, 0, 0, 0, 1, 0, 0, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, v, 16, 174, 4, L, R, 0.9f);
            save("mandrillx_neuro_growl", L, R);
        }
        printf("previews in %s\n", dir);
    }

    printf(failures ? "MANDRILL X TESTS: %d FAILED\n" : "ALL MANDRILL X TESTS PASSED\n", failures);
    return failures != 0;
}
