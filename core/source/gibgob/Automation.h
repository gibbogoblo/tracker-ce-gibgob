#ifndef GIBGOB_AUTOMATION_H_
#define GIBGOB_AUTOMATION_H_

// GibGob OS automation: a track's synth parameters drawn as lines in the piano roll.
//
// Each automated parameter of a track in a pattern is a lane: keyframes on steps, each with a
// value (0..255, the parameter's edit range as its knob shows it) and a curve for the slope to
// the next keyframe. Before the first and after the last keyframe the value holds. A lane with
// no keyframes leaves the parameter alone (the sound's own value: the base line).
//
// The lanes live in a pool of their own (not in the pattern, which is full) and are saved with
// the project as a file of their own, like PERC's sounds (AutomationDevice.cpp).
//
// While a track plays, its lanes set the parameters on the track's synth as a temporary value
// that replaces the sound's own (polysynth::Patch::setAutomationEditMapped): nothing is saved
// into the sound, and stopping gives every parameter back its own value.

#include <stdint.h>

namespace gibgob
{
namespace automation
{

static constexpr int kMaxKeys = 32;          // keyframes in a lane
static constexpr int kMaxLanesPerTrack = 7;  // top buttons 1..7 (button 8 adds one)
static constexpr int kPoolSize = 320;        // lanes in the whole project (external RAM is nearly all samples)
static constexpr int kCurveMax = 100;        // a slope's curve: -100 (sags) .. +100 (bulges)

struct Key
{
    uint8_t step;  // 0..127
    uint8_t value; // 0..255
    int8_t curve;  // the slope from this keyframe to the next
    uint8_t pad;
};

struct Lane
{
    uint8_t pattern; // 1..255 (0: free)
    uint8_t track;   // 0..7
    uint16_t paramId;
    uint8_t count; // keyframes
    uint8_t pad[3];
    Key keys[kMaxKeys]; // by step
};

// ---- lanes ----
// the lanes of a track in a pattern, in the order they were made
int laneCount(int pattern, int track);
// the pool index of the track's i-th lane, -1 if none
int laneAt(int pattern, int track, int i);
// the track's lane for a parameter, -1 if none
int findLane(int pattern, int track, int paramId);
const Lane* lane(int idx);
// a new lane (pool index), or -1: the track has kMaxLanesPerTrack or the pool is full.
// A parameter the track already has gives that lane.
int addLane(int pattern, int track, int paramId);
void removeLane(int idx);
void setLaneParam(int idx, int paramId);
// every lane of a pattern (a cleared pattern), or one track's
void clearPattern(int pattern);
void clearTrack(int pattern, int track);
// copies a pattern's lanes onto another (its own are replaced)
void copyPattern(int from, int to);

// ---- keyframes ----
int findKey(int idx, int step); // keyframe index on that step, -1 if none
// puts a keyframe on the step (or sets the one there); false: the lane is full
bool setKey(int idx, int step, int value);
void removeKey(int idx, int step);
// the slope the step is on (between keyframes k and k + 1, strictly): k, or -1
int segmentAt(int idx, int step);
void setCurve(int idx, int segment, int curve);

// A parameter lock: the parameter takes `value` (0..255) on the steps set in `steps` (bit s of
// byte s/8, steps 0..count-1) and keeps what it had elsewhere (the lane's line, or `base` with no
// lane). Keys go in around each locked run with steep slopes, so the change lands on the step.
// 1: done; 0: nothing to do; -1: no room (7 lanes, or 32 keys): the lane is left as it was.
int lockSteps(int pattern, int track, int paramId, const uint8_t* steps, int count, int value, int base);

// the lane's value (0..1) at a position in steps; `base` when it has no keyframes
float evaluate(const Lane& l, float stepPos, float base);
// a slope's shape: 0..1 at t (0..1) from value a to b with `curve`
float shape(float a, float b, int curve, float t);

// ---- the whole pool ----
void reset();
bool dirty();
void setDirty(bool d);
uint32_t generation(); // goes up on every change (playback rebuilds its lists)
// lanes in use, for saving: fills `out` with up to `max`, returns how many
int exportLanes(Lane* out, int max);
void importLane(const Lane& l); // (on load: in the order saved)

// ---- playback (audio context) ----
// Sends a parameter's value to the synth part (value 0..1), or < 0: back to its own.
extern void (*g_apply)(int part, int paramId, float value);
// every parameter of the part back to its own value
extern void (*g_clearPart)(int part);
// the synth part a track's sound plays on (-1: not a synth)
extern int (*g_trackPart)(int track);
// once per micro step of the track (tick inside the track's length)
void tick(int pattern, int track, int tickInTrack);
void stop(); // every automated parameter back to its own value

} // namespace automation
} // namespace gibgob

#endif
