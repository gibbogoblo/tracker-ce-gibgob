// GibGob OS automation lanes: host tests
#include "gibgob/Automation.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace gibgob::automation;

static int failures = 0;
#define CHECK(cond, ...)                                                                                     \
    do                                                                                                       \
    {                                                                                                        \
        if (!(cond))                                                                                         \
        {                                                                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                      \
            printf(__VA_ARGS__);                                                                             \
            printf("\n");                                                                                    \
            failures++;                                                                                      \
        }                                                                                                    \
    } while (0)

struct Sent
{
    int part, param;
    float value;
};
static std::vector<Sent> s_sent;
static std::vector<int> s_cleared;
static int s_part = 1;
static void apply(int part, int param, float value)
{
    s_sent.push_back({ part, param, value });
}
static void clearPart(int part)
{
    s_cleared.push_back(part);
}
static int trackPart(int)
{
    return s_part;
}

static void testLanes()
{
    reset();
    CHECK(laneCount(1, 0) == 0, "empty");
    const int a = addLane(1, 0, 5);
    const int b = addLane(1, 0, 9);
    CHECK(a >= 0 && b >= 0 && a != b, "two lanes");
    CHECK(addLane(1, 0, 5) == a, "same param gives the same lane");
    CHECK(laneCount(1, 0) == 2 && laneCount(1, 1) == 0 && laneCount(2, 0) == 0, "counts per track / pattern");
    CHECK(lane(laneAt(1, 0, 0))->paramId == 5 && lane(laneAt(1, 0, 1))->paramId == 9, "order made");
    for (int p = 10; p < 15; p++)
        addLane(1, 0, p);
    CHECK(laneCount(1, 0) == kMaxLanesPerTrack, "7 lanes");
    CHECK(addLane(1, 0, 99) == -1, "no 8th lane");
    // a lane removed early and a new one made: the new one is last
    removeLane(laneAt(1, 0, 0));
    addLane(1, 0, 42);
    CHECK(lane(laneAt(1, 0, kMaxLanesPerTrack - 1))->paramId == 42, "new lane last (got %d)",
          lane(laneAt(1, 0, kMaxLanesPerTrack - 1))->paramId);
    CHECK(lane(laneAt(1, 0, 0))->paramId == 9, "rest keep their order");
    // copy a pattern
    copyPattern(1, 3);
    CHECK(laneCount(3, 0) == kMaxLanesPerTrack, "copied");
    clearPattern(3);
    CHECK(laneCount(3, 0) == 0 && laneCount(1, 0) == kMaxLanesPerTrack, "cleared only pattern 3");
}

static void testKeys()
{
    reset();
    const int l = addLane(1, 2, 3);
    CHECK(setKey(l, 8, 200), "key");
    CHECK(setKey(l, 0, 50), "key");
    CHECK(setKey(l, 16, 100), "key");
    const Lane* ln = lane(l);
    CHECK(ln->count == 3 && ln->keys[0].step == 0 && ln->keys[1].step == 8 && ln->keys[2].step == 16, "sorted");
    CHECK(findKey(l, 8) == 1 && findKey(l, 4) == -1, "find");
    CHECK(segmentAt(l, 4) == 0 && segmentAt(l, 12) == 1 && segmentAt(l, 8) == -1 && segmentAt(l, 20) == -1,
          "segments");
    // holds before / after
    CHECK(std::fabs(evaluate(*ln, 20.0f, 0.0f) - 100 / 255.0f) < 1e-6f, "holds after the last");
    CHECK(std::fabs(evaluate(*ln, 0.0f, 0.0f) - 50 / 255.0f) < 1e-6f, "first");
    // linear halfway
    CHECK(std::fabs(evaluate(*ln, 4.0f, 0.0f) - 125 / 255.0f) < 1e-4f, "linear middle %f",
          evaluate(*ln, 4.0f, 0.0f) * 255);
    // + bulges up on a rising slope and a falling one; - sags
    setCurve(l, 0, 60);
    CHECK(evaluate(*ln, 4.0f, 0.0f) > 125 / 255.0f + 0.05f, "rising bulge up");
    setCurve(l, 0, -60);
    CHECK(evaluate(*ln, 4.0f, 0.0f) < 125 / 255.0f - 0.05f, "rising sag");
    setCurve(l, 1, 60);
    CHECK(evaluate(*ln, 12.0f, 0.0f) > 150 / 255.0f + 0.05f, "falling bulge up");
    // the ends of a curved slope stay on the keyframes
    CHECK(std::fabs(evaluate(*ln, 7.999f, 0.0f) - 200 / 255.0f) < 0.01f, "curve reaches the key");
    setCurve(l, 0, 500);
    CHECK(ln->keys[0].curve == kCurveMax, "curve clamped");
    // a key on a slope splits it: both halves keep the curve
    setKey(l, 12, 150);
    CHECK(ln->keys[1].curve == 60 && ln->keys[2].curve == 60, "split keeps curve");
    removeKey(l, 12);
    CHECK(ln->count == 3, "removed");
    // full lane
    reset();
    const int f = addLane(1, 0, 1);
    for (int s = 0; s < kMaxKeys; s++)
        CHECK(setKey(f, s, s), "fill");
    CHECK(!setKey(f, 100, 1), "full");
    CHECK(setKey(f, 3, 77), "setting an existing one still works");
    // no keyframes: base
    reset();
    const int e = addLane(1, 0, 1);
    CHECK(evaluate(*lane(e), 3.0f, 0.4f) == 0.4f, "no keys = base");
}

static void testPlayback()
{
    reset();
    g_apply = apply;
    g_clearPart = clearPart;
    g_trackPart = trackPart;
    s_sent.clear();
    s_cleared.clear();
    const int l = addLane(1, 0, 7);
    setKey(l, 0, 0);
    setKey(l, 4, 255);
    const int empty = addLane(1, 0, 8); // no keys: leaves its param alone
    (void)empty;
    for (int t = 0; t < 4 * 48; t++)
        tick(1, 0, t);
    CHECK(!s_sent.empty(), "values sent");
    bool only7 = true;
    float last = -1;
    bool rising = true;
    for (auto& s : s_sent)
    {
        only7 = only7 && s.param == 7 && s.part == 1;
        rising = rising && s.value >= last;
        last = s.value;
    }
    CHECK(only7, "only the lane with keys, on the track's part");
    CHECK(rising, "rising");
    CHECK(s_sent.size() >= 30 && s_sent.size() <= 70, "about 16 a step (%zu)", s_sent.size());
    // holding after the last key: nothing more sent
    const size_t n = s_sent.size();
    for (int t = 4 * 48; t < 8 * 48; t++)
        tick(1, 0, t);
    CHECK(s_sent.size() <= n + 1, "flat line sends nothing (%zu)", s_sent.size() - n);
    // round again: sent again at tick 0
    tick(1, 0, 0);
    CHECK(s_sent.back().value == 0.0f, "restart sends the first value");
    // another pattern without lanes: param given back
    s_sent.clear();
    tick(2, 0, 0);
    CHECK(s_sent.size() == 1 && s_sent[0].param == 7 && s_sent[0].value < 0, "given back on a pattern change");
    // a removed lane is given back too
    tick(1, 0, 0);
    s_sent.clear();
    removeLane(l);
    tick(1, 0, 1);
    CHECK(s_sent.size() == 1 && s_sent[0].value < 0, "given back when removed");
    // a track that is not a synth sends nothing
    const int m = addLane(1, 0, 3);
    setKey(m, 0, 99);
    s_part = -1;
    s_sent.clear();
    tick(1, 0, 0);
    CHECK(s_sent.empty(), "not a synth");
    s_part = 2;
    tick(1, 0, 0);
    CHECK(!s_sent.empty() && s_sent.back().part == 2, "now on part 2");
    // stop: every part used is cleared
    stop();
    CHECK(s_cleared.size() == 1 && s_cleared[0] == 2, "stop clears the part");
    // pool export / import round trip
    std::vector<Lane> out(kPoolSize);
    const int count = exportLanes(out.data(), kPoolSize);
    reset();
    for (int i = 0; i < count; i++)
        importLane(out[i]);
    CHECK(laneCount(1, 0) == 2 && findKey(findLane(1, 0, 3), 0) == 0, "round trip");
}


// parameter locks: the value on the locked steps, the old line everywhere else
static void testLocks()
{
    reset();
    uint8_t bits[16] = {};
    auto set = [&](int st) { bits[st >> 3] |= (uint8_t)(1u << (st & 7)); };
    auto at = [](int idx, int st) { return (int)lroundf(evaluate(*lane(idx), (float)st, 100 / 255.0f) * 255.0f); };
    CHECK(lockSteps(3, 2, 10, bits, 16, 200, 100) == 0, "nothing locked: nothing to do");
    CHECK(findLane(3, 2, 10) < 0, "no lane made");
    set(4); set(5); set(12);
    CHECK(lockSteps(3, 2, 10, bits, 16, 200, 100) == 1, "locked");
    int idx = findLane(3, 2, 10);
    CHECK(idx >= 0, "lane made");
    for (int st = 0; st < 16; st++)
    {
        const int want = (st == 4 || st == 5 || st == 12) ? 200 : 100;
        CHECK(at(idx, st) == want, "no lane: step %d = %d (want %d)", st, at(idx, st), want);
    }
    // the change lands late: halfway into the step before, still near the old value
    CHECK(evaluate(*lane(idx), 3.5f, 0) * 255.0f < 110.0f, "rise is late (%f)", evaluate(*lane(idx), 3.5f, 0) * 255.0f);
    CHECK(evaluate(*lane(idx), 5.5f, 0) * 255.0f > 190.0f, "fall is late (%f)", evaluate(*lane(idx), 5.5f, 0) * 255.0f);
    // an existing ramp 0..15: 0 -> 150; lock step 8 to 20, the ramp stays elsewhere
    reset();
    int r = addLane(1, 0, 7);
    setKey(r, 0, 0);
    setKey(r, 15, 150);
    int ramp[16];
    for (int st = 0; st < 16; st++)
        ramp[st] = at(r, st);
    uint8_t one[16] = {};
    one[1] = 1; // step 8
    CHECK(lockSteps(1, 0, 7, one, 16, 20, 100) == 1, "locked on a ramp");
    for (int st = 0; st < 16; st++)
    {
        const int want = st == 8 ? 20 : ramp[st];
        CHECK(std::abs(at(r, st) - want) <= 1, "ramp: step %d = %d (want %d)", st, at(r, st), want);
    }
    // the first and the last step
    reset();
    uint8_t ends[16] = {};
    ends[0] = 1;   // step 0
    ends[1] = 0x80; // step 15
    CHECK(lockSteps(1, 1, 3, ends, 16, 255, 0) == 1, "ends");
    idx = findLane(1, 1, 3);
    CHECK(at(idx, 0) == 255 && at(idx, 15) == 255 && at(idx, 1) == 0 && at(idx, 14) == 0, "ends values");
    // too many runs for 32 keys: refused, the lane as it was
    reset();
    int full = addLane(2, 0, 4);
    setKey(full, 0, 50);
    uint8_t many[16];
    for (int i = 0; i < 16; i++)
        many[i] = 0x55; // every other step of 128
    CHECK(lockSteps(2, 0, 4, many, 128, 200, 50) == -1, "full: refused");
    CHECK(lane(full)->count == 1 && lane(full)->keys[0].value == 50, "full: lane kept");
    CHECK(lockSteps(2, 1, 4, many, 128, 200, 50) == -1 && findLane(2, 1, 4) < 0, "full, new: no lane left behind");
    // 7 lanes: an 8th parameter has no room
    reset();
    for (int i = 0; i < kMaxLanesPerTrack; i++)
        addLane(5, 0, 20 + i);
    CHECK(lockSteps(5, 0, 99, one, 16, 10, 0) == -1, "no lane room");
}

int main()
{
    testLanes();
    testKeys();
    testPlayback();
    testLocks();
    if (failures)
    {
        printf("automation_test: %d failures\n", failures);
        return 1;
    }
    printf("automation_test: all passed\n");
    return 0;
}
