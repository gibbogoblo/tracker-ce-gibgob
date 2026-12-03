// MONKEE P DSP tests (on the computer):
//   g++ -O2 -std=c++20 -I.. monkeep_test.cpp -o t && ./t
#include "monkeep/monkeep_dsp.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace monk;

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

struct Out
{
    std::vector<float> l, r;
    bool ended = false;
    float endSec = -1.0f;
};

// one note: held `holdSec`, `totalSec` long
static Out note(const Params& p, int nn, float vel, float holdSec, float totalSec, uint32_t seed = 7)
{
    Voice v;
    v.init(seed);
    v.noteOn(p, (float)nn, vel);
    const int total = (int)(totalSec * 44100), hold = (int)(holdSec * 44100);
    Out o;
    o.l.assign(total, 0.0f);
    o.r.assign(total, 0.0f);
    bool off = false;
    for (int s = 0; s < total; s += 64)
    {
        if (!off && s >= hold)
        {
            v.noteOff(p);
            off = true;
        }
        const int n = std::min(64, total - s);
        v.render(p, 0.0f, 120.0f, &o.l[s], &o.r[s], n);
        if (!v.active() && o.endSec < 0)
            o.endSec = s / 44100.0f;
    }
    o.ended = !v.active();
    return o;
}

static float rms(const std::vector<float>& x, float fromSec, float toSec)
{
    const int a = (int)(fromSec * 44100), b = std::min((int)(toSec * 44100), (int)x.size());
    double e = 0;
    for (int i = a; i < b; ++i)
        e += x[i] * x[i];
    return b > a ? (float)std::sqrt(e / (b - a)) : 0.0f;
}

static float peakOf(const std::vector<float>& x)
{
    float m = 0;
    for (float v : x)
        m = std::max(m, std::fabs(v));
    return m;
}

// share of energy in the first difference: a rough brightness
static float bright(const std::vector<float>& x, float fromSec, float toSec)
{
    const int a = (int)(fromSec * 44100) + 1, b = std::min((int)(toSec * 44100), (int)x.size());
    double e = 0, d = 0;
    for (int i = a; i < b; ++i)
    {
        e += x[i] * x[i];
        d += (x[i] - x[i - 1]) * (x[i] - x[i - 1]);
    }
    return e > 0 ? (float)(d / e) : 0.0f;
}

// rising zero crossings per second
static float pitchHz(const std::vector<float>& x, float fromSec, float toSec)
{
    const int a = (int)(fromSec * 44100) + 1, b = std::min((int)(toSec * 44100), (int)x.size());
    int first = -1, last = -1, count = 0;
    for (int i = a; i < b; ++i)
        if (x[i - 1] <= 0.0f && x[i] > 0.0f)
        {
            if (first < 0)
                first = i;
            last = i;
            count++;
        }
    return count > 1 ? (count - 1) * 44100.0f / (float)(last - first) : 0.0f;
}

static bool allFinite(const Out& o)
{
    for (size_t i = 0; i < o.l.size(); ++i)
        if (!std::isfinite(o.l[i]) || !std::isfinite(o.r[i]))
            return false;
    return true;
}

int main()
{
    const Params d;

    // ---- a note sounds, finite, at a sane level
    {
        Out o = note(d, 60, 0.8f, 1.0f, 3.0f);
        const float pk = std::max(peakOf(o.l), peakOf(o.r));
        printf("note 60 vel 0.8: peak %.3f, rms 0-0.5 s %.4f, 2-3 s %.4f, ends %.2f s\n", pk, rms(o.l, 0, 0.5f),
               rms(o.l, 2, 3), o.endSec);
        CHECK(allFinite(o), "broken numbers");
        CHECK(pk > 0.1f && pk < 0.9f, "peak %.3f", pk);
        CHECK(o.l[0] == 0.0f || std::fabs(o.l[0]) < 0.01f, "click at the start %.4f", o.l[0]);
        CHECK(o.ended && o.endSec < 2.6f, "the voice did not end after the release (%.2f)", o.endSec);
    }
    // ---- the onset is not a click: the first millisecond stays small
    {
        Params p = d;
        p.felt = 0.6f;
        Out o = note(p, 60, 1.0f, 1.0f, 0.2f);
        float early = 0;
        for (int i = 0; i < 20; ++i)
            early = std::max(early, std::fabs(o.l[i]));
        CHECK(early < 0.5f * peakOf(o.l), "the first 0.5 ms already at %.3f of %.3f", early, peakOf(o.l));
    }
    // ---- in tune: a plain tine at middle C
    {
        Params p = d;
        p.bar = p.harmonics = p.ping = p.bark = p.bloom = p.drift = 0.0f;
        p.lfo[0].amount = p.lfo[1].amount = 0.0f;
        Out o = note(p, 60, 0.7f, 2.0f, 1.5f);
        const float hz = pitchHz(o.l, 0.3f, 1.3f);
        printf("tine alone: %.2f Hz (261.63)\n", hz);
        CHECK(std::fabs(hz - 261.63f) < 1.5f, "%.2f Hz", hz);
        p.tune = 12.0f;
        o = note(p, 60, 0.7f, 2.0f, 1.5f);
        const float hz2 = pitchHz(o.l, 0.3f, 1.3f);
        CHECK(std::fabs(hz2 - 523.25f) < 3.0f, "tune +12: %.2f Hz", hz2);
    }
    // ---- it rings: decays while held, low notes longer than high ones
    {
        Params p = d;
        p.bloom = 0.0f;
        p.lfo[0].amount = p.lfo[1].amount = 0.0f;
        Out o = note(p, 60, 0.8f, 8.0f, 6.0f);
        const float a = rms(o.l, 0.1f, 0.4f), b = rms(o.l, 3.0f, 3.3f);
        CHECK(b < a * 0.8f && b > a * 0.02f, "middle C: %.4f then %.4f", a, b);
        Out lo = note(p, 36, 0.8f, 8.0f, 4.0f), hi = note(p, 84, 0.8f, 8.0f, 4.0f);
        const float loR = rms(lo.l, 2.5f, 3.0f) / rms(lo.l, 0.1f, 0.4f);
        const float hiR = rms(hi.l, 2.5f, 3.0f) / rms(hi.l, 0.1f, 0.4f);
        printf("left after 2.5 s: low %.3f, high %.3f\n", loR, hiR);
        CHECK(loR > hiR, "low %.3f high %.3f", loR, hiR);
        // longer Decay rings longer
        Params q = p;
        q.decay = 0.1f;
        Out s = note(q, 60, 0.8f, 8.0f, 4.0f);
        CHECK(rms(s.l, 2.5f, 3.0f) < rms(o.l, 2.5f, 3.0f) * 0.5f, "Decay does nothing");
        // short decay, no bloom: the held note rings out and the voice ends by itself
        q.decay = 0.0f;
        Out e = note(q, 72, 0.8f, 30.0f, 12.0f);
        CHECK(e.ended, "a held note never ends without bloom");
    }
    // ---- velocity: harder is louder and brighter
    {
        Params p = d;
        p.lfo[0].amount = p.lfo[1].amount = 0.0f;
        Out soft = note(p, 60, 0.3f, 1.0f, 0.6f), hard = note(p, 60, 1.0f, 1.0f, 0.6f);
        const float bs = bright(soft.l, 0.0f, 0.3f), bh = bright(hard.l, 0.0f, 0.3f);
        printf("brightness soft %.4f hard %.4f\n", bs, bh);
        CHECK(rms(hard.l, 0, 0.3f) > rms(soft.l, 0, 0.3f) * 1.5f, "velocity hardly louder");
        CHECK(bh > bs * 1.3f, "velocity hardly brighter: %.4f %.4f", bs, bh);
        // bark: more of it, brighter
        Params b = p;
        b.bark = 1.0f;
        Out barky = note(b, 60, 1.0f, 1.0f, 0.6f);
        CHECK(bright(barky.l, 0, 0.3f) > bh * 1.05f, "bark does nothing");
    }
    // ---- bloom swells in while held
    {
        Params p = d;
        p.lfo[0].amount = p.lfo[1].amount = 0.0f;
        p.decay = 0.2f;
        p.bloom = 0.0f;
        Out dry = note(p, 60, 0.8f, 6.0f, 4.0f);
        p.bloom = 1.0f;
        p.bloomTime = 1.0f;
        Out bl = note(p, 60, 0.8f, 6.0f, 4.0f);
        const float a = rms(dry.l, 3.0f, 3.5f), b = rms(bl.l, 3.0f, 3.5f), early = rms(bl.l, 0.0f, 0.05f);
        printf("bloom: without %.4f with %.4f (attack %.4f)\n", a, b, early);
        CHECK(b > a * 2.5f, "bloom adds nothing");
        CHECK(!bl.ended, "the bloom stopped while held");
        // let go: it fades and the voice ends
        Out rel = note(p, 60, 0.8f, 2.0f, 5.0f);
        CHECK(rel.ended, "the bloom does not end after the key");
    }
    // ---- LFO 1 (autopan by default) moves the sides; Free: two voices in step
    {
        Params p = d;
        p.lfo[1].amount = 0.0f;
        p.bloom = 0.6f;
        Out o = note(p, 60, 0.8f, 3.0f, 2.0f);
        // the left share of the sound over time goes up and down
        float lo = 1, hi = 0;
        for (int w = 0; w < 40; ++w)
        {
            const float a = rms(o.l, 0.5f + w * 0.03f, 0.53f + w * 0.03f), b = rms(o.r, 0.5f + w * 0.03f, 0.53f + w * 0.03f);
            const float share = a / (a + b + 1e-9f);
            lo = std::min(lo, share);
            hi = std::max(hi, share);
        }
        printf("autopan: left share %.2f .. %.2f\n", lo, hi);
        CHECK(hi - lo > 0.15f, "the autopan does not move (%.2f..%.2f)", lo, hi);

        // two voices started at different times: the same LFO phase (Free)
        Voice a, b;
        a.init(1);
        b.init(99);
        a.noteOn(p, 60, 0.8f);
        float L[64], R[64];
        for (int k = 0; k < 100; ++k)
            a.render(p, 0, 120, L, R, 64);
        b.noteOn(p, 60, 0.8f);
        float La[64] = {}, Ra[64] = {}, Lb[64] = {}, Rb[64] = {};
        for (int k = 0; k < 20; ++k)
        {
            std::fill(La, La + 64, 0.0f);
            std::fill(Ra, Ra + 64, 0.0f);
            std::fill(Lb, Lb + 64, 0.0f);
            std::fill(Rb, Rb + 64, 0.0f);
            a.render(p, 0, 120, La, Ra, 64);
            b.render(p, 0, 120, Lb, Rb, 64);
        }
        double ea = 0, eb = 0, fa = 0, fb = 0;
        for (int i = 0; i < 64; ++i)
        {
            ea += La[i] * La[i];
            fa += Ra[i] * Ra[i];
            eb += Lb[i] * Lb[i];
            fb += Rb[i] * Rb[i];
        }
        const double sa = ea / (ea + fa), sb = eb / (eb + fb);
        printf("two voices' left share: %.3f %.3f\n", sa, sb);
        CHECK(std::fabs(sa - sb) < 0.06, "the voices pan apart: %.3f %.3f", sa, sb);
    }
    // ---- every LFO destination, every shape, sync: finite and sounding
    {
        for (int dest = 0; dest < kDestCount; ++dest)
            for (int shape = 0; shape < morph::kLfoShapeCount; ++shape)
            {
                Params p = d;
                p.lfo[0] = LfoParams{ (uint8_t)shape, 6.0f, (uint8_t)(shape % 3 ? 0 : 5), (uint8_t)(shape % 3),
                                      (uint8_t)dest, 1.0f };
                p.lfo[1] = LfoParams{ (uint8_t)shape, 0.3f, 0, 0, (uint8_t)((dest + 3) % kDestCount), -1.0f };
                Out o = note(p, 48 + dest, 0.9f, 0.5f, 1.0f);
                // (LFO 2 on the tremolo at -100 % may hold it silent for a while: only broken counts there)
                const bool mayMute = (dest + 3) % kDestCount == kDestTremolo || dest == kDestTremolo;
                CHECK(allFinite(o) && peakOf(o.l) < 1.5f && (mayMute || rms(o.l, 0, 0.4f) > 0.001f),
                      "dest %d shape %d: peak %.3f", dest, shape, peakOf(o.l));
            }
    }
    // ---- random patches: never broken, never wild
    {
        srand(3);
        auto u = []() { return (float)(rand() % 10001) / 10000.0f; };
        int bad = 0;
        for (int k = 0; k < 300; ++k)
        {
            Params p;
            p.tine = u(); p.bar = u(); p.beat = u(); p.harmonics = u(); p.ping = u(); p.hardness = u();
            p.felt = u(); p.tune = std::round(u() * 48 - 24); p.fine = u() * 200 - 100;
            p.bloom = u(); p.bloomTime = 0.02f + u() * 8; p.bloomOctave = u();
            p.bark = u(); p.warmth = u(); p.brightness = 400 + u() * 15600; p.velBright = u(); p.keyTrack = u();
            p.drift = u(); p.decay = u(); p.release = 0.01f + u() * 4; p.velToAmp = u(); p.volume = u() * 1.5f;
            p.pan = u() * 2 - 1; p.spread = u();
            for (auto& l : p.lfo)
                l = LfoParams{ (uint8_t)(rand() % morph::kLfoShapeCount), 0.02f + u() * 40, (uint8_t)(rand() % 13),
                               (uint8_t)(rand() % 3), (uint8_t)(rand() % kDestCount), u() * 2 - 1 };
            Out o = note(p, 24 + rand() % 84, u(), 0.3f, 0.5f, (uint32_t)k);
            if (!allFinite(o) || std::max(peakOf(o.l), peakOf(o.r)) > 2.0f)
            {
                if (bad < 3)
                    printf("  random patch %d: finite %d peak %.3f (vol %.2f tine %.2f bar %.2f warm %.2f bark %.2f bloom %.2f)\n", k,
                           allFinite(o), std::max(peakOf(o.l), peakOf(o.r)), p.volume, p.tine, p.bar, p.warmth, p.bark, p.bloom);
                bad++;
            }
        }
        CHECK(bad == 0, "%d random patches broken or wild", bad);
    }
    // ---- the effects: finite, wider, the tape wobbles
    {
        std::vector<uint8_t> mem(ModFx::kMemoryBytes, 0xFF); // not cleared, like the plugin pool
        ModFx fx;
        fx.attach(mem.data());
        Params p = d;
        p.ensemble = 1.0f;
        p.tape = 0.6f;
        Out o = note(p, 60, 0.8f, 2.0f, 2.0f);
        // mono in
        std::vector<float> l(o.l.size()), r(o.l.size());
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.5f * (o.l[i] + o.r[i]);
        for (size_t s = 0; s < l.size(); s += 128)
            fx.process(p, &l[s], &r[s], (int)std::min<size_t>(128, l.size() - s));
        double side = 0, mid = 0;
        bool fin = true;
        for (size_t i = 0; i < l.size(); ++i)
        {
            fin = fin && std::isfinite(l[i]) && std::isfinite(r[i]);
            side += (l[i] - r[i]) * (l[i] - r[i]);
            mid += (l[i] + r[i]) * (l[i] + r[i]);
        }
        printf("ensemble on a mono note: side/mid %.3f\n", std::sqrt(side / mid));
        CHECK(fin, "the effects broke");
        CHECK(std::sqrt(side / mid) > 0.08, "the ensemble is not wide");
        CHECK(peakOf(l) < 1.2f, "the effects too loud %.3f", peakOf(l));
        // off: untouched
        Params q = d;
        q.tape = 0.0f;
        q.ensemble = 0.0f;
        std::vector<float> a(256, 0.25f), b(256, -0.25f);
        fx.process(q, a.data(), b.data(), 256);
        CHECK(a[100] == 0.25f && b[100] == -0.25f, "tape and ensemble off still change the sound");
    }
    // ---- a chord through everything stays under the ceiling
    {
        Params p = d;
        std::vector<uint8_t> mem(ModFx::kMemoryBytes);
        ModFx fx;
        fx.attach(mem.data());
        Voice v[6];
        const int chord[6] = { 48, 55, 60, 64, 67, 71 };
        for (int k = 0; k < 6; ++k)
        {
            v[k].init(k + 1);
            v[k].noteOn(p, (float)chord[k], 1.0f);
        }
        float pk = 0;
        for (int b = 0; b < 44100 * 2 / 128; ++b)
        {
            float L[128] = {}, R[128] = {};
            for (auto& x : v)
                x.render(p, 0, 120, L, R, 128);
            fx.process(p, L, R, 128);
            for (int i = 0; i < 128; ++i)
                pk = std::max(pk, std::max(std::fabs(L[i]), std::fabs(R[i])));
        }
        printf("six-note chord at full velocity: peak %.3f\n", pk);
        CHECK(pk < 1.3f && pk > 0.3f, "chord peak %.3f", pk);
    }
    // ---- cost: 8 voices with the effects, against real time (on the computer: a rough guide)
    {
        Params p = d;
        p.bloom = 0.6f;
        std::vector<uint8_t> mem(ModFx::kMemoryBytes);
        ModFx fx;
        fx.attach(mem.data());
        Voice v[8];
        for (int k = 0; k < 8; ++k)
        {
            v[k].init(k + 1);
            v[k].noteOn(p, 48.0f + k * 3, 0.8f);
        }
        const auto t0 = std::chrono::steady_clock::now();
        const int blocks = 44100 * 10 / 128;
        float sink = 0;
        for (int b = 0; b < blocks; ++b)
        {
            float L[128] = {}, R[128] = {};
            for (auto& x : v)
                x.render(p, 0, 120, L, R, 128);
            fx.process(p, L, R, 128);
            sink += L[5];
        }
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        printf("8 voices + tape/ensemble, 10 s of sound: %.3f s on this computer (%.0fx real time)%s\n", sec, 10.0 / sec,
               sink == 12345.0f ? "" : "");
    }

    printf(failures ? "MONKEE P TESTS FAILED (%d)\n" : "MONKEE P TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
