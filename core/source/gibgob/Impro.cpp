#include "gibgob/Impro.h"

#include <string.h>

namespace gibgob
{
namespace impro
{

const char* const kStyleNames[kStyleCount] = { "Riff", "Lick", "Melody", "Call + answer" };

namespace
{
constexpr int T = kTicksPerStep; // a 16th
constexpr int kBeat = 4 * T;
constexpr int kMaxBeats = 64; // 16 bars of 4/4 (longer tracks: the first 16 bars come round again)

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
    int below(int n) { return n > 0 ? (int)(next() % (uint32_t)n) : 0; }
    bool chance(int percent) { return below(100) < percent; }
};

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

int popcount12(uint16_t m)
{
    int c = 0;
    for (int i = 0; i < 12; i++)
        c += (m >> i) & 1;
    return c;
}

uint16_t rotate(uint16_t mask, int by)
{
    by = ((by % 12) + 12) % 12;
    return (uint16_t)(((mask << by) | (mask >> (12 - by))) & 0x0FFF);
}

constexpr uint16_t kMajor = 0x0AB5; // C D E F G A B: bits 0 2 4 5 7 9 11

// what sounds on each beat: its pitch classes and its lowest note
struct Beat
{
    uint16_t chord;
    int bass; // -1: none
};

// rhythm cells: one beat's four 16ths (bit 0 = on the beat)
struct CellPool
{
    const uint8_t* cells;
    const uint8_t* weights;
    int count;
};
// 1 = x..., 5 = x.x., 13 = x.xx, 11 = xx.x, 6 = .xx., 7 = xxx., 12 = ..xx, 9 = x..x, 15 = xxxx,
// 4 = ..x., 10 = .x.x, 14 = .xxx, 0 = rest
const uint8_t kRiffCells[] = { 1, 5, 13, 9, 6, 7, 12, 4, 0 };
const uint8_t kRiffW[] = { 14, 14, 10, 12, 8, 6, 6, 8, 6 };
const uint8_t kLickCells[] = { 15, 13, 7, 14, 5, 11, 9, 12, 1 };
const uint8_t kLickW[] = { 18, 12, 12, 10, 8, 8, 6, 6, 4 };
const uint8_t kMelodyCells[] = { 1, 1, 5, 4, 9, 0, 13, 12 };
const uint8_t kMelodyW[] = { 22, 10, 14, 10, 8, 14, 4, 4 };

CellPool poolOf(int style)
{
    switch (style)
    {
        case kRiff: return { kRiffCells, kRiffW, (int)sizeof(kRiffCells) };
        case kLick: return { kLickCells, kLickW, (int)sizeof(kLickCells) };
        case kMelody: return { kMelodyCells, kMelodyW, (int)sizeof(kMelodyCells) };
        default: return { kRiffCells, kRiffW, (int)sizeof(kRiffCells) }; // call and answer: riff-like
    }
}

uint8_t pickCell(Rng& r, const CellPool& p, int density)
{
    int total = 0;
    int w[16];
    for (int i = 0; i < p.count; i++)
    {
        const int onsets = popcount12(p.cells[i]);
        // denser cells weigh more as the density goes up, sparser ones as it goes down
        int k = p.weights[i] * (10 + (density - 5) * (onsets - 2));
        w[i] = k > 1 ? k : 1;
        total += w[i];
    }
    int x = r.below(total);
    for (int i = 0; i < p.count; i++)
    {
        if (x < w[i])
            return p.cells[i];
        x -= w[i];
    }
    return p.cells[0];
}

// the pitch with a class in `mask` nearest to `near` (within lo..hi; ties: random)
int nearestIn(uint16_t mask, int near, int lo, int hi, Rng& r)
{
    int best = -1, bestD = 1000;
    for (int p = lo; p <= hi; p++)
    {
        if (!(mask & (1u << (p % 12))))
            continue;
        int d = p > near ? p - near : near - p;
        if (d < bestD || (d == bestD && r.chance(50)))
        {
            best = p;
            bestD = d;
        }
    }
    return best >= 0 ? best : clampi(near, lo, hi);
}

// `steps` scale steps up (or down) from pitch p in `scale`
int scaleStep(uint16_t scale, int p, int steps)
{
    if (scale == 0)
        return p + steps * 2;
    const int dir = steps >= 0 ? 1 : -1;
    for (int n = steps * dir; n > 0; n--)
    {
        int q = p + dir;
        for (int guard = 0; guard < 12 && !(scale & (1u << (((q % 12) + 12) % 12))); guard++)
            q += dir;
        p = q;
    }
    return p;
}

// a chord tone, picked: the third and the seventh colour the line most, the root lands it
int chordTone(uint16_t chord, int bass, int near, int lo, int hi, Rng& r, bool landing)
{
    if (chord == 0)
        return clampi(near, lo, hi);
    const int root = bass >= 0 ? bass % 12 : -1;
    if (landing && root >= 0 && (chord & (1u << root)))
    {
        // the end of a phrase: the root or the third, near where the line is
        uint16_t m = (uint16_t)(1u << root);
        const int third = (chord & (1u << ((root + 4) % 12))) ? (root + 4) % 12
                          : (chord & (1u << ((root + 3) % 12))) ? (root + 3) % 12
                                                                 : -1;
        if (third >= 0 && r.chance(45))
            m = (uint16_t)(1u << third);
        return nearestIn(m, near, lo, hi, r);
    }
    // the colour tones a little more often than the root
    if (root >= 0 && r.chance(55))
    {
        uint16_t colour = (uint16_t)(chord & ~(1u << root));
        if (colour != 0)
            return nearestIn(colour, near, lo, hi, r);
    }
    return nearestIn(chord, near, lo, hi, r);
}

// a phrase's plan: the rhythm of each beat and the moves between the notes (scale steps)
struct Motif
{
    uint8_t cells[8];
    int8_t moves[32];
};

void makeMotif(Motif& m, Rng& r, int style, int density, int beats)
{
    const CellPool pool = poolOf(style);
    for (int b = 0; b < 8; b++)
        m.cells[b] = b < beats ? pickCell(r, pool, density) : 0;
    // a riff: one bar, played twice in the phrase
    if (style == kRiff)
        for (int b = 4; b < 8; b++)
            m.cells[b] = m.cells[b - 4];
    // the phrase starts on its first beat now and then, and breathes at its end
    if (!m.cells[0] && style != kMelody)
        m.cells[0] = 1;
    if (beats >= 8 && style != kRiff && r.chance(65))
        m.cells[7] = 0;
    // the contour: mostly steps, a leap now and then, wandering up and back down
    int dir = r.chance(50) ? 1 : -1;
    for (int i = 0; i < 32; i++)
    {
        if (r.chance(style == kLick ? 30 : 22))
            dir = -dir;
        int mv = r.chance(70) ? 1 : (r.chance(70) ? 2 : 3 + r.below(2));
        if (style == kRiff && r.chance(30))
            mv = 0; // riffs repeat notes
        m.moves[i] = (int8_t)(dir * mv);
    }
}

// A' : the same, its last half bar new; B: another motif
void varyMotif(Motif& m, Rng& r, int style, int density)
{
    const CellPool pool = poolOf(style);
    m.cells[6] = pickCell(r, pool, density);
    if (r.chance(50))
        m.cells[7] = pickCell(r, pool, density);
    for (int i = 20; i < 32; i++)
        if (r.chance(50))
            m.moves[i] = (int8_t)-m.moves[i];
}
} // namespace

uint16_t keyOf(const Note* h, int n)
{
    int weight[12] = { 0 };
    for (int i = 0; i < n; i++)
        weight[h[i].pitch % 12] += 1 + h[i].length / T;
    int bestScore = -1000000, best = 0;
    bool any = false;
    for (int pc = 0; pc < 12; pc++)
        any = any || weight[pc] > 0;
    if (!any)
        return 0;
    for (int k = 0; k < 12; k++)
    {
        const uint16_t scale = rotate(kMajor, k);
        int score = 0;
        for (int pc = 0; pc < 12; pc++)
            score += (scale & (1u << pc)) ? weight[pc] : -2 * weight[pc];
        if (score > bestScore)
        {
            bestScore = score;
            best = k;
        }
    }
    return rotate(kMajor, best);
}

int improvise(const Note* h, int hn, int steps, const Options& o, uint32_t seed, Note* out, int maxOut)
{
    if (steps <= 0 || maxOut <= 0)
        return 0;
    Rng r{ seed ? seed : 0x2545F491u };
    for (int i = 0; i < 4; i++)
        r.next();
    const int style = clampi(o.style, 0, kStyleCount - 1);
    const int density = clampi(o.density, 1, 10);
    const int range = clampi(o.range, 1, 3);

    // ---- the harmony, beat by beat ----
    const int beats = clampi(steps / 4, 1, kMaxBeats);
    Beat beat[kMaxBeats];
    int top = -1;
    for (int b = 0; b < beats; b++)
    {
        beat[b].chord = 0;
        beat[b].bass = -1;
        const int from = b * kBeat, to = from + kBeat / 2; // what sounds in the first half of the beat
        for (int i = 0; i < hn; i++)
        {
            const int s = h[i].start, e = h[i].start + h[i].length;
            if (s < to && e > from)
            {
                beat[b].chord |= (uint16_t)(1u << (h[i].pitch % 12));
                if (beat[b].bass < 0 || h[i].pitch < beat[b].bass)
                    beat[b].bass = h[i].pitch;
            }
        }
    }
    for (int i = 0; i < hn; i++)
        top = h[i].pitch > top ? h[i].pitch : top;
    // a beat with nothing: the chord before it (or after, at the start) still rings
    for (int b = 1; b < beats; b++)
        if (beat[b].chord == 0)
            beat[b] = beat[b - 1];
    for (int b = beats - 2; b >= 0; b--)
        if (beat[b].chord == 0)
            beat[b] = beat[b + 1];
    uint16_t key = keyOf(h, hn);
    if (key == 0)
    {
        // no chords: A minor (its pentatonic on the beats)
        key = rotate(kMajor, 0); // C major = A minor
        for (int b = 0; b < beats; b++)
        {
            beat[b].chord = (uint16_t)((1u << 9) | (1u << 0) | (1u << 4)); // A C E
            beat[b].bass = 57;
        }
    }

    // ---- where it plays: just above the chords (a range of 1-3 octaves from there) ----
    int lo = (top >= 0 ? top - 2 : 66 - range * 6) + o.octave * 12;
    if (style == kCallResponse)
        lo += 2;
    lo = clampi(lo, 24, 127 - range * 12);
    const int hi = lo + range * 12;
    const int centre = lo + range * 6;

    // ---- the onsets, phrase by phrase ----
    const int phraseBeats = beats >= 8 ? 8 : beats;
    const int phrases = (beats + phraseBeats - 1) / phraseBeats;
    Motif a, b2, cur;
    makeMotif(a, r, style, density, phraseBeats);
    makeMotif(b2, r, style, density, phraseBeats);

    int count = 0;
    int prev = nearestIn(beat[0].chord, centre, lo, hi, r);
    int lastLeap = 0;
    for (int ph = 0; ph < phrases && count < maxOut; ph++)
    {
        // the form: A A' B A'' (call and answer: the answer echoes the call's rhythm, turned round)
        const int form = ph % 4;
        if (style == kCallResponse)
        {
            cur = a;
            if (ph % 2 == 1)
            {
                for (int i = 0; i < 32; i++)
                    cur.moves[i] = (int8_t)-a.moves[i];
                varyMotif(cur, r, style, density);
            }
        }
        else if (form == 2 && phrases > 2)
            cur = b2;
        else
        {
            cur = a;
            if (form != 0)
                varyMotif(cur, r, style, density);
        }
        // the onsets of this phrase
        int ticks[33];
        int on = 0;
        for (int bi = 0; bi < phraseBeats && on < 32; bi++)
        {
            const int b = ph * phraseBeats + bi;
            if (b >= beats)
                break;
            uint8_t cell = cur.cells[bi];
            // the density: thin a busy cell out, or fill a sparse one in
            for (int s = 0; s < 4; s++)
            {
                const bool hit = (cell >> s) & 1;
                if (hit && s != 0 && !r.chance(40 + density * 6))
                    cell &= (uint8_t)~(1u << s);
                if (!hit && style == kLick && s != 0 && r.chance(density * 3))
                    cell |= (uint8_t)(1u << s);
            }
            for (int s = 0; s < 4 && on < 32; s++)
                if ((cell >> s) & 1)
                    ticks[on++] = b * kBeat + s * T;
        }
        const int phraseEnd = clampi((ph + 1) * phraseBeats, 0, beats) * kBeat;
        ticks[on] = phraseEnd;
        // the answer sits lower
        const int shift = (style == kCallResponse && ph % 2 == 1) ? -4 : 0;

        for (int k = 0; k < on && count < maxOut; k++)
        {
            const int t = ticks[k];
            const int b = t / kBeat;
            const int pos = (t % kBeat) / T; // 16th within the beat
            const bool strong = pos == 0;
            const bool last = k == on - 1;
            const Beat& bt = beat[clampi(b, 0, beats - 1)];
            // passing tones: the key, without the notes that rub a half step against the chord
            uint16_t rub = 0;
            for (int pc = 0; pc < 12; pc++)
                if ((bt.chord & (1u << pc)) == 0 && (bt.chord & (rotate((uint16_t)(1u << pc), 11) | rotate((uint16_t)(1u << pc), 1))))
                    rub |= (uint16_t)(1u << pc);
            uint16_t scale = (uint16_t)((key & ~rub) | bt.chord);
            if (style == kRiff || style == kCallResponse)
            {
                // a riff keeps to the chord tones and the key's pentatonic notes (no half steps)
                uint16_t penta = 0;
                for (int pc = 0; pc < 12; pc++)
                    if ((key & (1u << pc)) && !((key & rotate((uint16_t)(1u << pc), 1)) || (key & rotate((uint16_t)(1u << pc), 11))))
                        penta |= (uint16_t)(1u << pc);
                scale = (uint16_t)(bt.chord | penta | (key & bt.chord));
            }
            const int mv = cur.moves[k % 32];
            int want = scaleStep(scale, prev, mv);
            // after a leap, step back the other way
            if (lastLeap > 4 && mv > 0)
                want = scaleStep(scale, prev, -1);
            else if (lastLeap < -4 && mv < 0)
                want = scaleStep(scale, prev, 1);
            want += shift;
            // keep inside the range: turn round at its edges
            if (want > hi)
                want = scaleStep(scale, prev, -1 - r.below(2));
            if (want < lo)
                want = scaleStep(scale, prev, 1 + r.below(2));
            int pitch;
            if (last)
                pitch = chordTone(bt.chord, bt.bass, want, lo, hi, r, true);
            else if (strong)
                pitch = chordTone(bt.chord, bt.bass, want, lo, hi, r, false);
            else
            {
                pitch = nearestIn(scale, want, lo, hi, r);
                // a lick leans into the next beat's chord tone from a half step away
                const int nt = ticks[k + 1];
                if (style == kLick && k + 1 < on && nt % kBeat == 0 && r.chance(40))
                {
                    const Beat& nb = beat[clampi(nt / kBeat, 0, beats - 1)];
                    const int target = chordTone(nb.chord, nb.bass, pitch, lo, hi, r, false);
                    pitch = clampi(target + (r.chance(70) ? -1 : 1), lo, hi);
                }
            }
            pitch = clampi(pitch, lo, hi);
            // not the same note three times running (a riff may)
            if (style != kRiff && count >= 2 && out[count - 1].pitch == pitch && out[count - 2].pitch == pitch)
                pitch = nearestIn(scale, pitch + (r.chance(50) ? 2 : -2), lo, hi, r);
            lastLeap = pitch - prev;
            prev = pitch;

            // ---- length and loudness ----
            const int gap = ticks[k + 1] - t;
            int len;
            switch (style)
            {
                case kRiff: len = gap * 55 / 100; break;
                case kLick: len = gap * 85 / 100; break;
                case kMelody: len = gap > 2 * kBeat ? 2 * kBeat : gap * 95 / 100; break;
                default: len = gap * 75 / 100; break;
            }
            if (last)
                len = gap * 90 / 100;
            len = clampi(len, T / 4, 4 * kBeat);
            int vel = 90 + (strong ? 14 : (pos == 2 ? 4 : -6)) + r.below(13) - 6;
            if (last)
                vel -= 6;

            Note n{};
            n.start = (uint16_t)t;
            n.length = (uint16_t)len;
            n.pitch = (uint8_t)pitch;
            n.velocity = (uint8_t)clampi(vel, 40, 127);
            out[count++] = n;
        }
    }
    // a track longer than 16 bars: the takes come round again
    const int total = steps * T;
    const int loopLen = beats * kBeat;
    const int once = count;
    for (int base = loopLen; base < total && loopLen > 0; base += loopLen)
        for (int i = 0; i < once && count < maxOut; i++)
        {
            if (out[i].start + base >= total)
                break;
            Note n = out[i];
            n.start = (uint16_t)(out[i].start + base);
            out[count++] = n;
        }
    return count;
}

} // namespace impro
} // namespace gibgob
