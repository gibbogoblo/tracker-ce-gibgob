// GibGob OS: the Stretch play mode's core (AudioPlayMemory::playStretch / updateStretch).
//
// A time-stretch by overlapping grains: a timeline moves through the sample at the tempo's speed
// (the whole sample lasts the stretch length in steps), and two read heads play grains from it at
// the note's own speed (so the pitch is the note's, whatever the tempo). Each head starts again at
// the timeline every grain; the heads are half a grain apart and fade in and out on triangles, which
// add up to exactly one. The first grain starts at its loudest, so a hit's attack stays sharp.
// When a head starts again it looks around the timeline (a quarter grain, at most 512 frames) for
// the place whose waveform best goes on from what the other head plays (WSOLA): without that, a
// steady tone's phase jumps at every new grain and its pitch smears. The search runs on the guide
// (a stereo sample's left channel) so both channels jump alike.
//
// No hardware here (gibgob-tests/stretch_test.cpp).

#ifndef STRETCH_CORE_H_
#define STRETCH_CORE_H_

#include <stdint.h>
#include <limits.h>

struct StretchCore
{
    // (no initial values: it lives in zeroed memory on the Mini; start() sets everything)
    const int16_t* data;  // the sample
    const int16_t* guide; // where the grain starts are matched (the left channel)
    uint32_t first, last; // its frames that play: [first, last)
    float timeline;       // where in the sample the stretch is (frames)
    uint32_t grain;       // frames
    float read[2];        // each head's read position
    uint32_t age[2];      // and how far into its grain
    bool done;            // (zeroed: false, but data is null until start)

    // grain: frames (at least 64); the first head is at its grain's middle (its loudest)
    void start(const int16_t* d, uint32_t from, uint32_t to, uint32_t grainFrames, const int16_t* guideData = nullptr)
    {
        data = d;
        guide = guideData != nullptr ? guideData : d;
        first = from;
        last = to > from ? to : from;
        grain = grainFrames < 64 ? 64 : grainFrames;
        timeline = (float)first;
        read[0] = read[1] = (float)first;
        age[0] = grain / 2;
        age[1] = 0;
        done = last <= first || data == nullptr;
    }

    // n samples into out; speed: timeline frames per output sample (the tempo), pitch: read frames per
    // output sample (the note). False once the timeline has passed the end (out holds what was left).
    bool render(int16_t* out, int n, float speed, float pitch)
    {
        const uint32_t half = grain / 2;
        const float inv = 1.0f / (float)half;
        for (int i = 0; i < n; i++)
        {
            if (done || data == nullptr)
            {
                out[i] = 0;
                continue;
            }
            float acc = 0;
            for (int h = 0; h < 2; h++)
            {
                if (age[h] >= grain)
                {
                    age[h] = 0;
                    read[h] = bestStart(timeline, read[1 - h], pitch);
                }
                // triangle: 0 at the grain's ends, 1 in its middle
                const float w = age[h] < half ? (float)age[h] * inv : (float)(grain - age[h]) * inv;
                const float r = read[h];
                if (r >= (float)first && r < (float)(last - 1))
                {
                    const uint32_t k = (uint32_t)r;
                    const float f = r - (float)k;
                    const float s = (float)data[k] + f * (float)(data[k + 1] - data[k]);
                    acc += w * s;
                }
                read[h] += pitch;
                age[h]++;
            }
            const int32_t v = (int32_t)(acc + (acc >= 0 ? 0.5f : -0.5f));
            out[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            timeline += speed;
            if (timeline >= (float)last)
                done = true;
        }
        return !done;
    }

    // where near `around` the waveform best goes on from `other` (the other head's read position)
    float bestStart(float around, float other, float pitch) const
    {
        constexpr int kMatch = 48; // compared samples (every pitch-th frame)
        int range = (int)(grain / 4);
        range = range > 512 ? 512 : range;
        const float step = pitch < 0.25f ? 0.25f : pitch;
        // the compared frames have to be inside the sample
        const float span = step * (float)kMatch;
        if (other < (float)first || other + span >= (float)last - 1)
            return around;
        float lo = around - (float)range, hi = around + (float)range;
        if (lo < (float)first)
            lo = (float)first;
        if (hi + span >= (float)last - 1)
            hi = (float)last - 2 - span;
        if (hi < lo)
            return around;
        int32_t ref[kMatch];
        for (int i = 0; i < kMatch; i++)
            ref[i] = guide[(uint32_t)(other + (float)i * step)];
        float best = around < lo ? lo : (around > hi ? hi : around);
        int64_t bestScore = INT64_MIN;
        // every fourth frame, then the three on each side of the best
        for (int pass = 0; pass < 2; pass++)
        {
            const float from = pass == 0 ? lo : (best - 3 < lo ? lo : best - 3);
            const float to = pass == 0 ? hi : (best + 3 > hi ? hi : best + 3);
            const float stride = pass == 0 ? 4.0f : 1.0f;
            for (float c = from; c <= to; c += stride)
            {
                int64_t score = 0;
                for (int i = 0; i < kMatch; i++)
                    score += (int64_t)ref[i] * guide[(uint32_t)(c + (float)i * step)];
                if (score > bestScore)
                {
                    bestScore = score;
                    best = c;
                }
            }
        }
        return best;
    }
};

#endif
