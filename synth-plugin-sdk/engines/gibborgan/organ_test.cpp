// GIBBORGAN DSP tests (on the computer):
//   g++ -O2 -std=c++20 -I.. organ_test.cpp -o t && ./t [preview-dir]
// With a directory: also writes WAV previews (a house chord progression, the registrations).
#include "gibborgan/organ_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace organ;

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

// one note, mono sum, `holdSec` held then released, `totalSec` long
static std::vector<float> note(const Params& p, int nn, float vel, float holdSec, float totalSec, bool* endedOut = nullptr)
{
    Voice v;
    v.init(3);
    v.noteOn(p, (float)nn, vel);
    const int total = (int)(totalSec * 44100), hold = (int)(holdSec * 44100);
    std::vector<float> out(total, 0.0f);
    bool off = false;
    for (int s = 0; s < total; s += 32)
    {
        if (!off && s >= hold)
        {
            v.noteOff(p);
            off = true;
        }
        float l[32] = { 0 }, r[32] = { 0 };
        const int n = std::min(32, total - s);
        v.renderModulated(p, 0.0f, 124.0f, l, r, n);
        for (int i = 0; i < n; ++i)
            out[s + i] = 0.5f * (l[i] + r[i]);
    }
    if (endedOut)
        *endedOut = !v.active();
    return out;
}

static float rms(const std::vector<float>& x, int from, int to)
{
    double e = 0;
    for (int i = from; i < to; ++i)
        e += x[i] * x[i];
    return (float)std::sqrt(e / std::max(1, to - from));
}

// frequency from rising zero crossings
static float pitchOf(const std::vector<float>& x, int from, int to)
{
    int first = -1, last = -1, count = 0;
    for (int i = from + 1; i < to; ++i)
        if (x[i - 1] <= 0.0f && x[i] > 0.0f)
        {
            if (first < 0)
                first = i;
            last = i;
            count++;
        }
    return count > 1 ? (float)(count - 1) * 44100.0f / (float)(last - first) : 0.0f;
}

// energy share of the first difference (a rough brightness)
static float brightness(const std::vector<float>& x, int from, int to)
{
    double e = 0, d = 0;
    for (int i = from + 1; i < to; ++i)
    {
        e += x[i] * x[i];
        const float dd = x[i] - x[i - 1];
        d += dd * dd;
    }
    return e > 0 ? (float)(d / e) : 0.0f;
}

static void writeWav(const char* path, const std::vector<float>& l, const std::vector<float>& r)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    const uint32_t n = (uint32_t)l.size(), bytes = n * 4;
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
        const int16_t a = (int16_t)std::lround(std::clamp(l[i], -1.0f, 1.0f) * 32000.0f);
        const int16_t b = (int16_t)std::lround(std::clamp(r[i], -1.0f, 1.0f) * 32000.0f);
        fwrite(&a, 2, 1, f);
        fwrite(&b, 2, 1, f);
    }
    fclose(f);
}

// chords through the whole instrument (voices, rotary + chorus, delay / reverb): stereo
struct Instrument
{
    Params p;
    Voice v[8];
    ModFx mod;
    morph::Fx fx;
    morph::Params fxp;
    std::vector<uint8_t> modMem, fxMem;
    int note[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    Instrument()
    {
        for (int i = 0; i < 8; ++i)
            v[i].init(11 + i);
        modMem.resize(ModFx::kMemoryBytes);
        mod.attach(modMem.data());
        fxMem.resize(morph::Fx::kMemoryBytes);
        fx.attach(fxMem.data());
    }
    void chord(const int* notes, int count, float vel)
    {
        for (int i = 0; i < 8; ++i)
            if (note[i] >= 0)
            {
                v[i].noteOff(p);
                note[i] = -1;
            }
        for (int k = 0; k < count; ++k)
            for (int i = 0; i < 8; ++i)
                if (!v[i].active())
                {
                    v[i].noteOn(p, (float)notes[k], vel);
                    note[i] = notes[k];
                    break;
                }
    }
    void release()
    {
        for (int i = 0; i < 8; ++i)
            if (note[i] >= 0)
            {
                v[i].noteOff(p);
                note[i] = -1;
            }
    }
    void render(std::vector<float>& L, std::vector<float>& R, float seconds, float tempo = 124.0f)
    {
        const int total = (int)(seconds * 44100);
        for (int s = 0; s < total; s += 32)
        {
            float l[32] = { 0 }, r[32] = { 0 };
            const int n = std::min(32, total - s);
            for (auto& vv : v)
                vv.renderModulated(p, 0.0f, tempo, l, r, n);
            mod.process(p, l, r, n);
            p.fillFx(fxp);
            float fm[4] = { 0, 0, 0, 0 };
            fx.process(fxp, tempo, fm, l, r, n);
            for (int i = 0; i < n; ++i)
            {
                L.push_back(l[i]);
                R.push_back(r[i]);
            }
        }
    }
};

int main(int argc, char** argv)
{
    const Params def;

    // ---- pitch: the 8' alone is the key's note
    {
        Params p;
        for (float& b : p.bar)
            b = 0.0f;
        p.bar[1] = 1.0f;
        p.shape = p.detune = p.perc = p.click = 0.0f;
        p.fEnvAmt = 0.0f;
        p.cutoff = 18000.0f;
        p.sustain = 1.0f;
        const auto x = note(p, 60, 1.0f, 1.0f, 1.0f);
        const float hz = pitchOf(x, 4410, 44100);
        printf("8' alone at C4: %.2f Hz\n", hz);
        CHECK(std::fabs(hz - 261.63f) < 1.0f, "%.2f Hz", hz);
        // the 16' is an octave below
        p.bar[1] = 0.0f;
        p.bar[0] = 1.0f;
        const auto y = note(p, 60, 1.0f, 1.0f, 1.0f);
        const float hz16 = pitchOf(y, 4410, 44100);
        CHECK(std::fabs(hz16 - 130.81f) < 0.7f, "16': %.2f Hz", hz16);
        p.tune = 12.0f;
        const auto z = note(p, 60, 1.0f, 1.0f, 1.0f);
        CHECK(std::fabs(pitchOf(z, 4410, 44100) - 261.63f) < 1.0f, "tune +12");
    }

    // ---- the house stab: loud at the hit, lower once it settles, quiet soon after release
    {
        bool ended = false;
        const auto x = note(def, 60, 1.0f, 0.8f, 2.0f, &ended);
        const float hit = rms(x, 200, 2400), held = rms(x, 28000, 34000), after = rms(x, (int)(1.5f * 44100), 88200);
        printf("stab: hit %.3f  held %.3f  1.5 s (0.7 s after release) %.5f  ended %d\n", hit, held, after, ended);
        CHECK(hit > 0.05f && hit < 0.6f, "hit %.3f", hit);
        CHECK(held < hit * 0.85f, "no drop to the sustain: %.3f vs %.3f", held, hit);
        CHECK(held > hit * 0.2f, "dropped too far: %.3f vs %.3f", held, hit);
        CHECK(after < 0.002f && ended, "release: %.5f ended %d", after, ended);
        // the pluck: brighter at the hit than held
        const float bHit = brightness(x, 200, 2400), bHeld = brightness(x, 28000, 34000);
        printf("brightness: hit %.4f  held %.4f\n", bHit, bHeld);
        CHECK(bHit > bHeld * 1.2f, "no pluck: %.4f vs %.4f", bHit, bHeld);
    }

    // ---- percussion 2nd vs 3rd: different, and off is different from on
    {
        Params p = def;
        p.perc = 1.0f;
        p.percHarm = kPerc2nd;
        const auto a = note(p, 60, 1.0f, 0.3f, 0.3f);
        p.percHarm = kPerc3rd;
        const auto b = note(p, 60, 1.0f, 0.3f, 0.3f);
        p.perc = 0.0f;
        const auto c = note(p, 60, 1.0f, 0.3f, 0.3f);
        double d1 = 0, d2 = 0;
        for (int i = 0; i < 4410; ++i)
        {
            d1 += std::fabs(a[i] - b[i]);
            d2 += std::fabs(b[i] - c[i]);
        }
        CHECK(d1 > 1.0 && d2 > 1.0, "percussion makes no difference: %.2f %.2f", d1, d2);
    }

    // ---- the worst case: every drawbar, buzz, detune, resonance, drive, 8 notes at full velocity
    {
        Instrument ins;
        Params& p = ins.p;
        for (float& b : p.bar)
            b = 1.0f;
        p.shape = p.detune = p.perc = p.click = 1.0f;
        p.reso = 1.0f;
        p.drive = 1.0f;
        p.fEnvAmt = 1.0f;
        p.velToAmp = 0.0f;
        p.volume = 1.5f;
        p.rotary = 1.0f;
        p.rotorSpeed = kRotorFast;
        p.chorusMix = 1.0f;
        p.delayType = morph::kDelayDigital;
        p.delayFeedback = 0.95f;
        const int chord[8] = { 36, 48, 55, 60, 64, 67, 72, 76 };
        ins.chord(chord, 8, 1.0f);
        std::vector<float> L, R;
        ins.render(L, R, 2.0f);
        float peak = 0.0f;
        bool finite = true;
        for (size_t i = 0; i < L.size(); ++i)
        {
            finite = finite && std::isfinite(L[i]) && std::isfinite(R[i]);
            peak = std::max(peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
        }
        printf("worst case: peak %.3f %s\n", peak, finite ? "" : "NaN!");
        CHECK(finite, "broken numbers");
        CHECK(peak < 4.0f, "peak %.3f", peak);
    }

    // ---- a default chord's level (the mixer sees this)
    {
        Instrument ins;
        const int chord[4] = { 57, 60, 64, 67 };
        ins.chord(chord, 4, 0.8f);
        std::vector<float> L, R;
        ins.render(L, R, 1.0f);
        float peak = 0.0f;
        for (size_t i = 0; i < L.size(); ++i)
            peak = std::max(peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
        printf("default 4-note chord: peak %.3f\n", peak);
        CHECK(peak > 0.15f && peak < 1.0f, "peak %.3f", peak);
    }

    // ---- the top of the keyboard: no broken numbers, still sounds
    {
        const auto x = note(def, 120, 1.0f, 0.5f, 0.5f);
        bool finite = true;
        for (float s : x)
            finite = finite && std::isfinite(s);
        CHECK(finite && rms(x, 100, 4000) > 0.001f, "C9: finite %d rms %.5f", finite, rms(x, 100, 4000));
        const auto y = note(def, 0, 1.0f, 0.5f, 0.5f);
        for (float s : y)
            finite = finite && std::isfinite(s);
        CHECK(finite, "C-1");
    }

    // ---- the rotary: fast moves the sound left and right more than slow, stop keeps it still
    {
        auto wobble = [](uint8_t speed)
        {
            Instrument ins;
            ins.p.rotary = 1.0f;
            ins.p.rotorSpeed = speed;
            ins.p.chorusMix = 0.0f;
            ins.p.reverbType = morph::kReverbOff;
            ins.p.sustain = 1.0f;
            ins.p.perc = ins.p.click = 0.0f;
            const int c[1] = { 72 };
            ins.chord(c, 1, 1.0f);
            std::vector<float> L, R;
            ins.render(L, R, 4.0f);
            // left / right balance, every 10 ms over the last 2 s
            float lo = 1e9f, hi = -1e9f;
            for (size_t s = 88200; s + 441 <= L.size(); s += 441)
            {
                double el = 0, er = 0;
                for (size_t i = s; i < s + 441; ++i)
                {
                    el += L[i] * L[i];
                    er += R[i] * R[i];
                }
                const float bal = (float)((el - er) / (el + er + 1e-12));
                lo = std::min(lo, bal);
                hi = std::max(hi, bal);
            }
            return hi - lo;
        };
        const float slow = wobble(kRotorSlow), fast = wobble(kRotorFast), stop = wobble(kRotorStop);
        printf("rotary L/R swing: stop %.3f  slow %.3f  fast %.3f\n", stop, slow, fast);
        CHECK(fast > 0.05f && slow > 0.05f, "the rotary does not move");
        CHECK(stop < slow * 0.5f, "stop still moves: %.3f", stop);
    }

    // ---- previews
    if (argc > 1)
    {
        char path[512];
        // a classic house progression: Am7 - Fmaj7 - G6 - Em7, stabs on the offbeats at 124 BPM
        {
            Instrument ins;
            std::vector<float> L, R;
            const int chords[4][4] = { { 57, 60, 64, 67 }, { 53, 57, 60, 64 }, { 55, 59, 62, 64 }, { 52, 55, 59, 62 } };
            const float beat = 60.0f / 124.0f;
            for (int bar = 0; bar < 8; ++bar)
                for (int b = 0; b < 4; ++b)
                {
                    ins.render(L, R, beat * 0.5f);
                    ins.chord(chords[bar % 4], 4, 0.9f);
                    ins.render(L, R, beat * 0.25f);
                    ins.release();
                    ins.render(L, R, beat * 0.25f);
                }
            ins.render(L, R, 2.0f);
            snprintf(path, sizeof(path), "%s/gibborgan_house_stabs.wav", argv[1]);
            writeWav(path, L, R);
        }
        // held chords with the rotary going slow -> fast -> slow
        {
            Instrument ins;
            ins.p.sustain = 0.85f;
            ins.p.rotary = 0.6f;
            std::vector<float> L, R;
            const int c1[4] = { 57, 60, 64, 67 }, c2[4] = { 53, 57, 60, 64 };
            ins.chord(c1, 4, 0.8f);
            ins.render(L, R, 2.0f);
            ins.p.rotorSpeed = kRotorFast;
            ins.render(L, R, 2.0f);
            ins.chord(c2, 4, 0.8f);
            ins.render(L, R, 2.0f);
            ins.p.rotorSpeed = kRotorSlow;
            ins.render(L, R, 2.0f);
            ins.release();
            ins.render(L, R, 2.0f);
            snprintf(path, sizeof(path), "%s/gibborgan_rotary.wav", argv[1]);
            writeWav(path, L, R);
        }
        printf("previews written to %s\n", argv[1]);
    }

    // ---- the LFOs: off = exactly as before; volume and pitch really move
    {
        Params p;
        p.sustain = 1.0f;
        p.decay = 0.05f;
        p.perc = p.click = 0.0f;
        p.fEnvAmt = 0.0f;
        // off: renderModulated is render
        {
            Voice a, b;
            a.init(5);
            b.init(5);
            a.noteOn(p, 60.0f, 0.8f);
            b.noteOn(p, 60.0f, 0.8f);
            bool same = true;
            for (int s = 0; s < 44100; s += 128)
            {
                float l1[128] = { 0 }, r1[128] = { 0 }, l2[128] = { 0 }, r2[128] = { 0 };
                a.render(p, 0.0f, l1, r1, 128);
                b.renderModulated(p, 0.0f, 124.0f, l2, r2, 128);
                same = same && memcmp(l1, l2, sizeof(l1)) == 0 && memcmp(r1, r2, sizeof(r1)) == 0;
            }
            CHECK(same, "an LFO without a destination changed the sound");
        }
        // volume, a 2 Hz square, full amount: loud and quiet quarter seconds
        {
            Params q = p;
            q.lfo[0].shape = morph::kLfoSquare;
            q.lfo[0].rateHz = 2.0f;
            q.lfo[0].trig = morph::kLfoTrigRetrig;
            q.lfo[0].dest = kLfoToVolume;
            q.lfo[0].amount = 0.9f;
            auto x = note(q, 60, 0.8f, 2.0f, 2.0f);
            const float hi = rms(x, 22050 + 1000, 22050 + 10000), lo = rms(x, 33075 + 1000, 33075 + 10000);
            CHECK(hi > lo * 5.0f, "volume LFO: %.4f vs %.4f", hi, lo);
            printf("LFO volume: %.3f / %.3f\n", hi, lo);
        }
        // pitch, a slow square of one semitone (amount 1/12)
        {
            Params q = p;
            for (float& b : q.bar)
                b = 0.0f;
            q.bar[1] = 1.0f;
            q.shape = q.detune = 0.0f;
            q.cutoff = 18000.0f;
            q.lfo[1].shape = morph::kLfoSquare;
            q.lfo[1].rateHz = 1.0f;
            q.lfo[1].trig = morph::kLfoTrigRetrig;
            q.lfo[1].dest = kLfoToPitch;
            q.lfo[1].amount = 1.0f / 12.0f;
            auto x = note(q, 69, 0.8f, 2.0f, 2.0f);
            const float up = pitchOf(x, 4410, 19000), down = pitchOf(x, 26460, 41000);
            CHECK(fabsf(up / 440.0f - 1.05946f) < 0.006f && fabsf(down / 440.0f - 0.94387f) < 0.006f, "pitch LFO: %.2f / %.2f Hz", up, down);
            printf("LFO pitch: %.1f Hz / %.1f Hz\n", up, down);
        }
    }

    printf(failures ? "GIBBORGAN TESTS FAILED (%d)\n" : "GIBBORGAN TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
