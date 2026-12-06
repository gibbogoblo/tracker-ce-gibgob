#ifndef GIBGOB_CHORDS_H_
#define GIBGOB_CHORDS_H_

#include "gibgob/MelodicTrack.h"
#include "gibgob/gibgobJ6.h"
#include "mtStructs.h"

#include <stdint.h>
#include <stdio.h>

namespace gibgob
{

struct ChordType
{
    const char* label;
    uint8_t count;       // number of notes (4 minimum)
    int8_t intervals[5]; // semitones above the root
};

// The pool of chord types a palette slot can use. Triads double the root an
// octave up so that every chord has at least four notes.
static const ChordType kChordPool[kChordTypeCount] = {
    { "Maj7", 4, { 0, 4, 7, 11 } },       // 0
    { "Min7", 4, { 0, 3, 7, 10 } },       // 1
    { "Dom7", 4, { 0, 4, 7, 10 } },       // 2
    { "m7b5", 4, { 0, 3, 6, 10 } },       // 3
    { "Dim7", 4, { 0, 3, 6, 9 } },        // 4
    { "Maj6", 4, { 0, 4, 7, 9 } },        // 5
    { "Min6", 4, { 0, 3, 7, 9 } },        // 6
    { "7sus4", 4, { 0, 5, 7, 10 } },      // 7
    { "Maj9", 5, { 0, 4, 7, 11, 14 } },   // 8
    { "Min9", 5, { 0, 3, 7, 10, 14 } },   // 9
    { "Dom9", 5, { 0, 4, 7, 10, 14 } },   // 10
    { "add9", 4, { 0, 4, 7, 14 } },       // 11
    { "m add9", 4, { 0, 3, 7, 14 } },     // 12
    { "6/9", 5, { 0, 4, 7, 9, 14 } },     // 13
    { "mMaj7", 4, { 0, 3, 7, 11 } },      // 14
    { "Min11", 5, { 0, 3, 7, 10, 17 } },  // 15
    { "Maj", 4, { 0, 4, 7, 12 } },        // 16
    { "Min", 4, { 0, 3, 7, 12 } },        // 17
    { "Sus2", 4, { 0, 2, 7, 12 } },       // 18
    { "Sus4", 4, { 0, 5, 7, 12 } },       // 19
    { "Dim", 4, { 0, 3, 6, 12 } },        // 20
    { "Aug", 4, { 0, 4, 8, 12 } },        // 21
    // added for the chord list (jazz, soul, city pop): new types only at the end
    { "13", 5, { 0, 4, 10, 14, 21 } },    // 22: dominant 13 (no 5th)
    { "7#9", 5, { 0, 4, 7, 10, 15 } },    // 23
    { "7b9", 5, { 0, 4, 7, 10, 13 } },    // 24
    { "9sus4", 5, { 0, 5, 7, 10, 14 } },  // 25
    { "Maj7#11", 5, { 0, 4, 7, 11, 18 } },// 26
    { "m6/9", 5, { 0, 3, 7, 9, 14 } },    // 27
};

enum Voicing : uint8_t
{
    kVoicingClose = 0,
    kVoicingOpen,  // every second note up an octave
    kVoicingDrop2, // second note from the top down an octave
    kVoicingBass,  // adds the root an octave below
};
static const char* const kVoicingNames[kVoicingCount] = { "Close", "Open", "Drop 2", "Bass +" };

inline const ChordType& chordType(int type)
{
    return kChordPool[(type >= 0 && type < kChordTypeCount) ? type : 0];
}

// a J-6 chord's notes as listed (low to high); returns how many
inline int j6ChordNotes(int type, int key, int* notes)
{
    const J6Set& set = kJ6Sets[isJ6ChordType(type) ? type - kChordJ6Base : 0];
    const uint8_t* src = set.notes[((key % 12) + 12) % 12];
    int n = 0;
    for (int i = 0; i < 4; i++)
        if (src[i] != 0)
            notes[n++] = src[i];
    return n;
}

// how many notes a chord has (a J-6 chord: its key's voicing)
inline int chordNoteCount(int type, int voicing)
{
    if (isJ6ChordType(type))
    {
        int notes[4];
        return j6ChordNotes(type, voicing, notes);
    }
    return chordType(type).count;
}

// Builds the notes of a chord, lowest first. Returns the number written.
// A J-6 chord keeps its listed voicing, moved so its lowest note is `root`.
inline int buildChordNotes(int type, int root, int inversion, int voicing, uint8_t* out, int maxOut)
{
    const ChordType& c = chordType(type);
    int notes[kMaxChordNotes];
    int n = c.count;
    const bool j6 = isJ6ChordType(type);

    if (j6)
    {
        n = j6ChordNotes(type, voicing, notes);
        const int shift = root - notes[0];
        for (int i = 0; i < n; i++)
            notes[i] += shift;
        voicing = kVoicingClose; // the voicing field holds the key: the shape is the listed one
    }
    else
        for (int i = 0; i < n; i++)
            notes[i] = root + c.intervals[i];

    // inversion: move the lowest notes up an octave
    int inv = n > 0 ? inversion % n : 0;
    for (int i = 0; i < inv; i++)
        notes[i] += 12;

    auto sortNotes = [&]() {
        for (int a = 0; a < n; a++)
            for (int b = a + 1; b < n; b++)
                if (notes[b] < notes[a])
                {
                    int t = notes[a];
                    notes[a] = notes[b];
                    notes[b] = t;
                }
    };
    sortNotes();

    switch (voicing)
    {
        case kVoicingOpen:
            for (int i = 1; i < n; i += 2)
                notes[i] += 12;
            break;
        case kVoicingDrop2:
            if (n >= 3)
                notes[n - 2] -= 12;
            break;
        case kVoicingBass:
            if (n < kMaxChordNotes)
                notes[n++] = root - 12;
            break;
        default: break;
    }
    sortNotes();

    // an inversion of a doubled root can land two notes on the same pitch:
    // lift the copy an octave so the chord keeps all its notes
    for (int pass = 0; pass < kMaxChordNotes; pass++)
    {
        bool changed = false;
        for (int i = 1; i < n; i++)
        {
            if (notes[i] == notes[i - 1])
            {
                notes[i] += 12;
                changed = true;
            }
        }
        if (!changed)
            break;
        sortNotes();
    }

    int written = 0;
    for (int i = 0; i < n && written < maxOut; i++)
    {
        if (notes[i] < 0 || notes[i] > 127)
            continue;
        out[written++] = (uint8_t)notes[i];
    }
    return written;
}

inline int buildPaletteChord(const PaletteChord& c, uint8_t* out, int maxOut)
{
    return buildChordNotes(c.type, c.root, c.inversion, c.voicing, out, maxOut);
}

// a J-6 chord's listed name, moved by `shift` semitones: every note name that starts the name
// or follows a "/" is transposed ("C#M9/C" up 2: "D#M9/D"); "#9" or "b5" are left alone
inline void j6ChordName(int type, int key, int shift, char* out, int outLen)
{
    static const char* const kPc[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const char* in = kJ6Sets[isJ6ChordType(type) ? type - kChordJ6Base : 0].names[((key % 12) + 12) % 12];
    int len = 0;
    bool noteNext = true;
    for (const char* q = in; *q && len < outLen - 1; q++)
    {
        static const int8_t kLetter[7] = { 9, 11, 0, 2, 4, 5, 7 }; // A..G
        if (noteNext && *q >= 'A' && *q <= 'G')
        {
            int pc = kLetter[*q - 'A'];
            if (q[1] == '#')
                pc++, q++;
            else if (q[1] == 'b')
                pc--, q++;
            pc = ((pc + shift) % 12 + 12) % 12;
            len += snprintf(out + len, (size_t)(outLen - len), "%s", kPc[pc]);
            if (len > outLen - 1)
                len = outLen - 1;
            noteNext = false;
            continue;
        }
        noteNext = *q == '/';
        out[len++] = *q;
    }
    out[len] = 0;
}

// the chord's name without its octave: "Maj7", or a J-6 chord's own ("Dm9/F")
inline void paletteChordLabel(const PaletteChord& c, char* out, int outLen)
{
    if (isJ6ChordType(c.type))
    {
        int notes[4];
        const int n = j6ChordNotes(c.type, c.voicing, notes);
        j6ChordName(c.type, c.voicing, n > 0 ? (int)c.root - notes[0] : 0, out, outLen);
        return;
    }
    snprintf(out, (size_t)outLen, "%s", chordType(c.type).label);
}

// e.g. "C4 Maj7", or "J-6 1 Cadd9"
inline void paletteChordName(const PaletteChord& c, char* out, int outLen)
{
    if (isJ6ChordType(c.type))
    {
        char label[20];
        paletteChordLabel(c, label, sizeof(label));
        snprintf(out, (size_t)outLen, "J-6 %d %s", c.type - kChordJ6Base + 1, label);
        return;
    }
    snprintf(out, (size_t)outLen, "%s %s", mtNotes[c.root > 127 ? 127 : c.root], chordType(c.type).label);
}

} // namespace gibgob

#endif
