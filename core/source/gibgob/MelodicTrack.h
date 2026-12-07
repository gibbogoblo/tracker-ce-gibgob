#ifndef GIBGOB_MELODICTRACK_H_
#define GIBGOB_MELODICTRACK_H_

// GibGob OS track data and playback engine.
//
// Every one of the 8 tracks stores its notes as a list of polyphonic notes
// (Drum and Melodic tracks use the same format; the type only changes how the
// track is shown and edited).
//
// Storage trick: every pattern already holds 16 tracks (8 sample + 8 MIDI).
// GibGob OS hides the MIDI tracks and reuses the bytes of MIDI track (8 + t)
// as the data of track t. Because the data lives inside the normal pattern
// struct, saving, loading and song mode work with no file format change.
//
// Layout of the 1024 bytes of track[8 + t].step[0..127] (8 bytes per slot):
//   slot 0        : header (magic, version, note count, sound, flags)
//   slots 1..123  : the first 123 notes, 8 bytes each (notes 124..251: in the
//                   track's own tracker steps, see MelodicTrack.cpp "overflow")
//   slot 124      : slice tracks: the slice on each top-row button
//   slot 125      : extras (Go Ape seed, track length)
//   slot 126      : track settings (base note, arp, Go Ape)
//   slot 127      : two chords of the pattern's chord palette

#include "mtSequencer.h"
#include "gibgob/ChordFeel.h"
#include <stdint.h>

namespace gibgob
{

static constexpr int kTracks = kSampleTracks; // 8 visible tracks
static constexpr int kTicksPerStep = 48;      // sequencer micro steps per step
static constexpr int kMainNotes = 123;        // notes kept in the hidden MIDI track's bytes
static constexpr int kMaxNotes = kMainNotes + 128; // + one in each of the track's own (silent) tracker steps
static constexpr int kMaxTrackSteps = 128;    // longest track
static constexpr int kMaxActiveNotes = 16;    // sounding notes per track
static constexpr int kMaxChordNotes = 6;
static constexpr int kPaletteSize = 16;       // 2 banks of 8 chords
static constexpr int kDefaultBaseNote = 60;   // C5 = sample at original pitch
static constexpr int kChordTypeCount = 28;    // size of the chord type pool (gibgobChords.h)
static constexpr int kVoicingCount = 4;
// a palette chord from the Roland J-6 chord sets: type = kChordJ6Base + set (0..99), voicing = the
// set's key button (0 = C .. 11 = B), root = where the chord's lowest note goes (gibgobJ6.h)
static constexpr int kChordJ6Base = 0x80;
static constexpr int kJ6SetCount = 100;
inline bool isJ6ChordType(int type)
{
    return type >= kChordJ6Base && type < kChordJ6Base + kJ6SetCount;
}

enum class TrackType : uint8_t
{
    Drum = 0,
    Melodic = 1,
    Bongo = 2, // BONOBONGO, the drum synth
};

// What a track is, as the main sequencer shows and cycles it (hold a top button + +/-): the type
// and, for samples, the sample's play mode (a Slice or Stretch sample makes the track one).
enum class TrackKind : uint8_t
{
    Drum = 0, // one-shot sample hits (16 steps)
    Bongo,    // BONOBONGO hits
    Slice,    // a sliced sample, played from the slice editor's lane
    Stretch,  // a time-stretched sample in a piano roll
    Melodic,  // notes in a piano roll (a synth, or a sample played across the keys)
    Count
};
extern const char* const kTrackKindNames[(int)TrackKind::Count];
TrackKind trackKind(const Sequencer::strPattern* p, int track);
bool isStretchSound(uint8_t instrument);
// the track plays steps (Drum, BONOBONGO) rather than a piano roll
inline bool kindHasSteps(TrackKind k)
{
    return k == TrackKind::Drum || k == TrackKind::Bongo;
}

struct Note
{
    uint16_t start;    // in micro steps (48 per step); allows off-grid timing
    uint16_t length;   // in micro steps
    uint8_t pitch;     // MIDI note 0..127
    uint8_t velocity;  // 1..127
    uint8_t flags;     // kNoteFlag*
    uint8_t chanceInv; // 100 - probability in %, so 0 (old notes) = always plays

    // values above 100 are conditions (see kCondFillOnly): those always pass the chance
    int chance() const { return chanceInv > 100 ? 100 : 100 - chanceInv; }
    void setChance(int c) { chanceInv = (uint8_t)(100 - (c < 0 ? 0 : (c > 100 ? 100 : c))); } // ends a condition
};
static_assert(sizeof(Note) == 8, "Note must fit exactly in one step slot");

// ---- fills: a step can play only during a fill, or be left out of fills ----
// (kept in chanceInv above 100, so a step has a chance or a fill mark)
static constexpr uint8_t kCondFillOnly = 200;
static constexpr uint8_t kCondNoFill = 201;
// +1 = plays only in fills, -1 = left out of fills, 0 = always
inline int noteFill(const Note& n)
{
    return n.chanceInv == kCondFillOnly ? 1 : (n.chanceInv == kCondNoFill ? -1 : 0);
}
inline void setNoteFill(Note& n, int fill)
{
    n.chanceInv = fill > 0 ? kCondFillOnly : (fill < 0 ? kCondNoFill : 0);
}
// ---- trig conditions: A:B = plays on the A-th of every B times round the track ----
// (kept in chanceInv from kCondFirst: those also always pass the chance)
static constexpr uint8_t kCondFirst = 202;
static constexpr int kCondCount = 17;
static constexpr uint8_t kCondA[kCondCount] = { 1, 2, 1, 2, 3, 1, 2, 3, 4, 1, 2, 3, 4, 5, 6, 7, 8 };
static constexpr uint8_t kCondB[kCondCount] = { 2, 2, 3, 3, 3, 4, 4, 4, 4, 8, 8, 8, 8, 8, 8, 8, 8 };
// the note's condition (0 .. kCondCount - 1), -1 = none
inline int noteCond(const Note& n)
{
    return (n.chanceInv >= kCondFirst && n.chanceInv < kCondFirst + kCondCount) ? n.chanceInv - kCondFirst : -1;
}
inline void setNoteCond(Note& n, int cond)
{
    n.chanceInv = (cond >= 0 && cond < kCondCount) ? (uint8_t)(kCondFirst + cond) : 0;
}
// does a note with condition `cond` play on pass `pass` (0 = the first time round)?
inline bool condPasses(int cond, uint32_t pass)
{
    return cond < 0 || cond >= kCondCount || (int)(pass % kCondB[cond]) == kCondA[cond] - 1;
}

// while true (Insert held on the drum overview), the fill is playing
extern volatile bool g_fillActive;

static constexpr uint8_t kNoteFlagSelected = 0x01;  // UI selection
static constexpr uint8_t kNoteFlagRecording = 0x02; // being live-recorded (key still held)
static constexpr uint8_t kNoteFlagSlide = 0x04;     // glide into this note from the one before
static constexpr uint8_t kNoteFlagAccent = 0x08;    // louder, filter opened
// bits 4..7: filter envelope variant (0 = instrument's own envelope)
inline int noteEnv(const Note& n)
{
    return (n.flags >> 4) & 0x0F;
}
inline void setNoteEnv(Note& n, int env)
{
    n.flags = (uint8_t)((n.flags & 0x0F) | ((env & 0x0F) << 4));
}

// ---- drum steps: ratchet and sample per step (drum tracks, drum overview) ----
// On a drum track that uses them (drumStepsOn), a note's bits 4-7 are its
// ratchet and bits 2-3 its sample: 0 = the track's own, 1-3 = the track's
// extra samples. (On melodic tracks the same bits are slide / accent and the
// filter envelope or syllable.)
static constexpr int kRatchetCount = 7;
static constexpr uint8_t kRatchetHits[kRatchetCount] = { 1, 2, 3, 4, 6, 8, 12 }; // hits per step
static constexpr int kAltSamples = 3;
inline int noteRatchet(const Note& n)
{
    const int r = (n.flags >> 4) & 0x0F;
    return r < kRatchetCount ? r : kRatchetCount - 1;
}
inline void setNoteRatchet(Note& n, int r)
{
    r = r < 0 ? 0 : (r >= kRatchetCount ? kRatchetCount - 1 : r);
    n.flags = (uint8_t)((n.flags & 0x0F) | (r << 4));
}
inline int noteSample(const Note& n)
{
    return (n.flags >> 2) & 0x03;
}
inline void setNoteSample(Note& n, int k)
{
    n.flags = (uint8_t)((n.flags & ~0x0C) | ((k & 0x03) << 2));
}

// ---- per-track settings ----
enum ArpMode : uint8_t
{
    kArpOff = 0,
    kArpUp,
    kArpDown,
    kArpUpDown,
    kArpRandom,
    kArpAsPlaced,
    kArpModeCount
};

static constexpr int kArpRateCount = 6;
extern const uint8_t kArpRateTicks[kArpRateCount]; // 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32
extern const char* const kArpRateNames[kArpRateCount];
extern const char* const kArpModeNames[kArpModeCount];

struct TrackSettings
{
    uint8_t baseNote = kDefaultBaseNote; // note used by the track button / lane steps
    uint8_t arpMode = kArpOff;
    uint8_t arpRate = 3;    // index into kArpRateTicks (1/16)
    uint8_t arpOctaves = 1; // 1..4
    uint8_t arpGate = 50;   // 10..100 %
    bool apeOn = false;     // "Go Ape": randomise the arp
    uint8_t apeRhythm = 40; // 0..100
    uint8_t apeGate = 40;   // 0..100
    uint8_t apeNotes = 40;  // 0..100
    uint32_t apeSeed = 0;   // the random sequence Go Ape made (0 = none yet)
    ChordFeel feel;         // how live chords sound (strum, arp, humanize)
};

// ---- chord palette (one complete chord per top-row button) ----
struct PaletteChord
{
    uint8_t root;      // MIDI note of the root
    uint8_t type;      // index into the chord type pool (see gibgobChords.h)
    uint8_t inversion; // 0..n-1
    uint8_t voicing;   // see gibgobChords.h
};

// ---- pattern-level access (pattern may be any loaded pattern buffer) ----
bool hasHeader(const Sequencer::strPattern* p, int track);

TrackType getTrackType(const Sequencer::strPattern* p, int track);
void setTrackType(Sequencer::strPattern* p, int track, TrackType type);
bool isMelodic(const Sequencer::strPattern* p, int track);

uint8_t getSound(const Sequencer::strPattern* p, int track);
void setSound(Sequencer::strPattern* p, int track, uint8_t instrument);

TrackSettings getSettings(const Sequencer::strPattern* p, int track);
void setSettings(Sequencer::strPattern* p, int track, const TrackSettings& s);

PaletteChord getPaletteChord(const Sequencer::strPattern* p, int idx);

// Chord synths (GELADA): one voice plays a whole chord. The UI says which instruments are chord
// synths and how the Chord Canopy plays them (g_chordSynth: 0 not one, kChordSynthNotes every
// note is a single note, kChordSynthLocks a Canopy chord is ONE note that carries its palette
// slot (1..15) in the top half of its flags, like a syllable). Before each note the chord goes out
// as MIDI CCs: 15..19 the intervals of notes 2..6 above the note, then 14 how many notes (0: the
// patch's own Type, 1: the note alone).
static constexpr int kChordSynthNotes = 1;
static constexpr int kChordSynthLocks = 2;
extern int (*g_chordSynth)(uint8_t instrument);
// the chord builder (gibgobChords.h, set by the UI): a palette chord's notes, low to high
extern int (*g_paletteChordNotes)(const PaletteChord& c, uint8_t* out, int maxOut);
static constexpr uint8_t kChordLockCountCC = 14;
static constexpr uint8_t kChordLockIntervalCC = 15;
static constexpr int kChordLockMax = 6;
// (four bits: palette chords 1..15 can be locked; the 16th, bank 2's last, plays as notes)
static constexpr int kChordLockSlots = 15;
inline int noteChordSlot(const Note& n) // 0: none, 1..15: the palette chord (index + 1)
{
    return (n.flags >> 4) & 0x0F;
}
inline void setNoteChordSlot(Note& n, int slot)
{
    n.flags = (uint8_t)((n.flags & 0x0F) | ((slot >= 0 && slot <= kChordLockSlots ? slot : 0) << 4));
}
// the chord a locked note plays at its pitch: out[0] = pitch, then the palette chord's shape above
// it (the chord's lowest note on the note). Returns the count (0: no such chord).
int chordLockNotes(const Sequencer::strPattern* p, int slot, uint8_t pitch, uint8_t* out);
// the palette chord the Canopy is playing live (index + 1, 0 none): auditions send it, recording keeps it
extern int g_liveChordSlot;
void setPaletteChord(Sequencer::strPattern* p, int idx, const PaletteChord& c);

// drum steps (see noteRatchet): on for this track? The first time they are
// switched on, the notes' left-over melodic bits are cleared.
bool drumStepsOn(const Sequencer::strPattern* p, int track);
void enableDrumSteps(Sequencer::strPattern* p, int track);
// the track's extra sample k (1..kAltSamples): its instrument, -1 if none
int altSample(const Sequencer::strPattern* p, int track, int k);
// ---- drum steps: two effects per step (the drum overview's Shift + FX1 / FX2) ----
// Kept in the stock tracker's step bytes of the same track (track[t].step[s]),
// which GibGob tracks do not play: the step's note stays empty, so saving,
// transposing and the stock player leave them alone.
enum StepFxKind : uint8_t
{
    kStepFxOff = 0,
    kStepFxDelay,     // delay send
    kStepFxReverb,    // reverb send
    kStepFxCrush,     // bit depth
    kStepFxReverse,   // the sample backwards
    kStepFxLowpass,   // cutoff
    kStepFxHighpass,  // cutoff
    kStepFxBandpass,  // centre
    kStepFxDrive,     // overdrive
    kStepFxPan,       // left .. right
    kStepFxPitchUp,   // pitch slides up (speed)
    kStepFxPitchDown, // pitch drops (speed): 808 falls, tape stops
    kStepFxStart,     // where in the sample it starts
    kStepFxVibrato,   // pitch wobble (speed)
    kStepFxWobble,    // filter wobble (speed)
    kStepFxTremolo,   // volume wobble (speed)
    kStepFxCount
};
static_assert(kStepFxCount <= 16, "a step effect kind fits in 4 bits");
// What a step's two slots hold: the sample effects above, or BONOBONGO's parameter locks (a track
// playing its drum synth; the kinds are gibgob::perc::LockKind, the values 0..127). A step holds one
// set or the other: each plays only on its own kind of track.
enum StepFxSet : uint8_t
{
    kStepFxSetSample = 0,
    kStepFxSetLocks,
};
static constexpr int kStepLockMax = 127;
struct StepFx
{
    uint8_t kind[2];  // StepFxKind for FX1, FX2 (locks: the lock kind, 1..15)
    uint8_t value[2]; // in the effect's own range (stepFxMin .. stepFxMax; locks: 0..127)
    uint8_t set;      // StepFxSet
};
extern const char* const kStepFxNames[kStepFxCount];
extern const char* const kStepFxShort[kStepFxCount]; // up to 5 letters, over / under a step
StepFx getStepFx(const Sequencer::strPattern* p, int track, int step);
// (makes the track a GibGob track first if it is not one yet)
void setStepFx(Sequencer::strPattern* p, int track, int step, const StepFx& fx);
void clearAllStepFx(Sequencer::strPattern* p, int track);
bool hasStepFx(const Sequencer::strPattern* p, int track, int step);
int stepFxMin(int kind);
int stepFxMax(int kind);
int stepFxDefault(int kind);
// the value as shown ("40", "L20", "+5", "on")
void stepFxValueText(int kind, int value, char* out, int outLen);
// the sample engine's effect for a step effect (FX_TYPE_*), 0 = none
uint8_t stepFxEngineType(int kind);

// the extra sample slot for `instrument` (0 if it is the track's own sound);
// a free slot is taken, or one no note uses any more; -1 when all are in use
int altSlotFor(Sequencer::strPattern* p, int track, uint8_t instrument);

int noteCount(const Sequencer::strPattern* p, int track);
Note getNote(const Sequencer::strPattern* p, int track, int idx);
void setNote(Sequencer::strPattern* p, int track, int idx, const Note& n);
int addNote(Sequencer::strPattern* p, int track, const Note& n); // index, or -1 if full
void removeNote(Sequencer::strPattern* p, int track, int idx);
void clearNotes(Sequencer::strPattern* p, int track);
// last note covering (tick, pitch), or -1
int findNoteAt(const Sequencer::strPattern* p, int track, int tick, int pitch);

// ---- slice tracks ----
// A track is a Slice track whenever its sound is a sample in Beat Slice mode
// (checked live, so it does not matter which happens first). Its notes are
// slices: pitch kFirstSliceNote + slice, like the stock beat-slice playback.
// It plays like a drum track: each chop cuts the one before.
static constexpr int kFirstSliceNote = 24;

// ---- slice tracks: the FX lane, 8 rows right under slice 1 ----
// An FX note there (pitch 23 = Roll, 22 = Reverse, ... 16 = Fade) switches its
// effect on for the slices that play while it lasts. Its velocity is the
// effect's setting, its chance / condition / fill mark decide if it happens.
static constexpr int kSliceFxCount = 8;
static constexpr int kSliceFxFirstNote = kFirstSliceNote - kSliceFxCount; // 16
enum SliceFx : uint8_t
{
    kSfxRoll = 0, // re-hits the slice playing: 1/16, 1/16T, 1/32, 1/32T, 1/64
    kSfxReverse,  // slices backwards
    kSfxPitch,    // -12 .. +12 semitones
    kSfxFilter,   // low-pass (setting < 64) or high-pass, cutoff
    kSfxStretch,  // jungle time stretch: the slice slower / faster, its pitch stays
    kSfxGate,     // slices cut short: how much of a step they last
    kSfxCrush,    // bit crush
    kSfxFade,     // fade out (< 64) or in, over the FX note
};
extern const char* const kSliceFxNames[kSliceFxCount];
inline bool isSliceFxPitch(int pitch)
{
    return pitch >= kSliceFxFirstNote && pitch < kFirstSliceNote;
}
inline int sliceFxOfPitch(int pitch)
{
    return kFirstSliceNote - 1 - pitch;
}
inline int pitchOfSliceFx(int fx)
{
    return kFirstSliceNote - 1 - fx;
}
uint8_t sliceFxDefault(int fx); // a good first setting (the FX note's velocity)
void sliceFxSettingText(int fx, int setting, char* out, int outLen);
// Shift + a top button held in the slice editor: that effect on while held
// (audio safe: the engine picks it up on the next micro step)
void setLiveSliceFx(int track, int fx, bool on, uint8_t setting);
bool isSliceTrack(const Sequencer::strPattern* p, int track);
int sliceCount(const Sequencer::strPattern* p, int track); // 0 when not a slice track
// the slice (0..) a top-row button plays (default: button 1 = slice 1 ...)
int sliceForButton(const Sequencer::strPattern* p, int track, int button);
void setSliceForButton(Sequencer::strPattern* p, int track, int button, int slice);

// ---- the notes on the top buttons (melodic tracks) ----
// Each melodic track has 8 notes on the top buttons, picked by the player;
// until then a minor scale up from the track's base note. Kept like the slice
// map: new patterns take them from the last pattern that had them.
int buttonNote(const Sequencer::strPattern* p, int track, int button);
void setButtonNote(Sequencer::strPattern* p, int track, int button, int note);
// the note a track's own button / a new lane step plays: the base note, or on
// a slice track the slice of top button 1
uint8_t laneNote(const Sequencer::strPattern* p, int track);

// Remember this pattern's track types, sounds and palette as the defaults for
// patterns that have no GibGob data yet (so a new pattern starts the same way).
void adoptDefaults(const Sequencer::strPattern* p);
// back to the factory layout (tracks 1-4 drums, 5-8 melodic, sounds 1-8,
// default chord palette, straight swing). Called for every new project.
void resetDefaults();

// ---- track length ----
// steps of the pattern (the longest track); every track loops inside it
int patternSteps(const Sequencer::strPattern* p);
// steps of one track (1..128)
int trackSteps(const Sequencer::strPattern* p, int track);
// sets one track's length; the pattern grows or shrinks to the longest track
void setTrackSteps(Sequencer::strPattern* p, int track, int steps);
// doubles the track and copies its notes into the new half.
// Returns false (and changes nothing) if it would be longer than 128 steps
// or need more than kMaxNotes notes.
bool duplicateTrack(Sequencer::strPattern* p, int track);

// ---- tools ----
// strength 1..10: 1 leaves notes within +-3 of the grid, 10 snaps them onto it
void quantizeTrack(Sequencer::strPattern* p, int track, int strength = 10);
// amount 1..10: nudges every note randomly by up to +-3 (1) .. +-20 (10)
void humanizeTrack(Sequencer::strPattern* p, int track, int amount);

enum class AcidNotes : uint8_t
{
    InUse = 0, // follow the notes / chords other melodic tracks play at that moment
    Pick = 1,  // only the notes picked by hand
};
// the Bassline menu's styles (Shift + Instr in the piano roll); Acid is the classic acid line
enum BassStyle : uint8_t
{
    kBassAcid = 0,
    kBassBounce,  // octave-jumping off-beat bounce
    kBassGarage,  // 2-step: syncopated, a little slide
    kBassJungle,  // long sub notes, a few rolls
    kBassHiphop,  // boom-bap: laid back, legato
    kBassHouse,   // off-beat stabs
    kBassDub,     // melodic, roots and fifths with space
    kBassStyleCount
};
extern const char* const kBassStyleNames[kBassStyleCount];
struct AcidOptions
{
    uint8_t style = kBassAcid; // BassStyle
    uint8_t density = 7;  // 1..10: chance of a note on each step, x10 %
    uint8_t slide = 3;    // 0..10: chance of a slide, x10 %
    AcidNotes notes = AcidNotes::InUse;
    uint8_t picked[24];   // picked pitches (Pick mode)
    uint8_t pickedCount = 0;
    uint8_t accent = 3;   // 0..10: chance of an accent, x10 %
    uint8_t envelope = 0; // 0..10: chance of a random filter envelope, x10 %
    uint8_t sources = 0xFF; // "Notes in use": the tracks listened to (bit per track; only melodic ones count)
};
// a track whose notes the bassline follows: melodic (no Stretch / Slice loops), in `sources`, not `track`
bool harmonySource(const Sequencer::strPattern* p, int track, int u, uint8_t sources);
// replaces the track's notes with a random acid line over the track's length
void generateAcid(Sequencer::strPattern* p, int track, const AcidOptions& o);
// the Bassline menu: the line in o.style (Acid: generateAcid); notes follow what the other melodic
// tracks play (their lowest note is the root) or the picked notes (the lowest picked is the root)
void generateBassline(Sequencer::strPattern* p, int track, const AcidOptions& o);

// Turns what the arpeggiator (with Go Ape) plays into real notes: renders
// max(track length, 4 bars) steps, sets the track to that length and turns
// the arp off. Returns the number of notes written (0 = nothing to render).
int renderArp(Sequencer::strPattern* p, int track);

// ---- note utilities (piano roll Shift functions) ----
// transposes the selected notes, or every note of the track if none is selected
void transposeNotes(Sequencer::strPattern* p, int track, int semitones);
// every note lasts until the next note starts (chords keep their shared start)
void legatoNotes(Sequencer::strPattern* p, int track);
// plays the track backwards: a note that ended at the end now starts at the start
void reverseNotes(Sequencer::strPattern* p, int track);
// note clipboard: copy notes (by index), paste them with the first one at `tick`
void copyNotes(const Sequencer::strPattern* p, int track, const int* indices, int count);
int pasteNotes(Sequencer::strPattern* p, int track, int tick); // notes pasted
bool hasClipboard();

// nudge around a step: offset of a note from its step (-24..23), step 1 can
// reach back into the end of the track
int stepOffset(int start, int step, int trackTicks);
int startFromOffset(int step, int offset, int trackTicks);
bool belongsToStep(int start, int step, int trackTicks);

// ---- global swing (stored with the pattern, carried into new patterns) ----
int patternSwing(const Sequencer::strPattern* p); // 50 = straight, 25..75
void setPatternSwing(Sequencer::strPattern* p, int value);

// ---- quantized live recording (notes land on the nearest step) ----
void setQuantizedRecording(bool on);
bool quantizedRecording();

// ---- metronome while live recording ----
void setLiveMetronome(bool on);
bool liveMetronome();

// ---- helpers on the sequencer's current pattern ----
Sequencer::strPattern* current();
bool isMelodic(int track);

// ---- playback (called from the sequencer, audio context) ----
// tickInPattern counts from the pattern start; each track loops at its own length
void playMicroStep(int track, int tickInPattern, int patternTicks);
void stopAll();
// called (audio context) whenever the sequencer starts a note on a track
extern void (*g_noteStartHook)(int track);
// set by PERC (gibgob/perc/PercDevice): plays a drum track's hit on its drum synth voice and says
// true when the track is a PERC one (the sample engine then leaves the hit alone)
// locks: the step's two parameter locks (kind, value, kind, value; kind 0 = none), or nullptr
extern bool (*g_percHit)(int track, uint8_t pitch, uint8_t velocity, const uint8_t* locks);
// called (audio context) on every micro step each track plays: the tick
// inside the track and the track's length (the whistle take times itself by it)
extern void (*g_trackTickHook)(int track, int tick, int trackTicks);
// Singing synths (LILITRON): a note's syllable lives in the top half of its
// flags (where sample notes keep their envelope variant). The UI sets this to
// say which instruments sing; the syllable then goes out as MIDI CC 3 just
// before the note.
extern bool (*g_singsSyllables)(uint8_t instrument);
static constexpr uint8_t kSyllableCC = 3;
static constexpr uint8_t kSlideFromCC = 84; // a synth note glides in from this note (portamento control)
static constexpr int kSyllables = 8;
inline int noteSyllable(const Note& n)
{
    return ((n.flags >> 4) & 0x0F) % kSyllables;
}
inline void setNoteSyllable(Note& n, int syllable)
{
    n.flags = (uint8_t)((n.flags & 0x0F) | ((((syllable % kSyllables) + kSyllables) % kSyllables) << 4));
}
// the syllable the top buttons sing live (auditions and live recording)
extern int g_liveSyllable;
extern const char* const kSyllableNames[kSyllables]; // LILITRON's, in order
int lastSyllable(int track); // the syllable last sung on a track (for the singer picture)
void stopTrack(int track);
void markLegacyPlayed(int track); // an old tracker step sounded on this track
int playheadTick(int track);      // micro steps inside the track, -1 when stopped
int voiceOwner(int voice);        // track that last played on a sample voice (chords borrow voices)
// pitch classes (bit 0 = C) the melodic tracks play right now (autotune's Chords scale)
uint16_t soundingPitchClasses();
bool isSounding(int track);       // for activity lights

// ---- live chords with the track's feel (UI context) ----
// A chord pressed / let go on a top button: strummed, arpeggiated and / or
// humanized as the track's settings say, recorded note by note when Rec is
// on. chordPoll() plays what is due; call it from the UI loop.
void chordPress(int track, int button, const uint8_t* pitches, int count, uint8_t velocity);
void chordRelease(int track, int button);
void chordPoll(uint32_t nowMs);
bool chordHeld(int track);

// ---- live playing (UI context) ----
void auditionOn(int track, uint8_t pitch, uint8_t velocity);
void auditionChord(int track, const uint8_t* pitches, int count, uint8_t velocity);
// a chord synth: one note (the chord's lowest) carrying the whole chord (Chord Canopy after dark)
void auditionLocked(int track, const uint8_t* chord, int count, uint8_t velocity);
// a step's own sample (drum steps): played on the track like auditionOn
void auditionSample(int track, uint8_t instrument, uint8_t pitch, uint8_t velocity);
void auditionChordWith(int track, int forceInstrument, const uint8_t* pitches, int count, uint8_t velocity,
                       const uint8_t* lockShape = nullptr, int lockShapeCount = 0);
void auditionOff(int track);
// the notes the track's audition is playing right now (for the Chord Canopy)
int auditionSounding(int track, uint8_t* out, int max);

// Record what is being played into the pattern at the play position.
// holdLength = true: the note length is set when liveRecordOff() is called.
// Returns false if the sequencer is stopped or the track is full.
bool liveRecordOn(int track, const uint8_t* pitches, int count, uint8_t velocity, bool holdLength);
// pitches == nullptr finishes every note still being recorded on the track
void liveRecordOff(int track, const uint8_t* pitches = nullptr, int count = 0);

uint32_t random32();

} // namespace gibgob

#endif
