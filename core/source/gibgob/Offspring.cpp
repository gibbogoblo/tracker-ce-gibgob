// Offspring: a slight variation of a pattern (see Offspring.h).
#include "gibgob/Offspring.h"

namespace gibgob
{
namespace offspring
{
namespace
{
constexpr int kStep = kTicksPerStep;
constexpr int kBeat = 4 * kStep;

struct Rng
{
    uint32_t s;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    // true with probability pct / 1000
    bool chance(int permille) { return (int)(next() % 1000) < permille; }
    int range(int n) { return n > 0 ? (int)(next() % (uint32_t)n) : 0; }
};

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

bool startsAt(const Sequencer::strPattern* p, int t, int tick)
{
    const int n = noteCount(p, t);
    for (int i = 0; i < n; i++)
        if (getNote(p, t, i).start == tick)
            return true;
    return false;
}

// another note starts with it (a chord): left alone
bool inChord(const Sequencer::strPattern* p, int t, int idx)
{
    const Note a = getNote(p, t, idx);
    const int n = noteCount(p, t);
    for (int i = 0; i < n; i++)
        if (i != idx && getNote(p, t, i).start == a.start)
            return true;
    return false;
}

void breathe(Note& n, Rng& r, int amount)
{
    const int spread = 4 + 4 * amount;
    n.velocity = (uint8_t)clampInt(n.velocity + r.range(2 * spread + 1) - spread, 1, 127);
}

void varyDrums(Sequencer::strPattern* p, int t, int len, Rng& r, int amount)
{
    int n = noteCount(p, t);
    if (n == 0)
        return;
    // some off-beat hits drop out or move a step
    for (int i = n - 1; i >= 0; i--)
    {
        Note a = getNote(p, t, i);
        a.flags &= (uint8_t)~(kNoteFlagSelected | kNoteFlagRecording);
        const bool onBeat = a.start % kBeat == 0;
        if (!onBeat && n > 2 && r.chance(60 * amount))
        {
            removeNote(p, t, i);
            n--;
            continue;
        }
        if (!onBeat && r.chance(40 * amount))
        {
            const int to = (int)a.start + (r.next() & 1 ? kStep : -kStep);
            if (to > 0 && to < len && to % kBeat != 0 && !startsAt(p, t, to))
                a.start = (uint16_t)to;
        }
        breathe(a, r, amount);
        setNote(p, t, i, a);
    }
    // ghost hits next to the ones there, softer
    const int ghosts = amount + r.range(2);
    for (int g = 0; g < ghosts; g++)
    {
        n = noteCount(p, t);
        if (n == 0)
            break;
        Note a = getNote(p, t, r.range(n));
        static const int kOffsets[4] = { kStep, -kStep, 2 * kStep, 3 * kStep };
        const int to = (int)a.start + kOffsets[r.range(4)];
        if (to <= 0 || to >= len || startsAt(p, t, to))
            continue;
        a.start = (uint16_t)to;
        a.velocity = (uint8_t)clampInt(a.velocity * 55 / 100, 1, 127);
        a.chanceInv = 0;
        if (drumStepsOn(p, t))
            setNoteRatchet(a, 0);
        addNote(p, t, a);
    }
    // now and then a roll at the end (the last beat)
    if (drumStepsOn(p, t) && r.chance(150 * amount))
    {
        n = noteCount(p, t);
        for (int i = 0; i < n; i++)
        {
            Note a = getNote(p, t, i);
            if ((int)a.start >= len - kBeat && noteRatchet(a) == 0)
            {
                setNoteRatchet(a, 1 + r.range(amount > 2 ? 3 : 2));
                setNote(p, t, i, a);
                break;
            }
        }
    }
}

void varyNotes(Sequencer::strPattern* p, int t, int len, Rng& r, int amount, bool pitches, bool slices)
{
    int n = noteCount(p, t);
    if (n == 0)
        return;
    // the notes the track already plays: a moved note takes one of them
    uint8_t used[32];
    int nUsed = 0;
    for (int i = 0; i < n && nUsed < 32; i++)
    {
        const uint8_t pitch = getNote(p, t, i).pitch;
        bool have = false;
        for (int k = 0; k < nUsed; k++)
            have = have || used[k] == pitch;
        if (!have)
            used[nUsed++] = pitch;
    }
    for (int i = n - 1; i >= 0; i--)
    {
        Note a = getNote(p, t, i);
        a.flags &= (uint8_t)~(kNoteFlagSelected | kNoteFlagRecording);
        const bool chord = inChord(p, t, i);
        const bool onBeat = a.start % kBeat == 0;
        if (!chord && !onBeat && n > 4 && r.chance(35 * amount))
        {
            removeNote(p, t, i);
            n--;
            continue;
        }
        if (!chord && (pitches || slices) && nUsed > 1 && r.chance((slices ? 110 : 80) * amount) && !(slices && a.start == 0))
        {
            // one of the others (a.pitch is in the list once)
            int pick = r.range(nUsed - 1);
            for (int k = 0; k < nUsed; k++)
            {
                if (used[k] == a.pitch)
                    continue;
                if (pick-- == 0)
                {
                    a.pitch = used[k];
                    break;
                }
            }
        }
        else if (!chord && pitches && r.chance(25 * amount))
        {
            const int up = a.pitch + 12, down = a.pitch - 12;
            a.pitch = (uint8_t)((r.next() & 1) && up <= 127 ? up : (down >= 0 ? down : a.pitch));
        }
        if (!chord && !onBeat && r.chance(30 * amount))
        {
            const int to = (int)a.start + (r.next() & 1 ? kStep : -kStep);
            if (to > 0 && to + 1 < len && to % kBeat != 0 && !startsAt(p, t, to))
            {
                a.start = (uint16_t)to;
                if ((int)a.start + a.length > len)
                    a.length = (uint16_t)(len - a.start);
            }
        }
        breathe(a, r, amount);
        setNote(p, t, i, a);
    }
}
} // namespace

void make(Sequencer::strPattern* p, const TrackKind kinds[kTracks], uint32_t seed, int amount)
{
    amount = clampInt(amount, 1, 3);
    for (int t = 0; t < kTracks; t++)
    {
        Rng r{ (seed ^ (0x9E3779B9u * (uint32_t)(t + 1))) | 1u };
        for (int k = 0; k < 4; k++)
            r.next();
        const int len = trackSteps(p, t) * kStep;
        if (len <= 0)
            continue;
        switch (kinds[t])
        {
        case TrackKind::Drum:
        case TrackKind::Bongo:
            varyDrums(p, t, len, r, amount);
            break;
        case TrackKind::Melodic:
            varyNotes(p, t, len, r, amount, true, false);
            break;
        case TrackKind::Slice:
            varyNotes(p, t, len, r, amount, false, true);
            break;
        case TrackKind::Stretch:
            varyNotes(p, t, len, r, amount, false, false);
            break;
        default:
            break;
        }
    }
}

} // namespace offspring
} // namespace gibgob
