// MANDRILL W DSP tests (on the computer):
//   g++ -O2 -std=c++20 -I.. mandrillw_test.cpp -o t && ./t [preview-dir]
// With a directory: also writes WAV previews (sync sweeps, vowels, glass, swarms...).
#include "mandrillw/mandrillw_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

using namespace mandw;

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

// one note, both sides
static void hit2(const Params& p, int nn, float vel, float holdSec, float totalSec, std::vector<float>& L,
                 std::vector<float>& R, uint32_t seed = 3, bool* ended = nullptr, float bend = 0.0f)
{
    Voice v;
    v.init(seed);
    v.noteOn(p, (float)nn, vel);
    L.clear();
    R.clear();
    const int total = (int)(totalSec * 44100), hold = (int)(holdSec * 44100);
    for (int s = 0; s < total; s += 32)
    {
        if (s >= hold && s - 32 < hold)
            v.noteOff();
        float a[32] = {}, b[32] = {};
        const int n = std::min(32, total - s);
        v.render(p, bend, 120.0f, a, b, n);
        for (int i = 0; i < n; i++)
        {
            L.push_back(a[i]);
            R.push_back(b[i]);
        }
    }
    if (ended)
        *ended = !v.active();
}
static std::vector<float> hit(const Params& p, int nn, float vel, float holdSec, float totalSec, uint32_t seed = 3,
                              bool* ended = nullptr)
{
    std::vector<float> L, R;
    hit2(p, nn, vel, holdSec, totalSec, L, R, seed, ended);
    for (size_t i = 0; i < L.size(); i++)
        L[i] = 0.5f * (L[i] + R[i]);
    return L;
}

// power spectrum (dB) of 8192 samples from `from`, Blackman-Harris window (sidelobes under -90 dB)
static std::vector<double> spectrumDb(const std::vector<float>& x, int from)
{
    const int N = 8192;
    std::vector<double> re(N), im(N, 0.0);
    for (int i = 0; i < N; i++)
    {
        const double t = 2 * M_PI * i / N;
        re[i] = x[from + i] * (0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t));
    }
    for (int i = 1, j = 0; i < N; i++)
    {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(re[i], re[j]);
    }
    for (int size = 2; size <= N; size <<= 1)
        for (int i = 0; i < N; i += size)
            for (int j = 0; j < size / 2; j++)
            {
                const double a = -2 * M_PI * j / size, wr = std::cos(a), wi = std::sin(a);
                const int u = i + j, v = u + size / 2;
                const double tr = wr * re[v] - wi * im[v], ti = wr * im[v] + wi * re[v];
                re[v] = re[u] - tr;
                im[v] = im[u] - ti;
                re[u] += tr;
                im[u] += ti;
            }
    std::vector<double> db(N / 2);
    for (int k = 0; k < N / 2; k++)
        db[k] = 10 * std::log10(re[k] * re[k] + im[k] * im[k] + 1e-30);
    return db;
}

// the loudest component below `upTo` Hz that is not a harmonic of f0 (dB under the loudest harmonic):
// what folded back (a wavetable read without band limiting fails this at high notes)
static double aliasDb(const std::vector<float>& x, int from, double f0, double upTo = 14000.0)
{
    const auto db = spectrumDb(x, from);
    const double binHz = 44100.0 / 8192;
    double harm = -1e9, other = -1e9;
    for (int k = 2; k < (int)db.size() && k * binHz < 20000.0; k++)
    {
        const double f = k * binHz;
        const double nearest = std::round(f / f0) * f0;
        if (std::fabs(f - nearest) < 6 * binHz)
            harm = std::max(harm, db[k]);
        else if (f > 40.0 && f < upTo)
            other = std::max(other, db[k]);
    }
    return other - harm;
}

static double noteHz(int nn)
{
    return 440.0 * std::pow(2.0, (nn - 69) / 12.0);
}

// a plain, clean patch: one oscillator, open filter, nothing else
static Params clean()
{
    Params q;
    q.warp = 0.0f;
    q.scanEnv = 0.0f;
    q.swarm = 0.0f;
    q.bAmount = 0.0f;
    q.cutoff = 19000.0f;
    q.reso = 0.0f;
    q.grit = 0.0f;
    q.keytrack = 0.0f;
    q.filterEnv = 0.0f;
    q.drive = 0.0f;
    q.crush = 0.0f;
    q.driftAmount = 0.0f;
    q.attack = 0.001f;
    q.sustain = 1.0f;
    q.velocity = 0.0f;
    q.volume = 0.5f;
    q.reverbType = morph::kReverbOff;
    return q;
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
                 std::vector<float>& L, std::vector<float>& R, float gateFrac = 0.4f,
                 const int* chord = nullptr)
    {
        const int stepLen = (int)(44100.0f * 15.0f / bpm);
        for (int l = 0; l < loops; l++)
            for (int s = 0; s < steps; s++)
            {
                int cur[4] = { -1, -1, -1, -1 };
                if (notes[s] > 0)
                {
                    const int count = chord ? 4 : 1;
                    for (int c = 0; c < count; c++)
                    {
                        cur[c] = next;
                        v[next].noteOn(p, (float)(notes[s] + (chord ? chord[c] : 0)), vels[s]);
                        next = (next + 1) & 3;
                    }
                }
                for (int at = 0; at < stepLen; at += 32)
                {
                    const int off = (int)(stepLen * gateFrac);
                    if (at >= off && at - 32 < off)
                        for (int c = 0; c < 4; c++)
                            if (cur[c] >= 0)
                                v[cur[c]].noteOff();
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

// the delay / reverb on a preview (what voice 0 runs in the plugin)
static void space(const Params& p, std::vector<float>& L, std::vector<float>& R, float bpm)
{
    if (!p.wantsSpaceFx())
        return;
    static uint8_t rev[morph::Fx::kReverbBytes], del[morph::Fx::kDelayBytes];
    morph::Fx fx;
    fx.attachReverb(rev);
    fx.attachDelay(del);
    morph::Params fp;
    p.fillFx(fp);
    float mod[4] = {};
    for (size_t at = 0; at < L.size(); at += 32)
    {
        const int n = (int)std::min<size_t>(32, L.size() - at);
        fx.process(fp, bpm, mod, &L[at], &R[at], n);
    }
}

int main(int argc, char** argv)
{
    const char* dir = argc > 1 ? argv[1] : nullptr;
    CHECK(Tables::acquire(), "tables");
    CHECK(Tables::acquire(), "tables again (shared)");
    printf("tables: %d samples, %zu bytes\n", kTableSamples, kTableBytes);

    // ---- the tables: every level holds no harmonic above its own, ends where it starts, fits
    {
        double worst = 0;
        int16_t lo = 0, hi = 0;
        bool guards = true;
        for (int bank = 0; bank < kBanks; bank++)
            for (int frame = 0; frame < kFrames; frame++)
                for (int k = 0; k < kLevels; k++)
                {
                    const int16_t* t = Tables::level(bank, frame, k);
                    const int len = levelLen(k), H = kMaxHarmonics >> k;
                    guards = guards && t[len] == t[0] && t[len + 1] == t[1] && t[-1] == t[len - 1];
                    double total = 0, above = 0;
                    for (int i = 0; i < len; i++)
                    {
                        lo = std::min(lo, t[i]);
                        hi = std::max(hi, t[i]);
                    }
                    for (int h = 1; h < len / 2; h++)
                    {
                        double c = 0, s = 0;
                        for (int i = 0; i < len; i++)
                        {
                            c += t[i] * std::cos(2 * M_PI * h * i / len);
                            s += t[i] * std::sin(2 * M_PI * h * i / len);
                        }
                        const double e = c * c + s * s;
                        total += e;
                        if (h > H)
                            above += e;
                    }
                    if (total > 0)
                        worst = std::max(worst, above / total);
                }
        printf("tables: range %d..%d, worst energy above a level's top harmonic %.2e\n", lo, hi, worst);
        CHECK(guards, "guard samples");
        CHECK(worst < 1e-5, "a level not band limited");
        CHECK(hi > 25000 && lo < -25000, "frames not normalised");
    }

    // ---- pitch: the note is where it should be, in every bank
    for (int bank = 0; bank < kBanks; bank++)
    {
        Params q = clean();
        q.bank = (uint8_t)bank;
        q.position = 0.0f;
        auto x = hit(q, 57, 1.0f, 1.0f, 0.5f);
        const float f = strongest(x, 4000, 20000, 200, 240);
        printf("bank %d: strongest %.0f Hz near 220, peak %.2f\n", bank, f, peakOf(x));
        CHECK(std::fabs(f - 220.0f) < 3.0f, "pitch %.1f", f);
        CHECK(finite(x) && peakOf(x) <= 1.0f && rms(x, 4000, 20000) > 0.02f, "level");
    }

    // ---- band limiting: high notes, every bank and frame, every warp: nothing folds back
    {
        double worst = -200;
        const char* worstWhat = "";
        static char what[96];
        static const int notes[3] = { 84, 96, 103 };
        for (int bank = 0; bank < kBanks; bank++)
            for (int frame = 0; frame < kFrames; frame += 3)
                for (int nn : notes)
                {
                    Params q = clean();
                    q.bank = (uint8_t)bank;
                    q.position = frame / 7.0f;
                    auto x = hit(q, nn, 1.0f, 1.0f, 0.4f);
                    const double a = aliasDb(x, 4096, noteHz(nn));
                    if (a > worst)
                    {
                        worst = a;
                        snprintf(what, sizeof(what), "bank %d frame %d note %d", bank, frame, nn);
                        worstWhat = what;
                    }
                }
        printf("plain: worst alias %.1f dB (%s)\n", worst, worstWhat);
        CHECK(worst < -60.0, "aliasing %.1f dB", worst);
        // the warps, hard, on the brightest frames
        for (int mode = 0; mode < kWarpModeCount; mode++)
        {
            double w = -200;
            for (int nn : notes)
                for (float amt : { 0.5f, 1.0f })
                {
                    if (mode == kWarpSync && nn > 96)
                        continue; // (hard sync at the very top: see below)
                    Params q = clean();
                    q.bank = kBankClassic;
                    q.position = 2.0f / 7.0f; // saw
                    q.warpMode = (uint8_t)mode;
                    q.warp = amt;
                    auto x = hit(q, nn, 1.0f, 1.0f, 0.4f);
                    const double al = aliasDb(x, 4096, noteHz(nn));
                    printf("  warp %d note %d amount %.1f: %.1f dB\n", mode, nn, amt, al);
                    w = std::max(w, al);
                }
            printf("warp %d: worst alias %.1f dB\n", mode, w);
            CHECK(w < (mode == kWarpFeedback ? -30.0 : -55.0), "warp %d aliasing %.1f dB", mode, w);
        }
        // PM through B, at a whole ratio (so its sidebands are harmonics too)
        {
            double w = -200;
            // (PM makes sidebands no table can band limit: a moderate depth, up to the 6th octave)
            for (int nn : { 60, 72 })
            {
                Params q = clean();
                q.bank = kBankClassic;
                q.position = 0.0f;
                q.bMode = kBPm;
                q.bAmount = 0.5f;
                q.bPitch = 12.0f;
                q.bFine = 0.0f;
                q.bPosition = 0.3f;
                auto x = hit(q, nn, 1.0f, 1.0f, 0.4f);
                w = std::max(w, aliasDb(x, 4096, noteHz(nn)));
            }
            printf("PM: worst alias %.1f dB\n", w);
            CHECK(w < -35.0, "PM aliasing %.1f dB", w);
        }
        // a naive table read for comparison: what this saves
        {
            const double f0 = noteHz(96);
            std::vector<float> x(20000);
            double ph = 0;
            for (auto& v : x)
            {
                v = (float)(0.5 * (2 * ph - 1));
                ph += f0 / 44100;
                ph -= std::floor(ph);
            }
            printf("(a naive saw at note 96: alias %.1f dB)\n", aliasDb(x, 4096, f0));
        }
    }

    // ---- position: sine to saw gets brighter; the scan envelope moves it
    {
        Params q = clean();
        q.bank = kBankClassic;
        q.position = 0.0f;
        auto s = hit(q, 45, 1.0f, 1.0f, 0.4f);
        q.position = 2.0f / 7.0f;
        auto w = hit(q, 45, 1.0f, 1.0f, 0.4f);
        printf("position: brightness sine %.4f, saw %.4f\n", brightness(s, 4000, 16000), brightness(w, 4000, 16000));
        CHECK(brightness(w, 4000, 16000) > 4 * brightness(s, 4000, 16000), "position");
        q.position = 0.0f;
        q.scanEnv = 1.0f;
        q.scanDecay = 0.2f;
        auto e = hit(q, 45, 1.0f, 1.0f, 1.0f);
        const float early = brightness(e, 200, 2000), late = brightness(e, 30000, 40000);
        printf("scan: brightness %.4f at the note, %.4f later\n", early, late);
        CHECK(early > 3 * late, "scan envelope");
    }

    // ---- swarm: wide; without it both sides are the same
    {
        Params q = clean();
        std::vector<float> L, R;
        hit2(q, 48, 1.0f, 1.0f, 0.5f, L, R);
        double d = 0;
        for (size_t i = 0; i < L.size(); i++)
            d = std::max(d, (double)std::fabs(L[i] - R[i]));
        CHECK(d < 1e-6, "mono without swarm %.3g", d);
        q.swarm = 1.0f;
        hit2(q, 48, 1.0f, 1.0f, 1.0f, L, R);
        double c = 0, el = 0, er = 0;
        for (size_t i = 11025; i < L.size(); i++)
        {
            c += (double)L[i] * R[i];
            el += (double)L[i] * L[i];
            er += (double)R[i] * R[i];
        }
        const double corr = c / std::sqrt(el * er + 1e-12);
        printf("swarm: L/R correlation %.2f\n", corr);
        CHECK(corr < 0.8, "swarm not wide (%.2f)", corr);
    }

    // ---- every bank, warp, B mode, filter, drive, crush, a wild patch: finite, bounded, it ends
    for (int bank = 0; bank < kBanks; bank++)
        for (int mode = 0; mode < kWarpModeCount; mode++)
        {
            Params q;
            q.bank = (uint8_t)bank;
            q.warpMode = (uint8_t)mode;
            q.warp = 0.9f;
            q.bMode = (uint8_t)((bank + mode) % kBModeCount);
            q.bAmount = 0.9f;
            q.swarm = 1.0f;
            q.filterMode = (uint8_t)(bank % kFilterModeCount);
            q.reso = 0.97f;
            q.grit = 1.0f;
            q.driveType = (uint8_t)(mode % kDriveTypeCount);
            q.drive = 1.0f;
            q.crush = bank & 1 ? 0.7f : 0.0f;
            q.stepDest = kModPosition;
            q.stepAmount = 0.8f;
            q.lfoDest = kModWarp;
            q.lfoAmount = 0.7f;
            q.driftDest = kModCutoff;
            q.driftAmount = 1.0f;
            q.driftRate = 20.0f;
            q.release = 0.2f;
            bool ended = false;
            auto x = hit(q, 36 + 6 * mode, 1.0f, 0.5f, 3.0f, 3, &ended);
            const float pk = peakOf(x);
            CHECK(finite(x), "bank %d warp %d not finite", bank, mode);
            CHECK(pk <= 1.0f, "bank %d warp %d peak %.2f", bank, mode, pk);
            CHECK(rms(x, 0, 22050) > 0.01f, "bank %d warp %d silent", bank, mode);
            CHECK(ended, "bank %d warp %d never ends", bank, mode);
        }

    // ---- drift: smooth, bounded and different on every voice
    {
        Params q = clean();
        q.driftDest = kModPitch;
        q.driftAmount = 0.02f;
        q.driftRate = 2.0f;
        auto a = hit(q, 57, 1.0f, 3.0f, 2.0f, 5), b = hit(q, 57, 1.0f, 3.0f, 2.0f, 99);
        float d = 0;
        for (size_t i = 0; i < a.size(); i++)
            d = std::max(d, std::fabs(a[i] - b[i]));
        CHECK(finite(a) && d > 0.05f, "drift the same on two voices");
    }

    // ---- the amp: sustain holds, release ends
    {
        Params q = clean();
        q.sustain = 0.5f;
        q.decay = 0.1f;
        q.release = 0.1f;
        bool ended = false;
        auto x = hit(q, 60, 1.0f, 1.0f, 2.0f, 3, &ended);
        Params full = q;
        full.sustain = 1.0f;
        auto y = hit(full, 60, 1.0f, 1.0f, 2.0f, 3);
        const float held = rms(x, 30000, 40000), start = rms(y, 30000, 40000);
        printf("amp: start %.3f, sustain %.3f (half)\n", start, held);
        CHECK(std::fabs(held / start - 0.5f) < 0.1f, "sustain %.2f", held / start);
        CHECK(ended, "release");
    }

    // ---- CPU: 4 voices of a heavy patch
    {
        Params q;
        q.warpMode = kWarpSync;
        q.warp = 0.6f;
        q.bMode = kBPm;
        q.bAmount = 0.5f;
        q.swarm = 0.8f;
        q.drive = 0.5f;
        q.crush = 0.2f;
        Voice v[4];
        for (int k = 0; k < 4; k++)
        {
            v[k].init(k + 1);
            v[k].noteOn(q, 48.0f + 7 * k, 0.8f);
        }
        const int seconds = 20;
        float a[32], b[32];
        const auto t0 = clock();
        for (int s = 0; s < seconds * 44100; s += 32)
        {
            for (auto& vo : v)
                vo.render(q, 0.0f, 120.0f, a, b, 32);
        }
        const double cpu = (double)(clock() - t0) / CLOCKS_PER_SEC;
        printf("CPU: 4 heavy voices, %.1fx real time on this computer\n", seconds / cpu);
    }

    // ---- previews
    if (dir)
    {
        char path[512];
        auto save = [&](const char* name, std::vector<float>& L, std::vector<float>& R, const Params& q, float bpm)
        {
            space(q, L, R, bpm);
            snprintf(path, sizeof(path), "%s/%s.wav", dir, name);
            writeWav(path, L, R);
        };
        static const float vel[16] = { 1, .6f, .8f, .5f, 1, .6f, .9f, .5f, 1, .6f, .8f, .5f, 1, .7f, .9f, .6f };
        {
            // a sync-sweep bass line
            Params q;
            q.bank = kBankSync;
            q.position = 0.1f;
            q.scanEnv = 0.8f;
            q.scanDecay = 0.18f;
            q.swarm = 0.25f;
            q.bAmount = 0.0f;
            q.cutoff = 2500.0f;
            q.filterEnv = 0.5f;
            q.filterDecay = 0.2f;
            q.grit = 0.5f;
            q.drive = 0.35f;
            q.reverbMix = 0.08f;
            q.sustain = 0.5f;
            static const int n[16] = { 36, 0, 36, 48, 0, 36, 39, 0, 36, 0, 43, 36, 0, 46, 36, 48 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, vel, 16, 128, 3, L, R, 0.6f);
            save("mandw_sync_bass", L, R, q, 128);
        }
        {
            // vowel pad: chords, the position drifting
            Params q;
            q.bank = kBankVox;
            q.position = 0.3f;
            q.scanEnv = 0.0f;
            q.driftDest = kModPosition;
            q.driftAmount = 0.5f;
            q.driftRate = 0.3f;
            q.swarm = 0.8f;
            q.bAmount = 0.35f;
            q.bPitch = 12.0f;
            q.bPosition = 0.7f;
            q.attack = 0.4f;
            q.release = 1.5f;
            q.sustain = 0.9f;
            q.cutoff = 5000.0f;
            q.filterEnv = 0.0f;
            q.reverbType = morph::kReverbShimmer;
            q.reverbMix = 0.35f;
            q.reverbDecay = 0.8f;
            static const int n[16] = { 48, 0, 0, 0, 0, 0, 0, 0, 44, 0, 0, 0, 0, 0, 0, 0 };
            static const int chord[4] = { 0, 7, 15, 22 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, vel, 16, 80, 2, L, R, 0.85f, chord);
            save("mandw_vox_pad", L, R, q, 80);
        }
        {
            // glass bells: PM, squeezed
            Params q;
            q.bank = kBankGlass;
            q.position = 0.5f;
            q.warpMode = kWarpSqueeze;
            q.warp = 0.3f;
            q.scanEnv = -0.5f;
            q.scanDecay = 0.6f;
            q.bMode = kBPm;
            q.bAmount = 0.45f;
            q.bPitch = 19.0f;
            q.bFine = 0.0f;
            q.swarm = 0.4f;
            q.sustain = 0.0f;
            q.decay = 1.2f;
            q.release = 1.0f;
            q.cutoff = 12000.0f;
            q.filterEnv = 0.0f;
            q.delayType = morph::kDelayPingPong;
            q.delayMix = 0.3f;
            q.reverbMix = 0.3f;
            static const int n[16] = { 72, 0, 79, 0, 0, 75, 0, 84, 0, 0, 82, 0, 77, 0, 0, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, vel, 16, 100, 2, L, R, 0.3f);
            save("mandw_glass_bells", L, R, q, 100);
        }
        {
            // metal growl: feedback warp, the step sequence on the warp, rectified
            Params q;
            q.bank = kBankMetal;
            q.position = 0.6f;
            q.warpMode = kWarpFeedback;
            q.warp = 0.4f;
            q.stepDest = kModWarp;
            q.stepAmount = 0.6f;
            q.stepRate = 9;
            q.bMode = kBRing;
            q.bAmount = 0.4f;
            q.bPitch = 7.0f;
            q.bFine = 13.0f;
            q.filterMode = kFilterBand;
            q.cutoff = 1500.0f;
            q.reso = 0.6f;
            q.grit = 0.7f;
            q.filterEnv = 0.4f;
            q.driveType = kDriveRectify;
            q.drive = 0.4f;
            q.sustain = 0.8f;
            static const int n[16] = { 38, 0, 0, 38, 0, 0, 41, 0, 38, 0, 0, 36, 0, 0, 43, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, vel, 16, 140, 3, L, R, 0.7f);
            save("mandw_metal_growl", L, R, q, 140);
        }
        {
            // bit / fractal arp, crushed, the LFO on the position
            Params q;
            q.bank = kBankFractal;
            q.position = 0.4f;
            q.warpMode = kWarpBend;
            q.warp = 0.3f;
            q.lfoDest = kModPosition;
            q.lfoAmount = 0.45f;
            q.lfo.rateHz = 0.4f;
            q.crush = 0.35f;
            q.swarm = 0.5f;
            q.sustain = 0.3f;
            q.decay = 0.25f;
            q.delayType = morph::kDelayTape;
            q.delayMix = 0.3f;
            static const int n[16] = { 60, 67, 72, 75, 79, 75, 72, 67, 58, 65, 70, 74, 77, 74, 70, 65 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, vel, 16, 150, 3, L, R, 0.5f);
            save("mandw_fractal_arp", L, R, q, 150);
        }
        {
            // chaos lead: sync warp swept by the scan env, drift on B pitch
            Params q;
            q.bank = kBankChaos;
            q.position = 0.5f;
            q.warpMode = kWarpSync;
            q.warp = 0.45f;
            q.lfoDest = kModWarp;
            q.lfoAmount = 0.3f;
            q.lfo.rateHz = 5.0f;
            q.bMode = kBMix;
            q.bAmount = 0.4f;
            q.bPitch = -12.0f;
            q.driftDest = kModBPitch;
            q.driftAmount = 0.02f;
            q.swarm = 0.6f;
            q.cutoff = 4000.0f;
            q.grit = 0.4f;
            q.drive = 0.25f;
            q.sustain = 0.8f;
            q.delayType = morph::kDelayDigital;
            q.delayMix = 0.2f;
            static const int n[16] = { 64, 0, 0, 0, 67, 0, 71, 0, 0, 0, 69, 0, 67, 0, 62, 0 };
            Kit k;
            std::vector<float> L, R;
            k.pattern(q, n, vel, 16, 120, 2, L, R, 0.9f);
            save("mandw_chaos_lead", L, R, q, 120);
        }
        printf("previews written to %s\n", dir);
    }

    Tables::release();
    Tables::release();
    CHECK(Tables::data == nullptr, "freed with the last");
    if (failures)
    {
        printf("mandrillw_test: %d failures\n", failures);
        return 1;
    }
    printf("mandrillw_test: all passed\n");
    return 0;
}
