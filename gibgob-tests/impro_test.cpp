// Impro: musical lines over chords
#include "gibgob/Impro.h"
#include <stdio.h>
#include <string.h>

using namespace gibgob;
static int fails = 0;
#define CHECK(c)                                                    \
    do                                                              \
    {                                                               \
        if (!(c))                                                   \
        {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            fails++;                                                \
        }                                                           \
    } while (0)

static const char* kNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

// Am F C G, a bar each (4 bars = 64 steps)
static int chords(Note* h)
{
    static const int kCh[4][3] = { { 57, 60, 64 }, { 53, 57, 60 }, { 48, 52, 55 }, { 55, 59, 62 } };
    int n = 0;
    for (int bar = 0; bar < 4; bar++)
        for (int k = 0; k < 3; k++)
        {
            Note x{};
            x.start = (uint16_t)(bar * 16 * kTicksPerStep);
            x.length = (uint16_t)(16 * kTicksPerStep);
            x.pitch = (uint8_t)kCh[bar][k];
            x.velocity = 90;
            h[n++] = x;
        }
    return n;
}

int main()
{
    Note h[16];
    const int hn = chords(h);
    CHECK(impro::keyOf(h, hn) == 0x0AB5); // C major / A minor

    static Note out[600];
    for (int style = 0; style < impro::kStyleCount; style++)
    {
        int strongOn = 0, strongChord = 0, inKey = 0, total = 0;
        for (uint32_t seed = 1; seed <= 40; seed++)
        {
            impro::Options o;
            o.style = (uint8_t)style;
            o.density = (uint8_t)(1 + seed % 10);
            const int n = impro::improvise(h, hn, 64, o, seed * 2654435761u, out, 600);
            CHECK(n > 0);
            for (int i = 0; i < n; i++)
            {
                CHECK(out[i].start + out[i].length <= 64 * kTicksPerStep);
                CHECK(i == 0 || out[i].start > out[i - 1].start);
                CHECK(out[i].pitch > 60); // above the chords
                const int bar = out[i].start / (16 * kTicksPerStep);
                uint16_t chord = 0;
                for (int k = 0; k < hn; k++)
                    if (h[k].start / (16 * kTicksPerStep) == bar)
                        chord |= (uint16_t)(1u << (h[k].pitch % 12));
                if (out[i].start % (4 * kTicksPerStep) == 0)
                {
                    strongOn++;
                    strongChord += (chord >> (out[i].pitch % 12)) & 1;
                }
                inKey += (0x0AB5 >> (out[i].pitch % 12)) & 1;
                total++;
            }
        }
        printf("%-14s notes %4d  on-beat chord tones %3d%%  in key %3d%%\n", impro::kStyleNames[style], total,
               strongChord * 100 / (strongOn ? strongOn : 1), inKey * 100 / (total ? total : 1));
        CHECK(strongChord * 100 >= strongOn * 85);
        CHECK(inKey * 100 >= total * (style == impro::kLick ? 85 : 98));
    }
    // another seed, another take
    {
        impro::Options o;
        static Note b[600];
        const int n1 = impro::improvise(h, hn, 64, o, 11, out, 600);
        const int n2 = impro::improvise(h, hn, 64, o, 12, b, 600);
        CHECK(n1 != n2 || memcmp(out, b, sizeof(Note) * n1) != 0);
        // the same seed: the same take
        const int n3 = impro::improvise(h, hn, 64, o, 11, b, 600);
        CHECK(n1 == n3 && memcmp(out, b, sizeof(Note) * n1) == 0);
    }
    // a riff: its first bar's rhythm comes back in the second
    {
        impro::Options o;
        o.style = impro::kRiff;
        o.density = 6;
        int same = 0;
        for (uint32_t seed = 1; seed <= 20; seed++)
        {
            const int n = impro::improvise(h, hn, 64, o, seed * 7919u, out, 600);
            uint16_t bar1 = 0, bar2 = 0;
            for (int i = 0; i < n; i++)
            {
                const int s = out[i].start / kTicksPerStep;
                if (s < 16)
                    bar1 |= (uint16_t)(1u << s);
                else if (s < 32)
                    bar2 |= (uint16_t)(1u << (s - 16));
            }
            same += bar1 == bar2 || __builtin_popcount(bar1 ^ bar2) <= 3;
        }
        CHECK(same >= 14);
    }
    // no chords at all: still a line (A minor); a long track: the take comes round
    {
        impro::Options o;
        const int n = impro::improvise(nullptr, 0, 16, o, 5, out, 600);
        CHECK(n > 0);
        const int n2 = impro::improvise(h, hn, 128 * 4 + 64, o, 5, out, 600);
        CHECK(n2 > 0 && out[n2 - 1].start >= 300 * kTicksPerStep);
    }
    // a take to look at
    {
        impro::Options o;
        o.style = impro::kLick;
        o.density = 6;
        const int n = impro::improvise(h, hn, 32, o, 1234, out, 600);
        printf("lick over Am F:");
        for (int i = 0; i < n; i++)
            printf(" %d:%s%d", out[i].start / kTicksPerStep, kNames[out[i].pitch % 12], out[i].pitch / 12 - 1);
        printf("\n");
    }
    if (fails == 0)
        printf("impro_test: all passed\n");
    return fails ? 1 : 0;
}
