// GibGob OS song record (core/source/gibgob/SongTake): waits for play, records, rings out, trims
#include "gibgob/SongTake.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vector>

using namespace gibgob::songrec;

static int failures = 0;
#define CHECK(c, ...)                                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(c))                                                                                                      \
        {                                                                                                              \
            printf("FAIL line %d: ", __LINE__);                                                                        \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

constexpr int kBlock = 128;

struct Feeder
{
    Take& take;
    int16_t l[kBlock], r[kBlock];
    uint32_t n = 0; // frames fed so far (a running count for the tone)
    // amp 0: silence; decay: the level falls like a reverb tail (per block)
    void feed(int blocks, bool playing, float amp, float decay = 1.0f)
    {
        for (int b = 0; b < blocks; b++)
        {
            for (int i = 0; i < kBlock; i++, n++)
            {
                l[i] = (int16_t)(amp * sinf((float)n * 0.05f));
                r[i] = (int16_t)(-l[i]);
            }
            take.block(l, r, kBlock, playing);
            amp *= decay;
        }
    }
};

int main()
{
    std::vector<int16_t> mem((size_t)kRate * 2 * 60);
    const uint32_t cap = (uint32_t)(mem.size() / 2);

    // armed while stopped: nothing until play, then the song, then the ring-out, trimmed
    {
        Take t;
        t.arm(mem.data(), cap);
        Feeder f{ t };
        f.feed(50, false, 8000); // stopped (the sound of auditioning: not recorded)
        CHECK(t.phase() == Take::Phase::Armed && t.frames() == 0, "waits for play");
        f.feed(345, true, 8000); // ~1 s of song
        CHECK(t.phase() == Take::Phase::Recording && t.frames() == 345u * kBlock, "records the song");
        f.feed(100, false, 8000, 0.93f); // stop: a decaying tail
        f.feed(200, false, 0);           // then silence
        CHECK(t.phase() == Take::Phase::Done, "ends after the ring-out");
        const uint32_t song = 345u * kBlock;
        printf("take: %u frames (song %u, tail %u)\n", t.frames(), song, t.frames() - song);
        CHECK(t.frames() > song + 10 * kBlock, "kept the tail");
        CHECK(t.frames() < song + (uint32_t)kRate, "trimmed the silence");
        // the left/right are kept apart, interleaved
        CHECK(t.data()[2 * 100] == -t.data()[2 * 100 + 1], "stereo interleaved");
    }
    // armed during play: waits for the next play
    {
        Take t;
        t.arm(mem.data(), cap);
        Feeder f{ t };
        f.feed(20, true, 8000);
        CHECK(t.phase() == Take::Phase::Armed, "armed mid-play waits");
        f.feed(5, false, 8000);
        f.feed(10, true, 8000);
        CHECK(t.phase() == Take::Phase::Recording && t.frames() == 10u * kBlock, "starts on the next play");
    }
    // stopped dead (no tail): the take ends right at the stop
    {
        Take t;
        t.arm(mem.data(), cap);
        Feeder f{ t };
        f.feed(1, false, 0);
        f.feed(40, true, 8000);
        f.feed(400, false, 0);
        CHECK(t.phase() == Take::Phase::Done && t.frames() <= 40u * kBlock + Take::kKeepAfterSound, "no tail: %u", t.frames());
    }
    // an endless drone after the stop: the tail is capped
    {
        Take t;
        t.arm(mem.data(), cap);
        Feeder f{ t };
        f.feed(1, false, 0);
        f.feed(40, true, 8000);
        f.feed((int)(Take::kMaxTailFrames / kBlock) + 50, false, 8000);
        CHECK(t.phase() == Take::Phase::Done, "drone: done");
        CHECK(t.frames() <= 40u * kBlock + Take::kMaxTailFrames + kBlock, "drone: capped %u", t.frames());
    }
    // the memory runs out: the take ends there, flagged
    {
        Take t;
        t.arm(mem.data(), 1000);
        Feeder f{ t };
        f.feed(1, false, 0);
        f.feed(20, true, 8000);
        CHECK(t.phase() == Take::Phase::Done && t.full() && t.frames() == 1000, "full: %u", t.frames());
    }
    // play again during the ring-out: the take ends there
    {
        Take t;
        t.arm(mem.data(), cap);
        Feeder f{ t };
        f.feed(1, false, 0);
        f.feed(40, true, 8000);
        f.feed(10, false, 8000);
        f.feed(1, true, 8000);
        CHECK(t.phase() == Take::Phase::Done && t.frames() <= 50u * kBlock, "replay ends it");
    }
    // cancel / no buffer
    {
        Take t;
        t.arm(nullptr, 0);
        CHECK(t.phase() == Take::Phase::Off, "no room: not armed");
        t.arm(mem.data(), cap);
        t.cancel();
        Feeder f{ t };
        f.feed(10, true, 8000);
        CHECK(t.phase() == Take::Phase::Off && t.frames() == 0, "cancelled");
    }
    // the WAV header
    {
        uint8_t h[44];
        wavHeader(h, 1000);
        CHECK(memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVEfmt ", 8) == 0 && memcmp(h + 36, "data", 4) == 0, "tags");
        const uint32_t size = h[40] | h[41] << 8 | h[42] << 16 | (uint32_t)h[43] << 24;
        const uint32_t riff = h[4] | h[5] << 8 | h[6] << 16 | (uint32_t)h[7] << 24;
        const uint32_t rate = h[24] | h[25] << 8 | h[26] << 16 | (uint32_t)h[27] << 24;
        CHECK(size == 4000 && riff == 4036 && rate == 44100 && h[22] == 2 && h[34] == 16, "sizes");
    }

    if (failures)
    {
        printf("songtake_test: %d FAILED\n", failures);
        return 1;
    }
    printf("songtake_test: all passed\n");
    return 0;
}
