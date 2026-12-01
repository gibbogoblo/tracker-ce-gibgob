// GibGob OS: the Stretch play mode's core (libs/Audio/stretch_core.h): the tempo sets how long the
// sample lasts, the note its pitch; the level stays steady (no grain flutter).
#include "stretch_core.h"
#include <cmath>
#include <cstdio>
#include <vector>
#include <algorithm>
#include <cstdlib>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

// the pitch by autocorrelation (the grains' seams don't fool it like counting zero crossings would)
static double freqOf(const std::vector<int16_t>& x, size_t from, size_t to)
{
    double best = -1;
    int bestLag = 0;
    std::vector<double> r(400, 0);
    for (int lag = 20; lag < 400; lag++)
    {
        double num = 0, d0 = 0, d1 = 0;
        for (size_t i = from; i + lag < to && i < from + 8000; i++)
        {
            num += (double)x[i] * x[i + lag];
            d0 += (double)x[i] * x[i];
            d1 += (double)x[i + lag] * x[i + lag];
        }
        r[lag] = num / sqrt(d0 * d1 + 1);
        if (r[lag] > best && lag > 25 && r[lag] > r[lag - 1])
        {
            best = r[lag];
            bestLag = lag;
        }
        if (best > 0.9 && r[lag] < best - 0.2)
            break; // the first strong peak
    }
    const double a = r[bestLag - 1], b = r[bestLag], c = r[bestLag + 1];
    const double shift = (a - 2 * b + c) != 0 ? 0.5 * (a - c) / (a - 2 * b + c) : 0;
    return 44100.0 / (bestLag + shift);
}

// the level in 10 ms windows: how much it wobbles (max / min)
static double wobble(const std::vector<int16_t>& x, size_t from, size_t to)
{
    double lo = 1e9, hi = 0;
    for (size_t w = from; w + 441 <= to; w += 441)
    {
        double e = 0;
        for (size_t i = w; i < w + 441; i++)
            e += (double)x[i] * x[i];
        e = sqrt(e / 441);
        lo = fmin(lo, e);
        hi = fmax(hi, e);
    }
    return hi / fmax(lo, 1);
}

static std::vector<int16_t> run(const std::vector<int16_t>& src, float speed, float pitch, uint32_t grain)
{
    StretchCore c;
    c.start(src.data(), 0, (uint32_t)src.size(), grain);
    std::vector<int16_t> out;
    int16_t buf[128];
    for (int guard = 0; guard < 100000; guard++)
    {
        const bool more = c.render(buf, 128, speed, pitch);
        out.insert(out.end(), buf, buf + 128);
        if (!more)
            break;
    }
    return out;
}

static std::vector<int16_t> runAlgo(const std::vector<int16_t>& src, int algo, float speed, float pitch, float seg,
                                    uint8_t mode = kSegForward)
{
    StretchCore c;
    if (algo == kStretchWerp)
        c.startWerp(src.data(), 0, (uint32_t)src.size(), seg, mode);
    else
        c.startJungle(src.data(), 0, (uint32_t)src.size(), (uint32_t)seg);
    std::vector<int16_t> out;
    int16_t buf[128];
    for (int guard = 0; guard < 100000; guard++)
    {
        const bool more = c.render(buf, 128, speed, pitch);
        out.insert(out.end(), buf, buf + 128);
        if (!more)
            break;
    }
    return out;
}

int main()
{
    // one second of a 440 Hz tone
    std::vector<int16_t> src(44100);
    for (size_t i = 0; i < src.size(); i++)
        src[i] = (int16_t)(12000 * sin(2 * M_PI * 440 * i / 44100.0));

    // half speed: twice as long, the same pitch, a steady level
    std::vector<int16_t> slow = run(src, 0.5f, 1.0f, 2048);
    printf("half speed: %.2f s, %.0f Hz, level wobble %.3f\n", slow.size() / 44100.0, freqOf(slow, 4410, slow.size() - 4410),
           wobble(slow, 4410, slow.size() - 4410));
    CHECK(fabs(slow.size() / 44100.0 - 2.0) < 0.01);
    CHECK(fabs(freqOf(slow, 4410, slow.size() - 4410) - 440) < 5);
    CHECK(wobble(slow, 4410, slow.size() - 4410) < 1.35);

    // double speed: half as long
    std::vector<int16_t> fast = run(src, 2.0f, 1.0f, 2048);
    printf("double speed: %.2f s, %.0f Hz, level wobble %.3f\n", fast.size() / 44100.0, freqOf(fast, 2205, fast.size() - 2205), wobble(fast, 2205, fast.size() - 2205));
    CHECK(fabs(fast.size() / 44100.0 - 0.5) < 0.01);
    CHECK(fabs(freqOf(fast, 2205, fast.size() - 2205) - 440) < 5);

    // an octave up at the sample's own speed: the same length, twice the pitch
    std::vector<int16_t> up = run(src, 1.0f, 2.0f, 2048);
    printf("octave up: %.2f s, %.0f Hz\n", up.size() / 44100.0, freqOf(up, 4410, up.size() - 4410));
    CHECK(fabs(up.size() / 44100.0 - 1.0) < 0.01);
    CHECK(fabs(freqOf(up, 4410, up.size() - 4410) - 880) < 10);

    // a hit's attack stays sharp: the first sample of a click is there at once
    std::vector<int16_t> click(4410, 0);
    for (int i = 0; i < 200; i++)
        click[i] = (int16_t)(20000 * exp(-i / 40.0));
    std::vector<int16_t> c = run(click, 0.5f, 1.0f, 1024);
    CHECK(c[0] > 15000);

    // an empty range plays nothing and ends
    StretchCore e;
    e.start(src.data(), 100, 100, 2048);
    int16_t b[128];
    CHECK(!e.render(b, 128, 1, 1) && b[0] == 0);

    // Werp: the same length and pitch rules; each segment lands on its place in the tempo
    {
        std::vector<int16_t> w = runAlgo(src, kStretchWerp, 0.5f, 1.0f, 5512.5f); // 1/16 at 120 BPM
        printf("werp half speed: %.2f s, %.0f Hz\n", w.size() / 44100.0, freqOf(w, 4410, 15000));
        CHECK(fabs(w.size() / 44100.0 - 2.0) < 0.01);
        CHECK(fabs(freqOf(w, 4410, 15000) - 440) < 8);
        // clicks at every segment's start: at half speed they come every 11025 output frames
        std::vector<int16_t> clicks(44100, 0);
        for (int k = 0; k < 8; k++)
            for (int i = 0; i < 30; i++)
                clicks[(size_t)(k * 5512.5) + i] = (int16_t)(20000 * exp(-i / 6.0));
        for (uint8_t mode = 0; mode < kSegModeCount; mode++)
        {
            std::vector<int16_t> o = runAlgo(clicks, kStretchWerp, 0.5f, 1.0f, 5512.5f, mode);
            int hits = 0;
            for (int k = 1; k < 7; k++)
            {
                // forward: the click right after the segment's start; reverse: at its end
                const size_t at = mode < kSegReverse ? (size_t)(k * 11025) + 60 : (size_t)(k * 11025) + 5480;
                int peak = 0;
                for (size_t i = at - 60; i < at + 40 && i < o.size(); i++)
                    peak = std::max(peak, (int)abs(o[i]));
                hits += peak > 4000;
            }
            printf("werp mode %d: %d of 6 segments on time\n", mode, hits);
            CHECK(hits == 6);
        }
        // loop: a slowed segment plays its own frames again (its click twice)
        std::vector<int16_t> lp = runAlgo(clicks, kStretchWerp, 0.5f, 1.0f, 5512.5f, kSegForwardLoop);
        int peak2 = 0;
        for (size_t i = 11025 + 5512 - 10; i < 11025 + 5512 + 80; i++)
            peak2 = std::max(peak2, (int)abs(lp[i]));
        CHECK(peak2 > 4000);
    }
    // Jungle: the right length and pitch, a sharp first hit
    {
        std::vector<int16_t> j = runAlgo(src, kStretchJungle, 0.5f, 1.0f, 1764); // 40 ms cycles
        printf("jungle half speed: %.2f s, %.0f Hz\n", j.size() / 44100.0, freqOf(j, 4410, j.size() - 4410));
        CHECK(fabs(j.size() / 44100.0 - 2.0) < 0.01);
        CHECK(fabs(freqOf(j, 4410, j.size() - 4410) - 440) < 8);
        std::vector<int16_t> jf = runAlgo(src, kStretchJungle, 2.0f, 1.0f, 1764);
        CHECK(fabs(jf.size() / 44100.0 - 0.5) < 0.01);
        std::vector<int16_t> jc = runAlgo(click, kStretchJungle, 0.5f, 1.0f, 1764);
        CHECK(jc[0] > 15000);
        // no jumps bigger than the tone's own steps (the crossfades work)
        int jump = 0;
        for (size_t i = 1; i < j.size() - 200; i++)
            jump = std::max(jump, abs(j[i] - j[i - 1]));
        printf("jungle biggest step %d\n", jump);
        CHECK(jump < 2500);
    }

    printf(failures ? "stretch_test: %d FAILED\n" : "stretch_test: all passed\n", failures);
    return failures != 0;
}
