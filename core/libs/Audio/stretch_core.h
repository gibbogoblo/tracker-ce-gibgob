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
// Three ways (algo):
//   Smooth  the above (WSOLA grains), the cleanest
//   Werp    the sample cut into segments of a fixed musical length (1/32, 1/16 or 1/8: segSrc frames
//           of the sample), each started on its own place in the tempo, like Elektron's Werp machine
//           (made from its description: Elektron's code is not public). Each segment plays at the
//           note's pitch: Forward (plays on until the next segment), Forward loop (its own frames
//           again and again), Reverse, Reverse loop. A short fade-out before each seam; every
//           segment starts at full level (hits stay sharp).
//   Jungle  the classic cyclic sampler stretch (Akai S-series style, the sound of the 90s jungle and
//           hardcore breaks): one read head jumps to the timeline every cycle (cycle frames, no
//           search for a good place), with a short crossfade, so the cycle repeats (slower) or skips
//           (faster): the metallic, stuttery, phasey sound.
//
// No hardware here (gibgob-tests/stretch_test.cpp).

#ifndef STRETCH_CORE_H_
#define STRETCH_CORE_H_

#include <stdint.h>
#include <limits.h>
#include <math.h>

enum StretchAlgo : uint8_t
{
    kStretchSmooth = 0,
    kStretchWerp,
    kStretchJungle,
    kStretchAlgoCount
};
enum StretchSegMode : uint8_t
{
    kSegForward = 0,
    kSegForwardLoop,
    kSegReverse,
    kSegReverseLoop,
    kSegModeCount
};

// Werp's settings in one byte (a Stretch sample's granular window field): bits 0-1 the segment
// (0 = 1/16, the default, 1 = 1/8, 2 = 1/32), bits 2-3 its mode (StretchSegMode)
inline uint8_t werpSegSize(uint8_t packed)
{
    const uint8_t v = packed & 3;
    return v > 2 ? 1 : v;
}
inline uint8_t werpSegMode(uint8_t packed)
{
    return (uint8_t)((packed >> 2) & 3);
}
inline uint8_t werpPack(uint8_t size, uint8_t mode)
{
    return (uint8_t)((size > 2 ? 1 : size) | ((mode & 3) << 2));
}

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
    uint8_t algo;         // StretchAlgo
    uint8_t segMode;      // Werp: StretchSegMode
    float segSrc;         // Werp: a segment's frames in the sample
    uint32_t fade;        // Werp / Jungle: the seams' fade (frames)
    uint32_t cycles;      // Jungle: cycles started (the first is not faded in)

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
        algo = kStretchSmooth;
        segMode = kSegForward;
        segSrc = 0;
        fade = 0;
        cycles = 0;
    }

    // Werp: segments of segFrames of the sample (mode: StretchSegMode)
    void startWerp(const int16_t* d, uint32_t from, uint32_t to, float segFrames, uint8_t mode)
    {
        start(d, from, to, 64);
        algo = kStretchWerp;
        segMode = mode < kSegModeCount ? mode : kSegForward;
        segSrc = segFrames < 32.0f ? 32.0f : segFrames;
        fade = 48; // ~1 ms
        age[0] = 0;
    }

    // Jungle: a cycle of cycleFrames (output), crossfaded over about 2 ms
    void startJungle(const int16_t* d, uint32_t from, uint32_t to, uint32_t cycleFrames)
    {
        start(d, from, to, cycleFrames);
        algo = kStretchJungle;
        fade = grain / 4 < 96 ? grain / 4 : 96;
        fade = fade < 8 ? 8 : fade;
        age[0] = 0;
        age[1] = grain; // the other head: idle
    }

    // the sample at r (frames), 0 outside what plays
    inline float at(float r) const
    {
        if (!(r >= (float)first && r < (float)(last - 1)))
            return 0.0f;
        const uint32_t k = (uint32_t)r;
        const float f = r - (float)k;
        return (float)data[k] + f * (float)(data[k + 1] - data[k]);
    }

    static inline int16_t toSample(float acc)
    {
        const int32_t v = (int32_t)(acc + (acc >= 0 ? 0.5f : -0.5f));
        return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
    }

    // Werp: where the timeline is says which segment plays and how far into it the output is
    bool renderWerp(int16_t* out, int n, float speed, float pitch)
    {
        const float span = (float)(last - first);
        const float invSpeed = speed > 1e-6f ? 1.0f / speed : 0.0f;
        const float segOut = segSrc * invSpeed; // a segment's output frames at this tempo
        const float invFade = 1.0f / (float)fade;
        const float invSeg = 1.0f / segSrc;
        for (int i = 0; i < n; i++)
        {
            if (done)
            {
                out[i] = 0;
                continue;
            }
            const float pos = timeline - (float)first;
            const uint32_t seg = (uint32_t)(pos * invSeg);
            const float segStart = (float)first + (float)seg * segSrc;
            const float into = (pos - (float)seg * segSrc) * invSpeed; // output frames into the segment
            const float p = pitch > 1e-6f ? pitch : 1e-6f;
            float travel = into * p; // sample frames the head has moved
            const bool loop = segMode == kSegForwardLoop || segMode == kSegReverseLoop;
            const bool wrapped = loop && travel >= segSrc;
            if (wrapped)
                travel -= segSrc * (float)(uint32_t)(travel * invSeg);
            const bool reverse = segMode == kSegReverse || segMode == kSegReverseLoop;
            const float r = reverse ? segStart + segSrc - 1.0f - travel : segStart + travel;
            // fades (output frames): out just before the segment's end and before a loop's seam, so
            // the next start (a hit, often) comes in at full level with no click
            float w = 1.0f;
            const float left = segOut - into;
            if (left < (float)fade)
                w = left * invFade;
            // a loop's seam: forward fades out before it (the restart is the hit); reverse fades in after
            // it (the pass ends on the hit's attack, which stays)
            if (loop && !reverse)
                w = fminf(w, (segSrc - travel) / p * invFade);
            else if (wrapped)
                w = fminf(w, travel / p * invFade);
            w = w < 0.0f ? 0.0f : w;
            out[i] = toSample(w * at(r));
            timeline += speed;
            if (timeline - (float)first >= span)
                done = true;
        }
        return !done;
    }

    // Jungle: head h plays a cycle from where the timeline was when it started; at the cycle's end
    // the other head starts at the timeline and the two crossfade
    bool renderJungle(int16_t* out, int n, float speed, float pitch)
    {
        const float invFade = 1.0f / (float)fade;
        for (int i = 0; i < n; i++)
        {
            if (done)
            {
                out[i] = 0;
                continue;
            }
            // the playing head is 0; a new cycle: 0 hands over to 1 (fading out) and starts again
            if (age[0] >= grain)
            {
                read[1] = read[0];
                age[1] = 0;
                read[0] = timeline;
                age[0] = 0;
                cycles++;
            }
            float acc = 0.0f;
            // the new cycle fades in (not the very first: a hit stays sharp)
            const float w0 = (cycles > 0 && age[0] < fade) ? (float)age[0] * invFade : 1.0f;
            acc += w0 * at(read[0]);
            read[0] += pitch;
            age[0]++;
            if (age[1] < fade)
            {
                acc += (1.0f - (float)age[1] * invFade) * at(read[1]);
                read[1] += pitch;
                age[1]++;
            }
            out[i] = toSample(acc);
            timeline += speed;
            if (timeline >= (float)last)
                done = true;
        }
        return !done;
    }

    // n samples into out; speed: timeline frames per output sample (the tempo), pitch: read frames per
    // output sample (the note). False once the timeline has passed the end (out holds what was left).
    bool render(int16_t* out, int n, float speed, float pitch)
    {
        if (data == nullptr)
            done = true;
        if (algo == kStretchWerp)
            return renderWerp(out, n, speed, pitch);
        if (algo == kStretchJungle)
            return renderJungle(out, n, speed, pitch);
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
