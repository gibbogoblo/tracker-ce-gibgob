// GibGob OS automation lanes (see Automation.h)

#include "gibgob/Automation.h"
#include <math.h>
#include <string.h>

#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif
#ifndef __NOINIT
#define __NOINIT(x)
#endif

namespace gibgob
{
namespace automation
{

void (*g_apply)(int part, int paramId, float value) = nullptr;
void (*g_clearPart)(int part) = nullptr;
int (*g_trackPart)(int track) = nullptr;

namespace
{

static constexpr int kTracks = 8;
static constexpr int kTicksPerStep = 48;
static constexpr int kEvalEvery = 3; // micro steps between updates (16 a step)

struct PlayCache
{
    uint32_t gen;
    uint8_t pattern;
    int8_t part;
    uint8_t n;
    uint8_t valid;
    int16_t lane[kMaxLanesPerTrack];
    uint16_t param[kMaxLanesPerTrack];
    int16_t last[kMaxLanesPerTrack]; // the value sent (x 4096), -1: none
};

__NOINIT(EXTERNAL_RAM) Lane s_pool[kPoolSize];
__NOINIT(EXTERNAL_RAM) PlayCache s_play[kTracks];
bool s_inited = false;
bool s_dirty = false;
volatile uint32_t s_gen = 1;

void ensureInit()
{
    if (s_inited)
        return;
    s_inited = true;
    memset(s_pool, 0, sizeof(s_pool));
    memset(s_play, 0, sizeof(s_play));
}

bool validIdx(int idx)
{
    ensureInit();
    return idx >= 0 && idx < kPoolSize && s_pool[idx].pattern != 0;
}

void changed()
{
    s_dirty = true;
    s_gen = s_gen + 1;
}

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

// ---- lanes ----

int laneCount(int pattern, int track)
{
    ensureInit();
    int n = 0;
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern != 0 && s_pool[i].pattern == pattern && s_pool[i].track == track)
            n++;
    }
    return n;
}

int laneAt(int pattern, int track, int which)
{
    ensureInit();
    if (pattern <= 0)
        return -1;
    int n = 0;
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern == pattern && s_pool[i].track == track)
        {
            if (n == which)
                return i;
            n++;
        }
    }
    return -1;
}

int findLane(int pattern, int track, int paramId)
{
    ensureInit();
    if (pattern <= 0)
        return -1;
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern == pattern && s_pool[i].track == track && s_pool[i].paramId == paramId)
            return i;
    }
    return -1;
}

const Lane* lane(int idx)
{
    return validIdx(idx) ? &s_pool[idx] : nullptr;
}

int addLane(int pattern, int track, int paramId)
{
    ensureInit();
    if (pattern <= 0 || pattern > 255 || track < 0 || track >= kTracks || paramId < 0)
        return -1;
    const int have = findLane(pattern, track, paramId);
    if (have >= 0)
        return have;
    if (laneCount(pattern, track) >= kMaxLanesPerTrack)
        return -1;
    // the free slot after the track's last lane keeps the order they were made in; any free one does
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern != 0)
            continue;
        memset(&s_pool[i], 0, sizeof(Lane));
        s_pool[i].pattern = (uint8_t)pattern;
        s_pool[i].track = (uint8_t)track;
        s_pool[i].paramId = (uint16_t)paramId;
        // a lane made later must come later: move it behind the track's others if needed
        int last = -1;
        for (int j = 0; j < kPoolSize; j++)
        {
            if (j != i && s_pool[j].pattern == pattern && s_pool[j].track == track)
                last = j;
        }
        if (last > i)
        {
            // rotate [i .. last] left by one so the new lane lands at `last`
            Lane tmp = s_pool[i];
            memmove(&s_pool[i], &s_pool[i + 1], sizeof(Lane) * (size_t)(last - i));
            s_pool[last] = tmp;
            changed();
            return last;
        }
        changed();
        return i;
    }
    return -1;
}

void removeLane(int idx)
{
    if (!validIdx(idx))
        return;
    memset(&s_pool[idx], 0, sizeof(Lane));
    changed();
}

void setLaneParam(int idx, int paramId)
{
    if (!validIdx(idx) || paramId < 0)
        return;
    s_pool[idx].paramId = (uint16_t)paramId;
    changed();
}

void clearPattern(int pattern)
{
    ensureInit();
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern != 0 && s_pool[i].pattern == pattern)
            memset(&s_pool[i], 0, sizeof(Lane));
    }
    changed();
}

void clearTrack(int pattern, int track)
{
    ensureInit();
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern != 0 && s_pool[i].pattern == pattern && s_pool[i].track == track)
            memset(&s_pool[i], 0, sizeof(Lane));
    }
    changed();
}

void copyPattern(int from, int to)
{
    ensureInit();
    if (from <= 0 || to <= 0 || from == to)
        return;
    clearPattern(to);
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern != from)
            continue;
        for (int j = 0; j < kPoolSize; j++)
        {
            if (s_pool[j].pattern == 0)
            {
                s_pool[j] = s_pool[i];
                s_pool[j].pattern = (uint8_t)to;
                break;
            }
        }
    }
    changed();
}

// ---- keyframes ----

int findKey(int idx, int step)
{
    if (!validIdx(idx))
        return -1;
    const Lane& l = s_pool[idx];
    for (int k = 0; k < l.count; k++)
    {
        if (l.keys[k].step == step)
            return k;
    }
    return -1;
}

bool setKey(int idx, int step, int value)
{
    if (!validIdx(idx) || step < 0 || step > 127)
        return false;
    Lane& l = s_pool[idx];
    value = clampi(value, 0, 255);
    const int have = findKey(idx, step);
    if (have >= 0)
    {
        l.keys[have].value = (uint8_t)value;
        changed();
        return true;
    }
    if (l.count >= kMaxKeys)
        return false;
    int at = 0;
    while (at < l.count && l.keys[at].step < step)
        at++;
    // a keyframe dropped on a slope splits it: both halves keep its curve
    const int8_t curve = (at > 0 && at < l.count) ? l.keys[at - 1].curve : 0;
    memmove(&l.keys[at + 1], &l.keys[at], sizeof(Key) * (size_t)(l.count - at));
    l.keys[at].step = (uint8_t)step;
    l.keys[at].value = (uint8_t)value;
    l.keys[at].curve = curve;
    l.keys[at].pad = 0;
    l.count++;
    changed();
    return true;
}

void removeKey(int idx, int step)
{
    const int k = findKey(idx, step);
    if (k < 0)
        return;
    Lane& l = s_pool[idx];
    memmove(&l.keys[k], &l.keys[k + 1], sizeof(Key) * (size_t)(l.count - k - 1));
    l.count--;
    changed();
}

int segmentAt(int idx, int step)
{
    if (!validIdx(idx))
        return -1;
    const Lane& l = s_pool[idx];
    for (int k = 0; k + 1 < l.count; k++)
    {
        if (step > l.keys[k].step && step < l.keys[k + 1].step)
            return k;
    }
    return -1;
}

void setCurve(int idx, int segment, int curve)
{
    if (!validIdx(idx))
        return;
    Lane& l = s_pool[idx];
    if (segment < 0 || segment + 1 >= l.count)
        return;
    l.keys[segment].curve = (int8_t)clampi(curve, -kCurveMax, kCurveMax);
    changed();
}

float shape(float a, float b, int curve, float t)
{
    if (t <= 0.0f)
        return a;
    if (t >= 1.0f)
        return b;
    if (curve != 0 && a != b)
    {
        // + bulges the slope up, - sags it: for a rising slope that is an early rise (t^e, e < 1),
        // for a falling one a late fall (e > 1). +-100 = e of 1/8 or 8.
        float c = (float)curve / 33.3f;
        if (b > a)
            c = -c;
        t = powf(t, exp2f(c));
    }
    return a + (b - a) * t;
}

float evaluate(const Lane& l, float stepPos, float base)
{
    if (l.count == 0)
        return base;
    const Key* k = l.keys;
    if (stepPos <= k[0].step)
        return k[0].value / 255.0f;
    const int n = l.count < kMaxKeys ? l.count : kMaxKeys;
    if (stepPos >= k[n - 1].step)
        return k[n - 1].value / 255.0f;
    for (int i = 0; i + 1 < n; i++)
    {
        if (stepPos < k[i + 1].step)
        {
            const float t = (stepPos - k[i].step) / (float)(k[i + 1].step - k[i].step);
            return shape(k[i].value / 255.0f, k[i + 1].value / 255.0f, k[i].curve, t);
        }
    }
    return k[n - 1].value / 255.0f;
}

int lockSteps(int pattern, int track, int paramId, const uint8_t* steps, int count, int value, int base)
{
    count = clampi(count, 0, 128);
    value = clampi(value, 0, 255);
    base = clampi(base, 0, 255);
    auto on = [&](int st) { return st >= 0 && st < count && (steps[st >> 3] & (1u << (st & 7))); };
    bool any = false;
    for (int st = 0; st < count; st++)
        any = any || on(st);
    if (!any)
        return 0;
    const bool had = findLane(pattern, track, paramId) >= 0;
    const int idx = addLane(pattern, track, paramId);
    if (idx < 0)
        return -1;
    const Lane backup = s_pool[idx];
    const float b = base / 255.0f;
    auto valueAt = [&](int st) { return (int)lroundf(evaluate(s_pool[idx], (float)st, b) * 255.0f); };
    // the curve of the slope a step sits on (or the key on it), in the lane as it is now
    auto curveAt = [&](int st) {
        const Lane& l = s_pool[idx];
        int c = 0;
        for (int k = 0; k < l.count && l.keys[k].step <= st; k++)
            c = l.keys[k].curve;
        return c;
    };
    auto steep = [](int from, int to) { return to > from ? -kCurveMax : kCurveMax; }; // the change late in the step
    bool ok = true;
    for (int a = 0; a < count && ok; a++)
    {
        if (!on(a))
            continue;
        int e = a;
        while (on(e + 1))
            e++;
        const int before = a > 0 ? valueAt(a - 1) : -1;
        const int after = e + 1 < count ? valueAt(e + 1) : -1;
        const int afterCurve = e + 1 < count ? curveAt(e + 1) : 0;
        for (int st = a; st <= e; st++)
            removeKey(idx, st);
        if (before >= 0)
        {
            ok = ok && setKey(idx, a - 1, before);
            const int k = findKey(idx, a - 1);
            if (k >= 0)
                s_pool[idx].keys[k].curve = (int8_t)steep(before, value);
        }
        ok = ok && setKey(idx, a, value);
        if (e != a)
            ok = ok && setKey(idx, e, value);
        int k = findKey(idx, e);
        if (k >= 0)
            s_pool[idx].keys[k].curve = (int8_t)(after >= 0 ? steep(value, after) : 0);
        if (after >= 0)
        {
            const bool fresh = findKey(idx, e + 1) < 0;
            ok = ok && setKey(idx, e + 1, after);
            k = findKey(idx, e + 1);
            if (fresh && k >= 0)
                s_pool[idx].keys[k].curve = (int8_t)afterCurve;
        }
        a = e;
    }
    if (!ok)
    {
        if (had)
            s_pool[idx] = backup;
        else
            removeLane(idx);
        changed();
        return -1;
    }
    changed();
    return 1;
}

// ---- the whole pool ----// ---- the whole pool ----

void reset()
{
    ensureInit();
    memset(s_pool, 0, sizeof(s_pool));
    changed();
}

bool dirty()
{
    return s_dirty;
}

void setDirty(bool d)
{
    s_dirty = d;
}

uint32_t generation()
{
    return s_gen;
}

int exportLanes(Lane* out, int max)
{
    ensureInit();
    int n = 0;
    for (int i = 0; i < kPoolSize && n < max; i++)
    {
        if (s_pool[i].pattern != 0)
            out[n++] = s_pool[i];
    }
    return n;
}

void importLane(const Lane& l)
{
    ensureInit();
    if (l.pattern == 0 || l.track >= kTracks)
        return;
    for (int i = 0; i < kPoolSize; i++)
    {
        if (s_pool[i].pattern == 0)
        {
            s_pool[i] = l;
            if (s_pool[i].count > kMaxKeys)
                s_pool[i].count = kMaxKeys;
            s_gen = s_gen + 1;
            return;
        }
    }
}

// ---- playback ----

void tick(int pattern, int track, int tickInTrack)
{
    ensureInit();
    if (track < 0 || track >= kTracks || g_apply == nullptr)
        return;
    PlayCache& c = s_play[track];
    const int part = g_trackPart != nullptr ? g_trackPart(track) : -1;
    bool force = tickInTrack == 0; // each time round: send again (a new sound may have come)

    if (!c.valid || c.pattern != pattern || c.gen != s_gen || c.part != part)
    {
        // what the track automates now
        PlayCache nc;
        memset(&nc, 0, sizeof(nc));
        nc.valid = 1;
        nc.gen = s_gen;
        nc.pattern = (uint8_t)pattern;
        nc.part = (int8_t)part;
        if (part >= 0 && pattern > 0)
        {
            for (int i = 0; i < kPoolSize && nc.n < kMaxLanesPerTrack; i++)
            {
                const Lane& l = s_pool[i];
                if (l.pattern == pattern && l.track == track && l.count > 0)
                {
                    nc.lane[nc.n] = (int16_t)i;
                    nc.param[nc.n] = l.paramId;
                    nc.last[nc.n] = -1;
                    nc.n++;
                }
            }
        }
        // what it automated before and no longer does: back to the sound's own value
        if (c.valid && c.part >= 0)
        {
            for (int j = 0; j < c.n; j++)
            {
                bool kept = false;
                for (int k = 0; k < nc.n && c.part == nc.part; k++)
                    kept = kept || nc.param[k] == c.param[j];
                if (!kept)
                    g_apply(c.part, c.param[j], -1.0f);
            }
        }
        c = nc;
        force = true;
    }

    if (c.n == 0 || (!force && tickInTrack % kEvalEvery != 0))
        return;
    const float pos = (float)tickInTrack / (float)kTicksPerStep;
    for (int j = 0; j < c.n; j++)
    {
        const float v = evaluate(s_pool[c.lane[j]], pos, 0.0f);
        const int q = (int)(v * 4096.0f + 0.5f);
        if (!force && q == c.last[j])
            continue;
        c.last[j] = (int16_t)q;
        g_apply(part, c.param[j], v);
    }
}

void stop()
{
    ensureInit();
    int8_t parts[kTracks];
    int np = 0;
    for (int t = 0; t < kTracks; t++)
    {
        PlayCache& c = s_play[t];
        if (c.valid && c.part >= 0 && c.n > 0)
        {
            bool seen = false;
            for (int i = 0; i < np; i++)
                seen = seen || parts[i] == c.part;
            if (!seen)
                parts[np++] = c.part;
        }
        memset(&c, 0, sizeof(c));
    }
    for (int i = 0; i < np; i++)
    {
        if (g_clearPart != nullptr)
            g_clearPart(parts[i]);
    }
}

} // namespace automation
} // namespace gibgob
