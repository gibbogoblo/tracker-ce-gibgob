#include "gibgob/MelodicTrack.h"
#include "gibgob/Automation.h"

#include "interruptsControl.h"
#include "mtAudioEngine.h"
#include "mtMidi.h"
#include "mtStructs.h"

#include <new>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif

static float s_nextJungle = 0.0f; // the next sample note's Stretch (startNote hands it to the voice)
#ifndef __NOINIT
#define __NOINIT(x)
#endif
#ifndef __BSS
#define __BSS(x)
#endif

namespace gibgob
{

// told about every note the sequencer starts (the master duck listens)
void (*g_noteStartHook)(int track) = nullptr;
bool (*g_percHit)(int track, uint8_t pitch, uint8_t velocity, const uint8_t* locks) = nullptr;
void (*g_trackTickHook)(int track, int tick, int trackTicks) = nullptr;
bool (*g_singsSyllables)(uint8_t instrument) = nullptr;
int g_liveSyllable = 0;
int (*g_chordSynth)(uint8_t instrument) = nullptr;
int (*g_paletteChordNotes)(const PaletteChord& c, uint8_t* out, int maxOut) = nullptr;
int g_liveChordSlot = 0;
static volatile uint8_t s_lastSyllable[kTracks] = {};
// the pitch each track last started (a synth's slide glides from it)
static uint8_t s_lastStartPitch[kTracks] = {};
const char* const kSyllableNames[kSyllables] = { "tah", "dee", "umm", "lee", "aah", "bah", "so", "lah" };


const uint8_t kArpRateTicks[kArpRateCount] = { 192, 96, 64, 48, 32, 24 };
const char* const kArpRateNames[kArpRateCount] = { "1/4", "1/8", "1/8 T", "1/16", "1/16 T", "1/32" };
const char* const kArpModeNames[kArpModeCount] = { "Off",     "Up",     "Down",
                                                   "Up-Down", "Random", "As placed" };

namespace
{
static_assert(sizeof(Sequencer::strPattern::strTrack::strStep) == 8, "step slot must be 8 bytes");

constexpr uint8_t kMagic0 = 'G';
constexpr uint8_t kMagic1 = 'M';
constexpr uint8_t kVersion = 1;

constexpr uint8_t kHeaderFlagMelodic = 0x01;
constexpr uint8_t kHeaderFlagDrumSteps = 0x02; // ratchet / sample per step in use (drum tracks)
constexpr uint8_t kHeaderFlagBongo = 0x04;     // BONOBONGO (never with kHeaderFlagMelodic)
constexpr uint8_t kArpFlagApe = 0x01;

constexpr int kSlotBytes = 8;
constexpr int kSlotNotes = 1;
constexpr int kSlotSliceMap = 124;
constexpr int kSlotExtras = 125;
constexpr int kSlotSettings = 126;
constexpr int kSlotPalette = 127;
constexpr int kTrackBytes = 128 * kSlotBytes;
constexpr uint8_t kExtrasMagic = 'X';
constexpr int kApeCycleTicks = 64 * 48; // Go Ape sequences repeat every 4 bars

struct Header
{
    uint8_t magic0;
    uint8_t magic1;
    uint8_t version;
    uint8_t count;
    uint8_t sound;
    uint8_t flags;
    uint8_t arpFlags;
    uint8_t reserved;
};
static_assert(sizeof(Header) == kSlotBytes, "header must fit one step slot");

// The sequencer runs inside the audio interrupt. Edits from the UI block that
// interrupt for the few microseconds a copy takes, so playback never reads a
// half-written note list. Never hold this across a noteOn()/noteOff() call:
// those re-enable the interrupt themselves.
struct AudioLock
{
    AudioLock() { DISABLE_AUDIO_INTERRUPTS(); }
    ~AudioLock() { ENABLE_AUDIO_INTERRUPTS(); }
};

inline uint8_t* rawBytes(Sequencer::strPattern* p, int track)
{
    return reinterpret_cast<uint8_t*>(&p->track[kMidiTrackFirstIdx + track].step[0]);
}
inline const uint8_t* rawBytes(const Sequencer::strPattern* p, int track)
{
    return reinterpret_cast<const uint8_t*>(&p->track[kMidiTrackFirstIdx + track].step[0]);
}

inline bool validTrack(int track)
{
    return track >= 0 && track < kTracks;
}

inline int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// ---------------- defaults for patterns without GibGob data ----------------
struct Defaults
{
    uint8_t sliceMap[kTracks][8];
    uint8_t noteMap[kTracks][8]; // note + 1; 0 = not picked yet (the scale)
    uint8_t melodic[kTracks];
    uint8_t sound[kTracks];
    PaletteChord palette[kPaletteSize];
    uint8_t swing;
};

Defaults g_def = {
    { { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 },
      { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 } },
    {},
    { 0, 0, 0, 0, 1, 1, 1, 1 }, // tracks 1-4 drums, 5-8 melodic
    { 0, 1, 2, 3, 4, 5, 6, 7 },
    {
      // bank A: the chords of C major
      { 48, 0, 0, 0 }, // C Maj7
      { 50, 1, 0, 0 }, // D Min7
      { 52, 1, 0, 0 }, // E Min7
      { 53, 0, 0, 0 }, // F Maj7
      { 55, 2, 0, 0 }, // G Dom7
      { 57, 1, 0, 0 }, // A Min7
      { 59, 3, 0, 0 }, // B m7b5
      { 60, 8, 0, 0 }, // C Maj9
      // bank B: A minor colours
      { 45, 9, 0, 0 },  // A Min9
      { 50, 9, 0, 0 },  // D Min9
      { 43, 10, 0, 0 }, // G Dom9
      { 48, 8, 0, 0 },  // C Maj9
      { 41, 0, 0, 0 },  // F Maj7
      { 47, 3, 0, 0 },  // B m7b5
      { 40, 2, 0, 0 },  // E Dom7
      { 45, 12, 0, 0 }, // A m add9
    },
    50,
};
const Defaults kFactoryDefaults = g_def;

// ---------------- header access ----------------
bool readHeader(const Sequencer::strPattern* p, int track, Header& h)
{
    memcpy(&h, rawBytes(p, track), sizeof(Header));
    if (h.magic0 != kMagic0 || h.magic1 != kMagic1 || h.version != kVersion)
    {
        return false;
    }
    if (h.count > kMaxNotes)
    {
        h.count = kMaxNotes;
    }
    return true;
}

Header defaultHeader(int track)
{
    Header h{};
    h.magic0 = kMagic0;
    h.magic1 = kMagic1;
    h.version = kVersion;
    h.count = 0;
    h.sound = g_def.sound[track];
    // melodic: 1 melodic, 2 BONOBONGO, 0 drum
    h.flags = g_def.melodic[track] == 1 ? kHeaderFlagMelodic : (g_def.melodic[track] == 2 ? kHeaderFlagBongo : 0);
    return h;
}

Header headerOrDefault(const Sequencer::strPattern* p, int track)
{
    Header h;
    if (!readHeader(p, track, h))
    {
        h = defaultHeader(track);
    }
    return h;
}

// caller holds the AudioLock
void writeHeaderLocked(Sequencer::strPattern* p, int track, const Header& h)
{
    uint8_t* raw = rawBytes(p, track);
    Header old;
    if (!readHeader(p, track, old))
    {
        // first use of this hidden track: wipe whatever was there.
        // All-zero settings and palette slots mean "use the defaults".
        memset(raw, 0, kTrackBytes);
    }
    memcpy(raw, &h, sizeof(Header));
}

void ensureHeaderLocked(Sequencer::strPattern* p, int track)
{
    Header h;
    if (!readHeader(p, track, h))
    {
        writeHeaderLocked(p, track, defaultHeader(track));
    }
}

inline uint8_t* notePtr(Sequencer::strPattern* p, int track, int idx)
{
    return rawBytes(p, track) + (kSlotNotes + idx) * kSlotBytes;
}
inline const uint8_t* notePtr(const Sequencer::strPattern* p, int track, int idx)
{
    return rawBytes(p, track) + (kSlotNotes + idx) * kSlotBytes;
}

// ---- overflow: notes 124..251 ----
// Note kMainNotes + k lives in the track's own tracker step k (track[t].step[k]),
// which a GibGob track never plays (the stock player blanks the whole step, see
// mtSequencer.cpp). The step's note byte stays "empty" for the stock code; the
// other 7 bytes hold the note packed into 56 bits:
//   start 13 | length 13 | pitch 7 | velocity 7 | flags 8 | chanceInv 8
// A step that holds a note has no step effects (getStepFx / setStepFx skip it).
inline uint8_t* overflowPtr(Sequencer::strPattern* p, int track, int k)
{
    return reinterpret_cast<uint8_t*>(&p->track[track].step[k]);
}
inline const uint8_t* overflowPtr(const Sequencer::strPattern* p, int track, int k)
{
    return reinterpret_cast<const uint8_t*>(&p->track[track].step[k]);
}
inline void packOverflow(const Note& n, uint8_t* b)
{
    const uint64_t v = (uint64_t)(n.start & 0x1FFF) | ((uint64_t)(n.length > 0x1FFF ? 0x1FFF : n.length) << 13) |
                       ((uint64_t)(n.pitch & 0x7F) << 26) | ((uint64_t)(n.velocity & 0x7F) << 33) |
                       ((uint64_t)n.flags << 40) | ((uint64_t)n.chanceInv << 48);
    b[0] = (uint8_t)Sequencer::STEP_NOTE_EMPTY;
    for (int i = 0; i < 7; i++)
        b[1 + i] = (uint8_t)(v >> (8 * i));
}
inline void unpackOverflow(const uint8_t* b, Note& n)
{
    uint64_t v = 0;
    for (int i = 0; i < 7; i++)
        v |= (uint64_t)b[1 + i] << (8 * i);
    n.start = (uint16_t)(v & 0x1FFF);
    n.length = (uint16_t)((v >> 13) & 0x1FFF);
    n.pitch = (uint8_t)((v >> 26) & 0x7F);
    n.velocity = (uint8_t)((v >> 33) & 0x7F);
    n.flags = (uint8_t)(v >> 40);
    n.chanceInv = (uint8_t)(v >> 48);
}
// the step back to an empty tracker step
inline void clearOverflowStep(Sequencer::strPattern* p, int track, int k)
{
    auto& st = p->track[track].step[k];
    st.note = Sequencer::STEP_NOTE_EMPTY;
    st.instrument = 0;
    st.fx[0].type = st.fx[1].type = 0;
    st.fx[0].value = st.fx[1].value = 0;
    st.volume = Sequencer::STEP_VELO_DEFAULT;
    st.micromove = -1;
}
inline void loadNote(const Sequencer::strPattern* p, int track, int idx, Note& n)
{
    if (idx < kMainNotes)
        memcpy(&n, notePtr(p, track, idx), sizeof(Note));
    else
        unpackOverflow(overflowPtr(p, track, idx - kMainNotes), n);
}
inline void storeNote(Sequencer::strPattern* p, int track, int idx, const Note& n)
{
    if (idx < kMainNotes)
        memcpy(notePtr(p, track, idx), &n, sizeof(Note));
    else
        packOverflow(n, overflowPtr(p, track, idx - kMainNotes));
}
// just the start (the player checks every note on every micro step)
inline uint16_t noteStartAt(const Sequencer::strPattern* p, int track, int idx)
{
    if (idx < kMainNotes)
    {
        uint16_t s;
        memcpy(&s, notePtr(p, track, idx), sizeof(s));
        return s;
    }
    const uint8_t* b = overflowPtr(p, track, idx - kMainNotes);
    return (uint16_t)((b[1] | (b[2] << 8)) & 0x1FFF);
}
// how many of the track's tracker steps hold notes
inline int overflowSteps(const Sequencer::strPattern* p, int track)
{
    Header h;
    if (p == nullptr || track < 0 || track >= kTracks || !readHeader(p, track, h))
        return 0;
    return h.count > kMainNotes ? h.count - kMainNotes : 0;
}

TrackSettings decodeSettings(const uint8_t* s, const Header& h)
{
    TrackSettings t;
    t.baseNote = s[0] ? (uint8_t)clampInt(s[0] - 1, 0, 127) : kDefaultBaseNote;
    t.arpMode = s[1] < kArpModeCount ? s[1] : (uint8_t)kArpOff;
    t.arpRate = s[2] ? (uint8_t)clampInt(s[2] - 1, 0, kArpRateCount - 1) : 3;
    t.arpOctaves = (uint8_t)clampInt(s[3] ? s[3] : 1, 1, 4);
    t.arpGate = (uint8_t)clampInt(s[4] ? s[4] : 50, 10, 100);
    t.apeRhythm = s[5] ? (uint8_t)clampInt(s[5] - 1, 0, 100) : 40;
    t.apeGate = s[6] ? (uint8_t)clampInt(s[6] - 1, 0, 100) : 40;
    t.apeNotes = s[7] ? (uint8_t)clampInt(s[7] - 1, 0, 100) : 40;
    t.apeOn = (h.arpFlags & kArpFlagApe) != 0;
    return t;
}

// ---------------- slices ----------------
bool isBeatSliceSound(uint8_t instrument)
{
    if (!isSampleInstrument(instrument))
        return false;
    const strInstrument& in = mtProject.instrument[instrument];
    return in.isActive == 1 && in.playMode == playModeBeatSlice && in.sliceNumber > 0;
}

// slot 124: byte i = slice of button i + 1 (0 = not set: the default). Only
// read when the header's spare byte carries this marker.
constexpr uint8_t kSliceMapMagic = 0xA5;
constexpr uint8_t kNoteMapMagic = 0xA6; // the slot holds the top buttons' notes instead
constexpr uint8_t kAltMapMagic = 0xA7;  // a drum track's extra samples: bytes 0-2 = instrument + 1

ChordFeel decodeFeel(uint8_t a, uint8_t b)
{
    ChordFeel f;
    const int sd = a & 0x3F;
    if (sd < kStrumMax * kStrumDirCount)
    {
        f.strum = (uint8_t)((sd / kStrumDirCount + 4) % kStrumMax + 1); // stored 0 = speed 5
        f.strumDir = (uint8_t)(sd % kStrumDirCount);
    }
    f.mode = (uint8_t)((a >> 6) % kFeelModeCount);
    if (b < (kHumanMax + 1) * (kHumanMax + 1) * (kArpModeCount - 1))
    {
        f.arpMode = (uint8_t)(b % (kArpModeCount - 1) + 1);
        const int hum = b / (kArpModeCount - 1);
        f.humTime = (uint8_t)(hum / (kHumanMax + 1));
        f.humVel = (uint8_t)(hum % (kHumanMax + 1));
    }
    return f;
}

void encodeFeel(const ChordFeel& f, uint8_t& a, uint8_t& b)
{
    const int strum = clampInt(f.strum, 1, kStrumMax);
    a = (uint8_t)((((strum + 5) % kStrumMax) * kStrumDirCount + f.strumDir % kStrumDirCount) | ((f.mode % kFeelModeCount) << 6));
    const int arp = clampInt(f.arpMode, 1, kArpModeCount - 1);
    const int hum = clampInt(f.humTime, 0, kHumanMax) * (kHumanMax + 1) + clampInt(f.humVel, 0, kHumanMax);
    b = (uint8_t)(hum * (kArpModeCount - 1) + arp - 1);
}

// ---------------- extras slot (seed, track length) ----------------
struct Extras
{
    uint32_t seed = 0;
    uint8_t steps = 0; // 0 = follow the pattern length
    // the live chord feel: [5] ((strum + 5) % 10) * 3 + direction (bits 0-5), mode (6-7);
    // [6] (humanize time * 6 + velocity) * 5 + arp mode - 1 (all zero: the defaults)
    uint8_t feelA = 0;
    uint8_t feelB = 0;
};

Extras readExtras(const uint8_t* raw)
{
    Extras e;
    const uint8_t* x = raw + kSlotExtras * kSlotBytes;
    if (x[7] != kExtrasMagic)
        return e;
    e.seed = (uint32_t)x[0] | ((uint32_t)x[1] << 8) | ((uint32_t)x[2] << 16) | ((uint32_t)x[3] << 24);
    e.steps = x[4] <= kMaxTrackSteps ? x[4] : 0;
    e.feelA = x[5];
    e.feelB = x[6];
    return e;
}

// caller holds the AudioLock and the track has a header
void writeExtrasLocked(uint8_t* raw, const Extras& e)
{
    uint8_t* x = raw + kSlotExtras * kSlotBytes;
    x[0] = (uint8_t)(e.seed & 0xFF);
    x[1] = (uint8_t)((e.seed >> 8) & 0xFF);
    x[2] = (uint8_t)((e.seed >> 16) & 0xFF);
    x[3] = (uint8_t)((e.seed >> 24) & 0xFF);
    x[4] = e.steps;
    x[5] = e.feelA;
    x[6] = e.feelB;
    x[7] = kExtrasMagic;
}

inline int masterSteps(const Sequencer::strPattern* p)
{
    return clampInt(p->track[0].length + 1, 1, kMaxTrackSteps);
}

// effective length of a track inside the pattern, in steps
int effectiveSteps(const Sequencer::strPattern* p, int track, const Header* hOrNull)
{
    int master = masterSteps(p);
    if (hOrNull == nullptr)
        return master;
    Extras e = readExtras(rawBytes(p, track));
    if (e.steps == 0)
        return master;
    return e.steps < master ? e.steps : master;
}

// deterministic random number for (seed, index): the same Go Ape sequence
// every time it is played, and when it is applied as notes
inline uint32_t hashRandom(uint32_t seed, uint32_t index)
{
    uint32_t z = seed + 0x9E3779B9u * (index + 1);
    z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
    z = (z ^ (z >> 13)) * 0xC2B2AE35u;
    return z ^ (z >> 16);
}

// ---------------- random ----------------
uint32_t s_rng = 0x6B8B4567;
inline uint32_t nextRandom()
{
    // xorshift32: cheap and fine for note probability
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}
inline bool percent(int chance)
{
    return (int)(nextRandom() % 100) < chance;
}

// ---------------- playback state ----------------
struct ActiveNote
{
    int16_t remaining; // micro steps until note off; <0 = slot free
    uint8_t pitch;
    uint8_t instrument;
    uint8_t serial;
    int8_t voice;   // sample voice (player index), -1 for synth / MIDI notes
    bool oneShot;   // drum hit: let the sample ring, send no note-off
};

struct HeldNote
{
    int16_t remaining;
    uint8_t pitch;
    uint8_t velocity;
};

constexpr int kMaxHeld = 8;

// The arpeggiator's state. Shared by live playback and by renderArp(), so the
// notes written by "Apply" are exactly what was heard.
struct ArpState
{
    HeldNote held[kMaxHeld]; // notes feeding the arpeggiator
    uint8_t heldCount;
    uint16_t arpIdx;
    // ratchet (second hit of a Go Ape double)
    int16_t ratchetIn;
    uint8_t ratchetPitch;
    uint8_t ratchetVel;
    int16_t ratchetGate;
};

struct ArpOut
{
    uint8_t pitch;
    uint8_t velocity;
    int16_t gate;
};

struct TrackPlayState
{
    ActiveNote notes[kMaxActiveNotes];
    ArpState arp;
    // a quantized recording put a note just ahead of the playhead: it was
    // already heard live, so playback skips it once
    int16_t skipTick;
    uint8_t skipCount;
    uint8_t skipPitch[kMaxChordNotes];
    uint32_t runTicks; // micro steps since playback started
    uint8_t serialCounter;
    // a drum step's ratchet: the hits still to come
    int16_t rollLeft;
    int16_t rollIn;       // micro steps to the next hit
    int16_t rollInterval;
    uint8_t rollPitch;
    uint8_t rollVel;
    uint8_t rollInstrument;
    uint8_t rollFx[4]; // its step's effects (type, value, type, value)
    uint8_t rollLocks[4]; // its step's BONOBONGO locks (kind, value, kind, value)
    uint32_t pass; // times round the track since playback started (trig conditions)
};

TrackPlayState playState[kTracks];

// slice tracks: the FX lane's effects while they are on (in the on-chip RAM:
// the fast RAM is full; read on every micro step)
struct SliceFxState
{
    int16_t left[kSliceFxCount]; // micro steps the effect still lasts (0 = off)
    uint16_t age[kSliceFxCount]; // micro steps since it came on
    uint16_t len[kSliceFxCount]; // its whole length
    uint8_t value[kSliceFxCount];
    volatile uint8_t live;            // Shift + top held: these effects on
    volatile uint8_t liveValue[kSliceFxCount];
    uint16_t liveAge[kSliceFxCount];
    uint8_t lastPitch; // the slice playing (Roll hits it again)
    uint8_t lastVel;
};
__BSS(SRAM_OC) static SliceFxState s_sliceFx[kTracks];
volatile int s_playTick[kTracks];
volatile bool s_liveMetronome = false;
bool s_quantizedRec = false;

// Which sequencer note owns each of the 8 sample voices. A track normally
// plays on its own voice; extra notes of a chord borrow the voices of tracks
// that are empty in this pattern.
struct VoiceUse
{
    int8_t track;
    uint8_t serial;
    bool on;
};
VoiceUse voiceUse[kTracks];
int8_t s_lastVoiceOwner[kTracks] = { -1, -1, -1, -1, -1, -1, -1, -1 }; // track that last played each voice
uint8_t s_triggeredVoices = 0; // voices we started since the last stop
bool s_legacyPlayed[kTracks];

struct Audition
{
    bool on;
    bool oneShot;
    uint8_t count;
    uint8_t pitches[kMaxChordNotes];
    int8_t voices[kMaxChordNotes];
    uint8_t serials[kMaxChordNotes];
    uint8_t instrument;
};
Audition audition[kTracks];

bool initDone = false;
// the chord the next synth note started by the sequencer plays (set just before startNote; kept
// out of the fast memory, which is full: the count is cleared at start, before any note)
struct NextChord
{
    uint8_t notes[kChordLockMax];
    int count;
};
__NOINIT(EXTERNAL_RAM) NextChord s_next;
#define s_nextChord s_next.notes
#define s_nextChordCount s_next.count

void ensureInit()
{
    if (initDone)
        return;
    s_nextChordCount = 0;
    for (int t = 0; t < kTracks; t++)
    {
        for (auto& a : playState[t].notes)
            a.remaining = -1;
        playState[t].arp.heldCount = 0;
        playState[t].arp.ratchetIn = 0;
        playState[t].arp.arpIdx = 0;
        playState[t].runTicks = 0;
        playState[t].pass = 0;
        playState[t].serialCounter = 0;
        playState[t].skipTick = -1;
        playState[t].skipCount = 0;
        playState[t].rollLeft = 0;
        audition[t].on = false;
        voiceUse[t].on = false;
        voiceUse[t].track = -1;
        s_legacyPlayed[t] = false;
    }
    initDone = true;
}

inline uint8_t instrumentOrDefault(uint8_t sound, int track)
{
    return sound < kTotalInstrumentsCount ? sound : (uint8_t)track;
}

// audio interrupt must be blocked (or we are inside it)
int allocVoice(int track, uint8_t serial, int forceVoice = -1, bool live = false)
{
    int v = track;
    if (forceVoice >= 0)
    {
        v = forceVoice;
    }
    else if (voiceUse[track].on)
    {
        // another track's voice that is silent right now (never a muted
        // track's: its voice is silenced): first one whose track has no notes
        // of its own (nothing will cut in); then, for a chord played live,
        // any silent voice, so a strum is not cut by its own next note (while
        // the sequencer plays, that track's next note takes the voice back)
        const Sequencer::strPattern* p = current();
        for (int pass = 0; pass < (live ? 2 : 1) && v == track; pass++)
        {
            for (int c = 0; c < kTracks; c++)
            {
                if (c == track || voiceUse[c].on || s_legacyPlayed[c] || audition[c].on)
                    continue;
                if (mtProject.values.trackMute[c])
                    continue;
                if (pass == 0)
                {
                    Header h;
                    if (readHeader(p, c, h) && h.count > 0)
                        continue; // that track has its own notes in this pattern
                }
                v = c;
                break;
            }
        }
    }
    voiceUse[v].track = (int8_t)track;
    voiceUse[v].serial = serial;
    voiceUse[v].on = true;
    s_lastVoiceOwner[v] = (int8_t)track;
    s_triggeredVoices |= (uint8_t)(1u << v);
    return v;
}

// The engine uses a note's volume instead of the sample's Volume setting, so
// scale that setting: velocity 100 = the sample's own volume.
inline int8_t velocityToVolume(uint8_t instrument, uint8_t velocity)
{
    int base = isSampleInstrument(instrument) ? mtProject.instrument[instrument].volume : 50;
    return (int8_t)clampInt((base * velocity + 50) / 100, 0, MAX_INSTRUMENT_VOLUME);
}

void soundOffPoly(uint8_t instrument, uint8_t pitch)
{
    bool toSynth = isSynthInstrument(instrument);
    sendMidiNoteOff(pitch, 0, instrumentIdxToMidiChannel(instrument), toSynth);
}

// chord: the notes a chord synth plays for this note (chord[0] = the note), or none
void soundOnPoly(uint8_t instrument, uint8_t pitch, uint8_t velocity, int syllable = -1,
                 const uint8_t* chord = nullptr, int chordCount = 0)
{
    bool toSynth = isSynthInstrument(instrument);
    const uint8_t channel = (uint8_t)instrumentIdxToMidiChannel(instrument);
    // a singing synth: which syllable, just before the note
    if (toSynth && syllable >= 0 && g_singsSyllables != nullptr && g_singsSyllables(instrument))
        sendCC(kSyllableCC, (uint8_t)((syllable % kSyllables) * 127 / (kSyllables - 1)), channel, true);
    // a chord synth: the chord, just before the note
    const int mode = toSynth && g_chordSynth != nullptr ? g_chordSynth(instrument) : 0;
    if (mode > 0)
    {
        int count = 0;
        if (chord != nullptr && chordCount > 1 && mode == kChordSynthLocks)
        {
            count = chordCount < kChordLockMax ? chordCount : kChordLockMax;
            for (int i = 1; i < count; i++)
                sendCC((uint8_t)(kChordLockIntervalCC + i - 1),
                       (uint8_t)clampInt((int)chord[i] - (int)chord[0], 0, 60), channel, true);
        }
        else if (mode == kChordSynthNotes)
            count = 1; // the note alone, as on the other synths
        sendCC(kChordLockCountCC, (uint8_t)count, channel, true);
    }
    sendMidiNoteOn(pitch, velocity, channel, toSynth);
}


void releaseActive(int track, ActiveNote& a)
{
    if (a.voice >= 0)
    {
        VoiceUse& u = voiceUse[a.voice];
        if (u.on && u.track == track && u.serial == a.serial)
        {
            if (!a.oneShot)
                instrumentPlayer[a.voice].noteOff();
            u.on = false;
        }
    }
    else
    {
        soundOffPoly(a.instrument, a.pitch);
    }
    a.remaining = -1;
}

// stop everything sounding on the track right now, ringing drum hits included
void chokeTrack(int track, TrackPlayState& st)
{
    for (auto& a : st.notes)
    {
        if (a.remaining < 0)
            continue;
        a.oneShot = false; // force the note-off
        releaseActive(track, a);
    }
    // hits whose step is over but which still ring on a voice of this track
    for (int v = 0; v < kTracks; v++)
    {
        if (s_lastVoiceOwner[v] != track || !(s_triggeredVoices & (1u << v)))
            continue;
        if (voiceUse[v].on)
            continue; // in use by a note that is still running
        instrumentPlayer[v].noteOff();
        s_triggeredVoices &= (uint8_t)~(1u << v);
    }
}

// per-note sound changes (slide, accent, filter envelope) as the engine's
// existing step effects; sample instruments only
void noteEffects(uint8_t instrument, uint8_t flags, uint8_t* fxType, uint8_t* fxValue)
{
    fxType[0] = fxType[1] = 0;
    fxValue[0] = fxValue[1] = 0;
    int slot = 0;

    if (flags & kNoteFlagSlide)
    {
        int lo = sequencer.getFxMin(Sequencer::strFxConsts::FX_TYPE_GLIDE);
        int hi = sequencer.getFxMax(Sequencer::strFxConsts::FX_TYPE_GLIDE);
        // the lower half of the range maps to 0..1000 ms: about 80 ms here
        fxType[slot] = Sequencer::strFxConsts::FX_TYPE_GLIDE;
        fxValue[slot] = (uint8_t)clampInt(lo + ((hi / 2 - lo) * 8) / 100, lo, hi);
        slot++;
    }

    const strInstrument& in = mtProject.instrument[instrument];
    if ((flags & kNoteFlagAccent) && slot < 2 && in.filterEnable && in.filterType == lowPass)
    {
        // open the instrument's own low-pass filter a quarter of the way further
        int lo = sequencer.getFxMin(Sequencer::strFxConsts::FX_TYPE_FILTER_BANDPASS);
        int hi = sequencer.getFxMax(Sequencer::strFxConsts::FX_TYPE_FILTER_BANDPASS);
        float cut = in.cutOff + 0.25f;
        if (cut > 1.0f)
            cut = 1.0f;
        fxType[slot] = Sequencer::strFxConsts::FX_TYPE_FILTER_LOWPASS;
        fxValue[slot] = (uint8_t)clampInt(lo + (int)(cut * (float)(hi - lo) + 0.5f), lo, hi);
        slot++;
    }

    int env = (flags >> 4) & 0x0F;
    if (env > 0 && slot < 2)
    {
        // attack and release from the variant, spread over the whole range
        uint8_t attack = (uint8_t)((env * 7) & 0x0F);
        uint8_t release = (uint8_t)((env * 11 + 3) & 0x0F);
        fxType[slot] = Sequencer::strFxConsts::FX_TYPE_FILTER_ENV;
        fxValue[slot] = (uint8_t)((attack << 4) | release);
        slot++;
    }
}

// audio context
void startNote(int track,
               TrackPlayState& st,
               uint8_t instrument,
               uint8_t pitch,
               uint8_t velocity,
               int lengthTicks,
               bool oneShot,
               uint8_t noteFlags = 0,
               const uint8_t* stepFx = nullptr, // a drum step's effects: type, value, type, value
               const uint8_t* locks = nullptr)  // its BONOBONGO locks: kind, value, kind, value
{
    if (g_noteStartHook != nullptr)
        g_noteStartHook(track);
    bool sample = isSampleInstrument(instrument);

    if (noteFlags & kNoteFlagAccent)
        velocity = (uint8_t)clampInt(velocity + 27, 1, 127);

    // a PERC track: the hit goes to its drum synth voice (which rings on by itself)
    if (g_percHit != nullptr && g_percHit(track, pitch, velocity, locks))
    {
        s_lastStartPitch[track & (kTracks - 1)] = pitch;
        return;
    }

    // a slide continues on the voice of the note still sounding before it
    int legatoVoice = -1;
    if (sample && (noteFlags & kNoteFlagSlide))
    {
        ActiveNote* prev = nullptr;
        for (auto& a : st.notes)
            if (a.remaining >= 0 && a.voice >= 0 && (prev == nullptr || (uint8_t)(a.serial - prev->serial) < 128))
                prev = &a;
        if (prev != nullptr)
        {
            VoiceUse& u = voiceUse[prev->voice];
            if (u.on && u.track == track && u.serial == prev->serial)
            {
                legatoVoice = prev->voice;
                prev->remaining = -1; // handed over without a note-off
            }
        }
    }

    // a retriggered pitch on a synth: end the old note first
    if (!sample)
    {
        for (auto& a : st.notes)
            if (a.remaining >= 0 && a.voice < 0 && a.pitch == pitch && a.instrument == instrument)
                releaseActive(track, a);
    }

    // find a free slot (steal the one closest to its end if full)
    ActiveNote* slot = nullptr;
    for (auto& a : st.notes)
    {
        if (a.remaining < 0)
        {
            slot = &a;
            break;
        }
    }
    if (slot == nullptr)
    {
        slot = &st.notes[0];
        for (auto& a : st.notes)
            if (a.remaining < slot->remaining)
                slot = &a;
        releaseActive(track, *slot);
    }

    slot->pitch = pitch;
    slot->instrument = instrument;
    slot->serial = ++st.serialCounter;
    slot->remaining = (int16_t)clampInt(lengthTicks, 1, 0x7FFF);
    slot->oneShot = sample && oneShot;
    slot->voice = -1;

    if (sample)
    {
        int v = allocVoice(track, slot->serial, legatoVoice);
        slot->voice = (int8_t)v;
        setVoiceJungleSpeed(v, s_nextJungle);
        s_nextJungle = 0.0f;
        uint8_t fxType[2], fxValue[2];
        if (stepFx != nullptr)
        {
            fxType[0] = stepFx[0];
            fxValue[0] = stepFx[1];
            fxType[1] = stepFx[2];
            fxValue[1] = stepFx[3];
        }
        else
            noteEffects(instrument, legatoVoice >= 0 ? noteFlags : (uint8_t)(noteFlags & ~kNoteFlagSlide), fxType,
                        fxValue);
        instrumentPlayer[v].noteOn(instrument, (int8_t)pitch, velocityToVolume(instrument, velocity), fxType[0],
                                   fxValue[0], fxType[1], fxValue[1]);
    }
    else
    {
        s_lastSyllable[track & (kTracks - 1)] = (uint8_t)(((noteFlags >> 4) & 0x0F) % kSyllables);
        // a slide on a synth: it glides in from the note before (MIDI CC 84,
        // portamento control, just before the note)
        const uint8_t from = s_lastStartPitch[track & (kTracks - 1)];
        if ((noteFlags & kNoteFlagSlide) && from != 0 && from != pitch && isSynthInstrument(instrument))
            sendCC(kSlideFromCC, from, (uint8_t)instrumentIdxToMidiChannel(instrument), true);
        soundOnPoly(instrument, pitch, velocity, (noteFlags >> 4) & 0x0F, s_nextChord, s_nextChordCount);
    }
    s_nextChordCount = 0;
    s_lastStartPitch[track & (kTracks - 1)] = pitch;
}

void removeHeldAt(ArpState& a, int i)
{
    for (int k = i; k + 1 < a.heldCount; k++)
        a.held[k] = a.held[k + 1];
    a.heldCount--;
}

void addHeld(ArpState& a, uint8_t pitch, uint8_t velocity, int length)
{
    if (a.heldCount >= kMaxHeld)
        return;
    if (a.heldCount == 0)
        a.arpIdx = 0;
    HeldNote& hn = a.held[a.heldCount++];
    hn.pitch = pitch;
    hn.velocity = velocity;
    hn.remaining = (int16_t)clampInt(length, 1, 0x7FFF);
}

// one micro step of held-note and ratchet countdown. Returns true if the
// ratchet (second hit of a Go Ape double) fires now; out is filled then.
bool arpCountdown(ArpState& a, ArpOut& out)
{
    for (int i = a.heldCount - 1; i >= 0; i--)
    {
        if (--a.held[i].remaining <= 0)
            removeHeldAt(a, i);
    }
    if (a.ratchetIn > 0 && --a.ratchetIn == 0)
    {
        out.pitch = a.ratchetPitch;
        out.velocity = a.ratchetVel;
        out.gate = a.ratchetGate;
        return true;
    }
    return false;
}

// One step of the arpeggiator at run time `runTick`. Go Ape randomises
// rhythm, gate and notes, always the same way for the same seed and position
// in its 4-bar cycle. Returns true if a note should play.
bool arpStep(ArpState& a, const TrackSettings& s, uint32_t runTick, ArpOut& out)
{
    int n = a.heldCount;
    if (n <= 0)
        return false;

    int rate = kArpRateTicks[s.arpRate];
    bool ape = s.apeOn && s.apeSeed != 0;
    uint32_t cycleStep = (runTick % kApeCycleTicks) / (uint32_t)rate;
    uint32_t r1 = ape ? hashRandom(s.apeSeed, cycleStep * 4 + 0) : 0;
    uint32_t r2 = ape ? hashRandom(s.apeSeed, cycleStep * 4 + 1) : 0;
    uint32_t r3 = ape ? hashRandom(s.apeSeed, cycleStep * 4 + 2) : 0;
    uint32_t r4 = ape ? hashRandom(s.apeSeed, cycleStep * 4 + 3) : 0;

    // pitches in playing order
    uint8_t pitch[kMaxHeld];
    uint8_t vel[kMaxHeld];
    for (int i = 0; i < n; i++)
    {
        pitch[i] = a.held[i].pitch;
        vel[i] = a.held[i].velocity;
    }
    if (s.arpMode != kArpAsPlaced)
    {
        for (int x = 0; x < n; x++)
            for (int y = x + 1; y < n; y++)
                if (pitch[y] < pitch[x])
                {
                    uint8_t t = pitch[x];
                    pitch[x] = pitch[y];
                    pitch[y] = t;
                    t = vel[x];
                    vel[x] = vel[y];
                    vel[y] = t;
                }
    }

    int total = n * s.arpOctaves;
    int idx = a.arpIdx++;
    int k = 0;
    switch (s.arpMode)
    {
        case kArpDown: k = total - 1 - (idx % total); break;
        case kArpUpDown:
        {
            int period = total > 1 ? 2 * total - 2 : 1;
            int m = idx % period;
            k = m < total ? m : period - m;
            break;
        }
        case kArpRandom: k = (int)((ape ? (r4 >> 8) : nextRandom()) % (uint32_t)total); break;
        default: k = idx % total; break; // up, as placed
    }

    int gate = rate * s.arpGate / 100;
    int outPitch = pitch[k % n] + 12 * (k / n);
    int outVel = vel[k % n];

    if (ape)
    {
        // the basic rhythm is fixed by the seed: the same rests every time,
        // whatever the amounts. Rhythm only adds doubles on top.
        if ((int)(r1 % 100) < 35)
            return false; // rest
        bool ratchet = (int)((r1 >> 8) % 100) < s.apeRhythm * 40 / 100;

        // gate length
        if (s.apeGate > 0)
        {
            int delta = (int)(r2 % (uint32_t)(2 * s.apeGate + 1)) - s.apeGate;
            gate = gate * (100 + delta) / 100;
        }

        // notes: up to half way only fifths, sevenths and octaves (keeps chords
        // intact); above half, other chord colours join in
        if ((int)(r3 % 100) < s.apeNotes * 60 / 100)
        {
            static const int8_t kSafe[6] = { 7, -5, 10, -2, 12, -12 };
            static const int8_t kWide[6] = { 3, 4, 5, 9, -3, 2 };
            bool wide = s.apeNotes > 50 && (int)((r3 >> 8) % 100) < (s.apeNotes - 50) * 2;
            int shifted = outPitch + (wide ? kWide[(r3 >> 16) % 6] : kSafe[(r3 >> 16) % 6]);
            if (shifted >= 0 && shifted <= 127)
                outPitch = shifted;
        }

        if (ratchet && rate >= 12)
        {
            a.ratchetIn = (int16_t)(rate / 2);
            a.ratchetPitch = (uint8_t)clampInt(outPitch, 0, 127);
            a.ratchetVel = (uint8_t)clampInt(outVel * 3 / 4, 1, 127);
            a.ratchetGate = (int16_t)clampInt(gate / 2, 2, rate / 2);
            gate = clampInt(gate, 2, rate / 2);
        }
    }

    out.pitch = (uint8_t)clampInt(outPitch, 0, 127);
    out.velocity = (uint8_t)clampInt(outVel, 1, 127);
    // an arp note always ends before the next one starts: notes never overlap
    out.gate = (int16_t)clampInt(gate, 2, rate);
    return true;
}

} // namespace

// =====================================================================
// data access
// =====================================================================

bool hasHeader(const Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return false;
    Header h;
    return readHeader(p, track, h);
}

TrackType getTrackType(const Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return TrackType::Drum;
    Header h = headerOrDefault(p, track);
    if (h.flags & kHeaderFlagMelodic)
        return TrackType::Melodic;
    return (h.flags & kHeaderFlagBongo) ? TrackType::Bongo : TrackType::Drum;
}

const char* const kTrackKindNames[(int)TrackKind::Count] = { "Drum", "BONOBONGO", "Slice", "Stretch", "Melodic" };

bool isStretchSound(uint8_t instrument)
{
    if (!isSampleInstrument(instrument))
        return false;
    const strInstrument& in = mtProject.instrument[instrument];
    return in.isActive == 1 && in.playMode == playModeStretch;
}

TrackKind trackKind(const Sequencer::strPattern* p, int track)
{
    const TrackType t = getTrackType(p, track);
    if (t == TrackType::Bongo)
        return TrackKind::Bongo;
    if (isSliceTrack(p, track))
        return TrackKind::Slice;
    if (t == TrackType::Melodic)
        return isStretchSound(getSound(p, track)) ? TrackKind::Stretch : TrackKind::Melodic;
    return TrackKind::Drum;
}

void setTrackType(Sequencer::strPattern* p, int track, TrackType type)
{
    if (!validTrack(track) || p == nullptr)
        return;
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    h.flags &= (uint8_t)~kHeaderFlagBongo;
    if (type == TrackType::Bongo)
        h.flags = (uint8_t)((h.flags | kHeaderFlagBongo) & ~kHeaderFlagMelodic);
    else if (type == TrackType::Melodic)
    {
        h.flags |= kHeaderFlagMelodic;
        if (h.flags & kHeaderFlagDrumSteps)
        {
            // ratchets and step samples are no slides, accents or envelopes
            for (int i = 0; i < h.count; i++)
            {
                Note n;
                loadNote(p, track, i, n);
                n.flags &= 0x03;
                storeNote(p, track, i, n);
            }
            h.flags &= (uint8_t)~kHeaderFlagDrumSteps;
        }
    }
    else
        h.flags &= (uint8_t)~kHeaderFlagMelodic;
    writeHeaderLocked(p, track, h);
    g_def.melodic[track] = (uint8_t)type;
}

bool isMelodic(const Sequencer::strPattern* p, int track)
{
    return getTrackType(p, track) == TrackType::Melodic;
}

bool drumStepsOn(const Sequencer::strPattern* p, int track)
{
    Header h;
    return validTrack(track) && p != nullptr && readHeader(p, track, h) && (h.flags & kHeaderFlagDrumSteps) &&
           !(h.flags & kHeaderFlagMelodic);
}

void enableDrumSteps(Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr || drumStepsOn(p, track))
        return;
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    writeHeaderLocked(p, track, h); // the first header write clears the track: before the notes
    // whatever melodic bits the notes still carry would read as ratchets / samples
    for (int i = 0; i < h.count; i++)
    {
        Note n;
        loadNote(p, track, i, n);
        n.flags &= 0x03;
        storeNote(p, track, i, n);
    }
    h.flags |= kHeaderFlagDrumSteps;
    writeHeaderLocked(p, track, h);
}

// ---- per-step effects (drum tracks) ----

namespace
{
constexpr int8_t kStepFxMark = 0x47;   // in the stock step's micromove byte: "GibGob step effects here"
constexpr int8_t kStepLockMark = 0x48; // ... "BONOBONGO parameter locks here"
}

const char* const kStepFxNames[kStepFxCount] = { "Off",     "Delay",  "Reverb", "Crush",   "Reverse", "Lowpass",
                                                 "Highpass", "Bandpass", "Drive", "Pan",     "Pitch up", "Pitch drop",
                                                 "Start",   "Vibrato", "Wobble", "Tremolo" };

const char* const kSliceFxNames[kSliceFxCount] = { "Roll", "Reverse", "Pitch", "Filter",
                                                   "Stretch", "Gate",    "Crush", "Fade" };
static const uint8_t kSliceRollTicks[5] = { 48, 32, 24, 16, 12 }; // 1/16, 1/16T, 1/32, 1/32T, 1/64
static const char* const kSliceRollNames[5] = { "1/16", "1/16T", "1/32", "1/32T", "1/64" };

static int sliceRollIndex(int setting)
{
    return clampInt(setting * 5 / 128, 0, 4);
}
// Stretch: the slice's time (pitch untouched), slower ... faster
static const float kSliceStretch[8] = { 0.25f, 0.333f, 0.5f, 0.667f, 0.75f, 1.333f, 1.5f, 2.0f };
static const char* const kSliceStretchNames[8] = { "x4 long", "x3 long", "x2 long", "x1.5 long",
                                                    "x1.33 long", "x0.75", "x0.67", "x0.5" };
static int sliceStretchIndex(int setting)
{
    return clampInt(setting * 8 / 128, 0, 7);
}
static int slicePitchSemis(int setting)
{
    return clampInt((setting - 64) * 12 / 63, -12, 12);
}

uint8_t sliceFxDefault(int fx)
{
    switch (fx)
    {
        case kSfxRoll: return 60;    // 1/32
        case kSfxPitch: return 64 + 32; // +6 (a tritone up: it shows it is working)
        case kSfxFilter: return 30;  // low-pass, darker
        case kSfxStretch: return 40; // twice as long, same pitch
        case kSfxGate: return 40;    // about a third of a step
        case kSfxCrush: return 64;
        case kSfxFade: return 32;    // fade out
        default: return 100;
    }
}

void sliceFxSettingText(int fx, int setting, char* out, int outLen)
{
    setting = clampInt(setting, 1, 127);
    switch (fx)
    {
        case kSfxRoll: snprintf(out, (size_t)outLen, "%s", kSliceRollNames[sliceRollIndex(setting)]); break;
        case kSfxReverse: snprintf(out, (size_t)outLen, "on"); break;
        case kSfxPitch: snprintf(out, (size_t)outLen, "%+d", slicePitchSemis(setting)); break;
        case kSfxFilter:
            if (setting < 64)
                snprintf(out, (size_t)outLen, "LP %d", setting * 100 / 63);
            else
                snprintf(out, (size_t)outLen, "HP %d", (setting - 64) * 100 / 63);
            break;
        case kSfxStretch: snprintf(out, (size_t)outLen, "%s", kSliceStretchNames[sliceStretchIndex(setting)]); break;
        case kSfxGate: snprintf(out, (size_t)outLen, "%d%%", setting * 100 / 127); break;
        case kSfxCrush: snprintf(out, (size_t)outLen, "%d", setting * 100 / 127); break;
        case kSfxFade: snprintf(out, (size_t)outLen, "%s", setting < 64 ? "out" : "in"); break;
        default: snprintf(out, (size_t)outLen, "%d", setting); break;
    }
}

void setLiveSliceFx(int track, int fx, bool on, uint8_t setting)
{
    if (!validTrack(track) || fx < 0 || fx >= kSliceFxCount)
        return;
    SliceFxState& sx = s_sliceFx[track];
    sx.liveValue[fx] = setting;
    if (on && !(sx.live & (1u << fx)))
        sx.liveAge[fx] = 0;
    sx.live = on ? (uint8_t)(sx.live | (1u << fx)) : (uint8_t)(sx.live & ~(1u << fx));
}

// the effect `fx` on now? (an FX note, or held live); its setting and how far along (0..1)
static bool sliceFxOn(const SliceFxState& sx, int fx, uint8_t& value, float& along, uint16_t& age)
{
    if (sx.left[fx] > 0)
    {
        value = sx.value[fx];
        age = sx.age[fx];
        along = sx.len[fx] > 0 ? (float)sx.age[fx] / (float)sx.len[fx] : 0.0f;
        return true;
    }
    if (sx.live & (1u << fx))
    {
        value = sx.liveValue[fx];
        age = sx.liveAge[fx];
        along = 0.5f;
        return true;
    }
    return false;
}

// a slice hit with the FX lane's effects: up to 2 engine effects, the length, the velocity
static void sliceFxForHit(const SliceFxState& sx, uint8_t* fx, int& length, bool& oneShot, uint8_t& velocity)
{
    using F = Sequencer::strFxConsts;
    fx[0] = fx[1] = fx[2] = fx[3] = 0;
    int k = 0;
    auto add = [&](uint8_t type, int v) {
        if (k >= 2)
            return;
        fx[2 * k] = type;
        fx[2 * k + 1] = (uint8_t)clampInt(v, sequencer.getFxMin(type), sequencer.getFxMax(type));
        k++;
    };
    uint8_t v;
    float along;
    uint16_t age;
    if (sliceFxOn(sx, kSfxReverse, v, along, age))
        add(F::FX_TYPE_REVERSE_PLAYBACK, sequencer.getFxMax(F::FX_TYPE_REVERSE_PLAYBACK));
    int semis = 0;
    if (sliceFxOn(sx, kSfxPitch, v, along, age))
        semis += slicePitchSemis(v);
    // Stretch: the classic jungle time stretch, the pitch stays (the voice does it; the slice plays on
    // to its end, so a longer slice is not cut by the note)
    s_nextJungle = 0.0f;
    if (sliceFxOn(sx, kSfxStretch, v, along, age))
    {
        s_nextJungle = kSliceStretch[sliceStretchIndex(v)];
        if (s_nextJungle < 1.0f)
            oneShot = true;
    }
    if (semis != 0)
    {
        // the tune effect: its middle is no change, the range is +-24 semitones
        const int lo = sequencer.getFxMin(F::FX_TYPE_TUNE), hi = sequencer.getFxMax(F::FX_TYPE_TUNE);
        add(F::FX_TYPE_TUNE, (lo + hi) / 2 + clampInt(semis, -24, 24) * (hi - lo) / 48);
    }
    if (sliceFxOn(sx, kSfxFilter, v, along, age))
    {
        const bool low = v < 64;
        const uint8_t type = low ? F::FX_TYPE_FILTER_LOWPASS : F::FX_TYPE_FILTER_HIGHPASS;
        const int lo = sequencer.getFxMin(type), hi = sequencer.getFxMax(type);
        const int amount = low ? v : v - 64; // 0..63
        add(type, lo + (hi - lo) * amount / 63);
    }
    if (sliceFxOn(sx, kSfxCrush, v, along, age))
    {
        // more crush = fewer bits
        const int lo = sequencer.getFxMin(F::FX_TYPE_BIT_DEPTH), hi = sequencer.getFxMax(F::FX_TYPE_BIT_DEPTH);
        add(F::FX_TYPE_BIT_DEPTH, hi - (hi - lo) * v / 127);
    }
    if (sliceFxOn(sx, kSfxGate, v, along, age))
    {
        length = clampInt(kTicksPerStep * v / 127, 3, length);
        oneShot = false;
    }
    if (sliceFxOn(sx, kSfxFade, v, along, age))
    {
        const float g = v < 64 ? 1.0f - along : along;
        velocity = (uint8_t)clampInt((int)((float)velocity * (0.08f + 0.92f * g) + 0.5f), 1, 127);
    }
}

const char* const kStepFxShort[kStepFxCount] = { "-",  "Dly", "Rvb", "Crsh", "Rev", "LP",  "HP",  "BP",
                                                 "Drv", "Pan", "Up",  "Drop", "Strt", "Vib", "Wob", "Trem" };

uint8_t stepFxEngineType(int kind)
{
    using F = Sequencer::strFxConsts;
    switch (kind)
    {
        case kStepFxDelay: return F::FX_TYPE_DELAY_SEND;
        case kStepFxReverb: return F::FX_TYPE_REVERB_SEND;
        case kStepFxCrush: return F::FX_TYPE_BIT_DEPTH;
        case kStepFxReverse: return F::FX_TYPE_REVERSE_PLAYBACK;
        case kStepFxLowpass: return F::FX_TYPE_FILTER_LOWPASS;
        case kStepFxHighpass: return F::FX_TYPE_FILTER_HIGHPASS;
        case kStepFxBandpass: return F::FX_TYPE_FILTER_BANDPASS;
        case kStepFxDrive: return F::FX_TYPE_OVERDRIVE;
        case kStepFxPan: return F::FX_TYPE_PANNING;
        case kStepFxPitchUp: return F::FX_TYPE_SLIDE_UP;
        case kStepFxPitchDown: return F::FX_TYPE_SLIDE_DOWN;
        case kStepFxStart: return F::FX_TYPE_POSITION;
        case kStepFxVibrato: return F::FX_TYPE_FINETUNE_LFO;
        case kStepFxWobble: return F::FX_TYPE_FILTER_LFO;
        case kStepFxTremolo: return F::FX_TYPE_VOLUME_LFO;
        default: return 0;
    }
}

int stepFxMin(int kind)
{
    const uint8_t t = stepFxEngineType(kind);
    if (kind == kStepFxReverse)
        return 1; // just on
    return t ? clampInt(sequencer.getFxMin(t), 0, 255) : 0;
}

int stepFxMax(int kind)
{
    const uint8_t t = stepFxEngineType(kind);
    return t ? clampInt(sequencer.getFxMax(t), 0, 255) : 0;
}

int stepFxDefault(int kind)
{
    const int lo = stepFxMin(kind), hi = stepFxMax(kind);
    switch (kind)
    {
        case kStepFxDelay:
        case kStepFxReverb: return clampInt(lo + (hi - lo) * 40 / 100, lo, hi); // a good splash
        case kStepFxLowpass: return clampInt(lo + (hi - lo) * 35 / 100, lo, hi);
        case kStepFxHighpass: return clampInt(lo + (hi - lo) * 55 / 100, lo, hi);
        case kStepFxBandpass: return clampInt(lo + (hi - lo) / 2, lo, hi);
        case kStepFxPan: return clampInt(lo + (hi - lo) / 4, lo, hi); // left
        case kStepFxStart: return clampInt(lo + (hi - lo) / 4, lo, hi);
        case kStepFxReverse: return hi;
        default: return clampInt(lo + (hi - lo) / 2, lo, hi);
    }
}

void stepFxValueText(int kind, int value, char* out, int outLen)
{
    const int lo = stepFxMin(kind), hi = stepFxMax(kind);
    if (kind == kStepFxOff)
        snprintf(out, (size_t)outLen, "-");
    else if (kind == kStepFxReverse)
        snprintf(out, (size_t)outLen, "on");
    else if (kind == kStepFxPan)
    {
        const int mid = (lo + hi) / 2;
        if (value == mid)
            snprintf(out, (size_t)outLen, "C");
        else
            snprintf(out, (size_t)outLen, "%c%d", value < mid ? 'L' : 'R', value < mid ? mid - value : value - mid);
    }
    else
        snprintf(out, (size_t)outLen, "%d", value);
}

StepFx getStepFx(const Sequencer::strPattern* p, int track, int step)
{
    StepFx fx{ { kStepFxOff, kStepFxOff }, { 0, 0 }, kStepFxSetSample };
    if (!validTrack(track) || p == nullptr || step < 0 || step > Sequencer::MAXSTEP || !hasHeader(p, track))
        return fx;
    if (step < overflowSteps(p, track))
        return fx; // the step holds a note (overflow), no effects
    const auto& st = p->track[track].step[step];
    if ((st.micromove != kStepFxMark && st.micromove != kStepLockMark) || st.note != Sequencer::STEP_NOTE_EMPTY)
        return fx;
    const uint8_t kinds = (uint8_t)st.volume;
    if (st.micromove == kStepLockMark)
    {
        fx.set = kStepFxSetLocks;
        for (int i = 0; i < 2; i++)
        {
            const int k = i == 0 ? (kinds & 0x0F) : (kinds >> 4);
            if (k == 0)
                continue;
            fx.kind[i] = (uint8_t)k;
            fx.value[i] = (uint8_t)clampInt(st.fx[i].value, 0, kStepLockMax);
        }
        return fx;
    }
    for (int i = 0; i < 2; i++)
    {
        const int k = i == 0 ? (kinds & 0x0F) : (kinds >> 4);
        if (k <= kStepFxOff || k >= kStepFxCount)
            continue;
        fx.kind[i] = (uint8_t)k;
        fx.value[i] = (uint8_t)clampInt(st.fx[i].value, stepFxMin(k), stepFxMax(k));
    }
    return fx;
}

bool hasStepFx(const Sequencer::strPattern* p, int track, int step)
{
    const StepFx fx = getStepFx(p, track, step);
    return fx.kind[0] != kStepFxOff || fx.kind[1] != kStepFxOff;
}

void setStepFx(Sequencer::strPattern* p, int track, int step, const StepFx& fx)
{
    if (!validTrack(track) || p == nullptr || step < 0 || step > Sequencer::MAXSTEP)
        return;
    if (step < overflowSteps(p, track))
        return; // the step holds a note (overflow): no room for effects
    AudioLock lock;
    ensureHeaderLocked(p, track);
    auto& st = p->track[track].step[step];
    // the step stays an empty tracker step: only its spare bytes carry the effects
    st.note = Sequencer::STEP_NOTE_EMPTY;
    st.instrument = 0;
    st.fx[0].type = 0;
    st.fx[1].type = 0;
    const bool any = fx.kind[0] != kStepFxOff || fx.kind[1] != kStepFxOff;
    if (!any)
    {
        st.fx[0].value = st.fx[1].value = 0;
        st.volume = Sequencer::STEP_VELO_DEFAULT;
        st.micromove = -1;
        return;
    }
    uint8_t kinds = 0;
    const bool locks = fx.set == kStepFxSetLocks;
    for (int i = 0; i < 2; i++)
    {
        const int k = fx.kind[i] < 16 && (locks || fx.kind[i] < kStepFxCount) ? (int)fx.kind[i] : (int)kStepFxOff;
        kinds |= (uint8_t)(k << (4 * i));
        if (locks)
            st.fx[i].value = k == 0 ? 0 : (uint8_t)clampInt(fx.value[i], 0, kStepLockMax);
        else
            st.fx[i].value = k == kStepFxOff ? 0 : (uint8_t)clampInt(fx.value[i], stepFxMin(k), stepFxMax(k));
    }
    st.volume = (int8_t)kinds;
    st.micromove = locks ? kStepLockMark : kStepFxMark;
}

void clearAllStepFx(Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr || !hasHeader(p, track))
        return;
    const StepFx none{ { kStepFxOff, kStepFxOff }, { 0, 0 }, kStepFxSetSample };
    for (int s = overflowSteps(p, track); s <= Sequencer::MAXSTEP; s++)
        if (p->track[track].step[s].micromove == kStepFxMark || p->track[track].step[s].micromove == kStepLockMark)
            setStepFx(p, track, s, none);
}

int altSample(const Sequencer::strPattern* p, int track, int k)
{
    Header h;
    if (k < 1 || k > kAltSamples || !validTrack(track) || p == nullptr || !readHeader(p, track, h) ||
        h.reserved != kAltMapMagic)
        return -1;
    const uint8_t v = rawBytes(p, track)[kSlotSliceMap * kSlotBytes + k - 1];
    return v == 0 ? -1 : v - 1;
}

int altSlotFor(Sequencer::strPattern* p, int track, uint8_t instrument)
{
    if (!validTrack(track) || p == nullptr)
        return -1;
    if (instrument == getSound(p, track))
        return 0;
    for (int k = 1; k <= kAltSamples; k++)
        if (altSample(p, track, k) == instrument)
            return k;
    // a free slot, or one that no note of the track uses any more
    bool used[kAltSamples + 1] = { false };
    for (int i = 0; i < noteCount(p, track); i++)
        used[noteSample(getNote(p, track, i))] = true;
    int slot = -1;
    for (int k = 1; k <= kAltSamples && slot < 0; k++)
        if (altSample(p, track, k) < 0)
            slot = k;
    for (int k = 1; k <= kAltSamples && slot < 0; k++)
        if (!used[k])
            slot = k;
    if (slot < 0)
        return -1;
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    writeHeaderLocked(p, track, h);
    uint8_t* m = rawBytes(p, track) + kSlotSliceMap * kSlotBytes;
    if (h.reserved != kAltMapMagic)
    {
        memset(m, 0, kSlotBytes); // the slot held a note or slice map before: start empty
        h.reserved = kAltMapMagic;
        writeHeaderLocked(p, track, h);
    }
    m[slot - 1] = (uint8_t)(instrument + 1);
    return slot;
}

bool isSliceTrack(const Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return false;
    return isBeatSliceSound(getSound(p, track));
}

int sliceCount(const Sequencer::strPattern* p, int track)
{
    if (!isSliceTrack(p, track))
        return 0;
    int n = mtProject.instrument[getSound(p, track)].sliceNumber;
    return n > MAX_SLICE_NUMBER ? MAX_SLICE_NUMBER : n;
}

int sliceForButton(const Sequencer::strPattern* p, int track, int button)
{
    button &= 7;
    int slice = button;
    if (validTrack(track) && p != nullptr)
    {
        slice = g_def.sliceMap[track][button];
        Header h;
        if (readHeader(p, track, h))
        {
            const uint8_t* m = rawBytes(p, track) + kSlotSliceMap * kSlotBytes;
            if (h.reserved == kSliceMapMagic && m[button] != 0)
                slice = m[button] - 1;
        }
    }
    const int n = sliceCount(p, track);
    if (n > 0 && slice >= n)
        slice = n - 1;
    return slice < 0 ? 0 : slice;
}

uint8_t laneNote(const Sequencer::strPattern* p, int track)
{
    if (isSliceTrack(p, track))
        return (uint8_t)(kFirstSliceNote + sliceForButton(p, track, 0));
    return getSettings(p, track).baseNote;
}

void setSliceForButton(Sequencer::strPattern* p, int track, int button, int slice)
{
    if (!validTrack(track) || p == nullptr)
        return;
    button &= 7;
    slice = clampInt(slice, 0, MAX_SLICE_NUMBER - 1);
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    // the first header write clears the track: do it before the map
    writeHeaderLocked(p, track, h);
    uint8_t* m = rawBytes(p, track) + kSlotSliceMap * kSlotBytes;
    if (h.reserved != kSliceMapMagic)
    {
        // first time on this track: start from the defaults
        for (int b = 0; b < 8; b++)
            m[b] = (uint8_t)(g_def.sliceMap[track][b] + 1);
        h.reserved = kSliceMapMagic;
    }
    m[button] = (uint8_t)(slice + 1);
    writeHeaderLocked(p, track, h);
    g_def.sliceMap[track][button] = (uint8_t)slice;
}

int buttonNote(const Sequencer::strPattern* p, int track, int button)
{
    static const int kMinor[8] = { 0, 2, 3, 5, 7, 8, 10, 12 };
    button &= 7;
    if (!validTrack(track))
        return kDefaultBaseNote + kMinor[button];
    if (p != nullptr)
    {
        Header h;
        if (readHeader(p, track, h) && h.reserved == kNoteMapMagic)
        {
            const uint8_t* m = rawBytes(p, track) + kSlotSliceMap * kSlotBytes;
            if (m[button] != 0)
                return m[button] - 1;
        }
    }
    if (g_def.noteMap[track][button] != 0)
        return g_def.noteMap[track][button] - 1;
    const int base = p != nullptr ? getSettings(p, track).baseNote : kDefaultBaseNote;
    return clampInt(base + kMinor[button], 0, 127);
}

void setButtonNote(Sequencer::strPattern* p, int track, int button, int note)
{
    if (!validTrack(track) || p == nullptr)
        return;
    button &= 7;
    note = clampInt(note, 0, 127);
    uint8_t all[8];
    for (int b = 0; b < 8; b++)
        all[b] = (uint8_t)(b == button ? note : buttonNote(p, track, b));
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    // the first header write clears the track: do it before the map
    writeHeaderLocked(p, track, h);
    uint8_t* m = rawBytes(p, track) + kSlotSliceMap * kSlotBytes;
    for (int b = 0; b < 8; b++)
    {
        m[b] = (uint8_t)(all[b] + 1);
        g_def.noteMap[track][b] = m[b];
    }
    h.reserved = kNoteMapMagic;
    writeHeaderLocked(p, track, h);
}

uint8_t getSound(const Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return 0;
    return instrumentOrDefault(headerOrDefault(p, track).sound, track);
}

void setSound(Sequencer::strPattern* p, int track, uint8_t instrument)
{
    if (!validTrack(track) || p == nullptr || instrument >= kTotalInstrumentsCount)
        return;
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    h.sound = instrument;
    writeHeaderLocked(p, track, h);
    g_def.sound[track] = instrument;
}

TrackSettings getSettings(const Sequencer::strPattern* p, int track)
{
    TrackSettings t;
    if (!validTrack(track) || p == nullptr)
        return t;
    Header h;
    if (!readHeader(p, track, h))
        return t;
    t = decodeSettings(rawBytes(p, track) + kSlotSettings * kSlotBytes, h);
    const Extras e = readExtras(rawBytes(p, track));
    t.apeSeed = e.seed;
    t.feel = decodeFeel(e.feelA, e.feelB);
    return t;
}

void setSettings(Sequencer::strPattern* p, int track, const TrackSettings& s)
{
    if (!validTrack(track) || p == nullptr)
        return;
    uint8_t enc[kSlotBytes];
    enc[0] = (uint8_t)(clampInt(s.baseNote, 0, 127) + 1);
    enc[1] = s.arpMode < kArpModeCount ? s.arpMode : (uint8_t)kArpOff;
    enc[2] = (uint8_t)(clampInt(s.arpRate, 0, kArpRateCount - 1) + 1);
    enc[3] = (uint8_t)clampInt(s.arpOctaves, 1, 4);
    enc[4] = (uint8_t)clampInt(s.arpGate, 10, 100);
    enc[5] = (uint8_t)(clampInt(s.apeRhythm, 0, 100) + 1);
    enc[6] = (uint8_t)(clampInt(s.apeGate, 0, 100) + 1);
    enc[7] = (uint8_t)(clampInt(s.apeNotes, 0, 100) + 1);

    AudioLock lock;
    Header h = headerOrDefault(p, track);
    if (s.apeOn)
        h.arpFlags |= kArpFlagApe;
    else
        h.arpFlags &= (uint8_t)~kArpFlagApe;
    writeHeaderLocked(p, track, h);
    memcpy(rawBytes(p, track) + kSlotSettings * kSlotBytes, enc, kSlotBytes);
    Extras e = readExtras(rawBytes(p, track));
    e.seed = s.apeSeed;
    encodeFeel(s.feel, e.feelA, e.feelB);
    writeExtrasLocked(rawBytes(p, track), e);
}

static bool readStoredChord(const Sequencer::strPattern* p, int idx, PaletteChord& c)
{
    int track = idx / 2;
    Header h;
    if (!readHeader(p, track, h))
        return false;
    const uint8_t* s = rawBytes(p, track) + kSlotPalette * kSlotBytes + (idx % 2) * 4;
    if (s[0] == 0)
        return false;
    c.root = (uint8_t)clampInt(s[0] - 1, 0, 127);
    c.type = (s[1] < kChordTypeCount || isJ6ChordType(s[1])) ? s[1] : 0;
    c.inversion = s[2] < kMaxChordNotes ? s[2] : 0;
    c.voicing = s[3] < (isJ6ChordType(c.type) ? 12 : kVoicingCount) ? s[3] : 0;
    return true;
}

PaletteChord getPaletteChord(const Sequencer::strPattern* p, int idx)
{
    idx = clampInt(idx, 0, kPaletteSize - 1);
    PaletteChord c;
    if (p != nullptr && readStoredChord(p, idx, c))
        return c;
    return g_def.palette[idx];
}

void setPaletteChord(Sequencer::strPattern* p, int idx, const PaletteChord& chord)
{
    if (p == nullptr || idx < 0 || idx >= kPaletteSize)
        return;

    // store the whole palette in this pattern so it is saved with it
    PaletteChord all[kPaletteSize];
    for (int i = 0; i < kPaletteSize; i++)
        all[i] = (i == idx) ? chord : getPaletteChord(p, i);

    AudioLock lock;
    for (int i = 0; i < kPaletteSize; i++)
    {
        int track = i / 2;
        ensureHeaderLocked(p, track);
        uint8_t* s = rawBytes(p, track) + kSlotPalette * kSlotBytes + (i % 2) * 4;
        s[0] = (uint8_t)(clampInt(all[i].root, 0, 127) + 1);
        const bool j6 = isJ6ChordType(all[i].type);
        s[1] = (all[i].type < kChordTypeCount || j6) ? all[i].type : 0;
        s[2] = all[i].inversion;
        s[3] = all[i].voicing < (j6 ? 12 : kVoicingCount) ? all[i].voicing : 0;
        g_def.palette[i] = all[i];
    }
}

int chordLockNotes(const Sequencer::strPattern* p, int slot, uint8_t pitch, uint8_t* out)
{
    if (slot < 1 || slot > kChordLockSlots || g_paletteChordNotes == nullptr || out == nullptr)
        return 0;
    uint8_t notes[kMaxChordNotes];
    const int n = g_paletteChordNotes(getPaletteChord(p, slot - 1), notes, kMaxChordNotes);
    if (n <= 0)
        return 0;
    // low to high
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && notes[k] < notes[k - 1]; k--)
        {
            const uint8_t t = notes[k];
            notes[k] = notes[k - 1];
            notes[k - 1] = t;
        }
    const int count = n < kChordLockMax ? n : kChordLockMax;
    for (int i = 0; i < count; i++)
        out[i] = (uint8_t)clampInt((int)pitch + notes[i] - notes[0], 0, 127);
    return count;
}

int noteCount(const Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return 0;
    Header h;
    if (!readHeader(p, track, h))
        return 0;
    return h.count;
}

Note getNote(const Sequencer::strPattern* p, int track, int idx)
{
    Note n{};
    if (idx < 0 || idx >= noteCount(p, track))
        return n;
    loadNote(p, track, idx, n);
    return n;
}

void setNote(Sequencer::strPattern* p, int track, int idx, const Note& n)
{
    if (idx < 0 || idx >= noteCount(p, track))
        return;
    AudioLock lock;
    storeNote(p, track, idx, n);
}

int addNote(Sequencer::strPattern* p, int track, const Note& n)
{
    if (!validTrack(track) || p == nullptr)
        return -1;
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    if (h.count >= kMaxNotes)
        return -1;
    int idx = h.count;
    // past the first 123: the tracker step must be free (no step effects on it)
    if (idx >= kMainNotes)
    {
        const auto& st = p->track[track].step[idx - kMainNotes];
        if (st.micromove == kStepFxMark || st.micromove == kStepLockMark)
            return -1;
    }
    writeHeaderLocked(p, track, h); // makes sure the track is initialised
    storeNote(p, track, idx, n);
    h.count++;
    memcpy(rawBytes(p, track), &h, sizeof(Header));
    return idx;
}

void removeNote(Sequencer::strPattern* p, int track, int idx)
{
    if (!validTrack(track) || p == nullptr)
        return;
    AudioLock lock;
    Header h;
    if (!readHeader(p, track, h))
        return;
    int count = h.count;
    if (idx < 0 || idx >= count)
        return;
    // the main ones by memmove, then any overflow ones one by one
    const int mainEnd = count < kMainNotes ? count : kMainNotes;
    if (idx < mainEnd - 1)
        memmove(notePtr(p, track, idx), notePtr(p, track, idx + 1), (size_t)(mainEnd - idx - 1) * sizeof(Note));
    for (int i = idx > mainEnd - 1 ? idx : mainEnd - 1; i < count - 1; i++)
    {
        Note n;
        loadNote(p, track, i + 1, n);
        storeNote(p, track, i, n);
    }
    if (count - 1 >= kMainNotes)
        clearOverflowStep(p, track, count - 1 - kMainNotes);
    else
        memset(notePtr(p, track, count - 1), 0, sizeof(Note));
    h.count = (uint8_t)(count - 1);
    memcpy(rawBytes(p, track), &h, sizeof(Header));
}

void clearNotes(Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return;
    AudioLock lock;
    Header h = headerOrDefault(p, track);
    const int old = hasHeader(p, track) ? h.count : 0;
    for (int k = 0; k + kMainNotes < old; k++)
        clearOverflowStep(p, track, k);
    h.count = 0;
    writeHeaderLocked(p, track, h);
    memset(notePtr(p, track, 0), 0, kMainNotes * sizeof(Note));
}

int findNoteAt(const Sequencer::strPattern* p, int track, int tick, int pitch)
{
    int count = noteCount(p, track);
    for (int i = count - 1; i >= 0; i--)
    {
        Note n = getNote(p, track, i);
        if (n.pitch == pitch && tick >= n.start && tick < n.start + n.length)
            return i;
    }
    return -1;
}

void resetDefaults()
{
    g_def = kFactoryDefaults;
}

void adoptDefaults(const Sequencer::strPattern* p)
{
    if (p == nullptr)
        return;
    for (int t = 0; t < kTracks; t++)
    {
        Header h;
        if (readHeader(p, t, h))
        {
            g_def.melodic[t] = (h.flags & kHeaderFlagMelodic) ? 1 : ((h.flags & kHeaderFlagBongo) ? 2 : 0);
            g_def.sound[t] = instrumentOrDefault(h.sound, t);
            if (h.reserved == kSliceMapMagic)
            {
                const uint8_t* m = rawBytes(p, t) + kSlotSliceMap * kSlotBytes;
                for (int b = 0; b < 8; b++)
                    if (m[b] != 0)
                        g_def.sliceMap[t][b] = (uint8_t)(m[b] - 1);
            }
            else if (h.reserved == kNoteMapMagic)
            {
                const uint8_t* m = rawBytes(p, t) + kSlotSliceMap * kSlotBytes;
                for (int b = 0; b < 8; b++)
                    g_def.noteMap[t][b] = m[b];
            }
        }
    }
    for (int i = 0; i < kPaletteSize; i++)
    {
        PaletteChord c;
        if (readStoredChord(p, i, c))
            g_def.palette[i] = c;
    }
    if (p->swingRez >= 25.0f && p->swingRez <= 75.0f)
        g_def.swing = (uint8_t)(p->swingRez + 0.5f);
}

int patternSwing(const Sequencer::strPattern* p)
{
    if (p != nullptr && p->swingRez >= 25.0f && p->swingRez <= 75.0f)
        return (int)(p->swingRez + 0.5f);
    return g_def.swing;
}

void setPatternSwing(Sequencer::strPattern* p, int value)
{
    if (p == nullptr)
        return;
    value = clampInt(value, 25, 75);
    p->swingRez = (float)value;
    g_def.swing = (uint8_t)value;
}

// ---------------- note utilities ----------------
__NOINIT(EXTERNAL_RAM) static Note s_clip[kMaxNotes];
static int s_clipCount = -1;

void transposeNotes(Sequencer::strPattern* p, int track, int semitones)
{
    int count = noteCount(p, track);
    bool anySelected = false;
    for (int i = 0; i < count; i++)
        anySelected = anySelected || (getNote(p, track, i).flags & kNoteFlagSelected);
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        if (anySelected && !(n.flags & kNoteFlagSelected))
            continue;
        n.pitch = (uint8_t)clampInt(n.pitch + semitones, 0, 127);
        setNote(p, track, i, n);
    }
}

void legatoNotes(Sequencer::strPattern* p, int track)
{
    int count = noteCount(p, track);
    int trackTicks = trackSteps(p, track) * kTicksPerStep;
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        // the next later start, wrapping round to the first note of the loop
        int next = -1, first = trackTicks;
        for (int k = 0; k < count; k++)
        {
            int s = getNote(p, track, k).start;
            if (s > n.start && (next < 0 || s < next))
                next = s;
            if (s < first)
                first = s;
        }
        int len = next >= 0 ? next - n.start : trackTicks - n.start + first;
        n.length = (uint16_t)clampInt(len, 1, 0x7FFF);
        setNote(p, track, i, n);
    }
}

void reverseNotes(Sequencer::strPattern* p, int track)
{
    int count = noteCount(p, track);
    int trackTicks = trackSteps(p, track) * kTicksPerStep;
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        int len = n.length < trackTicks ? n.length : trackTicks;
        int start = trackTicks - (n.start + len);
        if (start < 0)
            start = 0;
        n.start = (uint16_t)clampInt(start, 0, trackTicks - 1);
        setNote(p, track, i, n);
    }
}

void copyNotes(const Sequencer::strPattern* p, int track, const int* indices, int count)
{
    if (count <= 0)
        return;
    int first = 0x7FFF;
    for (int i = 0; i < count; i++)
    {
        int s = getNote(p, track, indices[i]).start;
        if (s < first)
            first = s;
    }
    int n = 0;
    for (int i = 0; i < count && n < kMaxNotes; i++)
    {
        Note note = getNote(p, track, indices[i]);
        note.flags &= (uint8_t)~(kNoteFlagSelected | kNoteFlagRecording);
        note.start = (uint16_t)(note.start - first); // relative to the first note
        s_clip[n++] = note;
    }
    s_clipCount = n;
}

int pasteNotes(Sequencer::strPattern* p, int track, int tick)
{
    if (s_clipCount <= 0)
        return 0;
    int trackTicks = trackSteps(p, track) * kTicksPerStep;
    int pasted = 0;
    for (int i = 0; i < s_clipCount; i++)
    {
        Note n = s_clip[i];
        int start = tick + n.start;
        if (start >= trackTicks)
            continue; // past the end of the track
        n.start = (uint16_t)start;
        if (addNote(p, track, n) < 0)
            break;
        pasted++;
    }
    return pasted;
}

bool hasClipboard()
{
    return s_clipCount > 0;
}

int stepOffset(int start, int step, int trackTicks)
{
    int off = start - step * kTicksPerStep;
    if (step == 0 && start >= trackTicks - kTicksPerStep / 2)
        off = start - trackTicks; // step 1 nudged early sits at the end
    return off;
}

int startFromOffset(int step, int offset, int trackTicks)
{
    int start = step * kTicksPerStep + offset;
    if (start < 0)
        start += trackTicks;
    if (start >= trackTicks)
        start -= trackTicks;
    return clampInt(start, 0, trackTicks - 1);
}

bool belongsToStep(int start, int step, int trackTicks)
{
    int off = stepOffset(start, step, trackTicks);
    return off >= -kTicksPerStep / 2 && off < kTicksPerStep / 2;
}

void setQuantizedRecording(bool on)
{
    s_quantizedRec = on;
}

bool quantizedRecording()
{
    return s_quantizedRec;
}

// =====================================================================
// track length
// =====================================================================

int patternSteps(const Sequencer::strPattern* p)
{
    return p == nullptr ? 16 : masterSteps(p);
}

int trackSteps(const Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return 16;
    Header h;
    bool has = readHeader(p, track, h);
    return effectiveSteps(p, track, has ? &h : nullptr);
}

void setTrackSteps(Sequencer::strPattern* p, int track, int steps)
{
    if (!validTrack(track) || p == nullptr)
        return;
    steps = clampInt(steps, 1, kMaxTrackSteps);

    // every track keeps the length it has now; the pattern becomes as long as
    // the longest track. Tracks still holding old tracker steps (old projects)
    // keep following the pattern length.
    int master = masterSteps(p);
    int len[kTracks];
    bool legacy[kTracks];
    for (int t = 0; t < kTracks; t++)
    {
        Header h;
        bool has = readHeader(p, t, h);
        len[t] = effectiveSteps(p, t, has ? &h : nullptr);
        legacy[t] = false;
        if (!has && t != track)
        {
            for (int s = 0; s <= Sequencer::MAXSTEP && !legacy[t]; s++)
                legacy[t] = p->track[t].step[s].note >= 0;
        }
    }
    len[track] = steps;

    int newMaster = 1;
    for (int t = 0; t < kTracks; t++)
    {
        int l = legacy[t] ? master : len[t];
        if (l > newMaster)
            newMaster = l;
    }

    AudioLock lock;
    for (int t = 0; t < kTracks; t++)
    {
        if (legacy[t])
            continue;
        ensureHeaderLocked(p, t);
        Extras e = readExtras(rawBytes(p, t));
        e.steps = (uint8_t)len[t];
        writeExtrasLocked(rawBytes(p, t), e);
    }
    for (int t = 0; t < kAllTracks; t++)
        p->track[t].length = (uint8_t)(newMaster - 1);
}

bool duplicateTrack(Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return false;
    int steps = trackSteps(p, track);
    int count = noteCount(p, track);
    if (steps * 2 > kMaxTrackSteps || count * 2 > kMaxNotes)
        return false;
    int offset = steps * kTicksPerStep;
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        n.flags &= (uint8_t)~(kNoteFlagSelected | kNoteFlagRecording);
        n.start = (uint16_t)(n.start + offset);
        addNote(p, track, n);
    }
    // the steps' effects come along (drum tracks)
    for (int st = 0; st < steps; st++)
        if (hasStepFx(p, track, st))
            setStepFx(p, track, st + steps, getStepFx(p, track, st));
    setTrackSteps(p, track, steps * 2);
    return true;
}

// =====================================================================
// tools
// =====================================================================

void quantizeTrack(Sequencer::strPattern* p, int track, int strength)
{
    if (!validTrack(track) || p == nullptr)
        return;
    strength = clampInt(strength, 1, 10);
    int maxOff = (3 * (10 - strength) + 4) / 9; // 1 -> 3, 10 -> 0
    int trackTicks = trackSteps(p, track) * kTicksPerStep;
    int count = noteCount(p, track);
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        int grid = ((n.start + kTicksPerStep / 2) / kTicksPerStep) * kTicksPerStep;
        int off = clampInt((int)n.start - grid, -maxOff, maxOff);
        if (grid >= trackTicks)
            grid = 0; // rounded past the end: wraps to the start
        n.start = (uint16_t)clampInt(grid + off, 0, trackTicks - 1);
        setNote(p, track, i, n);
    }
}

void humanizeTrack(Sequencer::strPattern* p, int track, int amount)
{
    if (!validTrack(track) || p == nullptr)
        return;
    amount = clampInt(amount, 1, 10);
    int range = 3 + ((amount - 1) * 17 + 4) / 9; // 1 -> 3, 10 -> 20
    int trackTicks = trackSteps(p, track) * kTicksPerStep;
    int count = noteCount(p, track);
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        int delta = (int)(nextRandom() % (uint32_t)(2 * range + 1)) - range;
        n.start = (uint16_t)clampInt((int)n.start + delta, 0, trackTicks - 1);
        setNote(p, track, i, n);
    }
}

// a track the bassline listens to: melodic (not a Stretch or Slice sample: loops are not
// harmony), not the bass track itself, and picked in the menu's Tracks mask
bool harmonySource(const Sequencer::strPattern* p, int track, int u, uint8_t sources)
{
    return u != track && validTrack(u) && (sources & (1u << u)) && trackKind(p, u) == TrackKind::Melodic &&
           !isSliceTrack(p, u);
}

// pitch classes (bit mask of 12) that the source tracks play at `tick`
static uint16_t notePitchClasses(const Sequencer::strPattern* p, int track, const Note& n);
static uint16_t pitchClassesAt(const Sequencer::strPattern* p, int track, int tick, bool anyTime, uint8_t sources)
{
    uint16_t mask = 0;
    for (int u = 0; u < kTracks; u++)
    {
        if (!harmonySource(p, track, u, sources))
            continue;
        int uTicks = trackSteps(p, u) * kTicksPerStep;
        int t = tick % uTicks;
        int count = noteCount(p, u);
        for (int i = 0; i < count; i++)
        {
            Note n = getNote(p, u, i);
            bool on = anyTime || (t >= n.start && t < n.start + n.length) ||
                      (n.start + n.length > uTicks && t < n.start + n.length - uTicks);
            if (on)
                mask |= notePitchClasses(p, u, n);
        }
    }
    return mask;
}

// the pitch classes a note sounds: its own, or on a chord synth the whole chord it carries
static uint16_t notePitchClasses(const Sequencer::strPattern* p, int track, const Note& n)
{
    uint16_t m = (uint16_t)(1u << (n.pitch % 12));
    const int slot = noteChordSlot(n);
    if (slot > 0 && g_chordSynth != nullptr && g_chordSynth(getSound(p, track)) == kChordSynthLocks)
    {
        uint8_t chord[kChordLockMax];
        const int c = chordLockNotes(p, slot, n.pitch, chord);
        for (int i = 0; i < c; i++)
            m |= (uint16_t)(1u << (chord[i] % 12));
    }
    return m;
}

// The harmony of the moment at `tick`: per other melodic track, the notes sounding then, or
// when nothing sounds, the notes of its latest onset before `tick` (wrapping round the track),
// so a chord still counts in the gap after a short stab and the next chord is not mixed in.
// mask: pitch classes; low: the lowest of those notes (-1: no notes anywhere).
struct Harmony
{
    uint16_t mask;
    int low;
};
static Harmony harmonyAt(const Sequencer::strPattern* p, int track, int tick, uint8_t sources)
{
    Harmony h{ 0, -1 };
    for (int u = 0; u < kTracks; u++)
    {
        if (!harmonySource(p, track, u, sources))
            continue;
        const int uTicks = trackSteps(p, u) * kTicksPerStep;
        if (uTicks <= 0)
            continue;
        const int t = tick % uTicks;
        const int count = noteCount(p, u);
        uint16_t on = 0;
        int onLow = -1;
        int bestDist = -1, bestStart = -1;
        for (int i = 0; i < count; i++)
        {
            const Note n = getNote(p, u, i);
            if ((t >= n.start && t < n.start + n.length) ||
                (n.start + n.length > uTicks && t < n.start + n.length - uTicks))
            {
                on |= notePitchClasses(p, u, n);
                if (onLow < 0 || n.pitch < onLow)
                    onLow = n.pitch;
            }
            const int dist = ((t - (int)n.start) % uTicks + uTicks) % uTicks;
            if (bestDist < 0 || dist < bestDist)
            {
                bestDist = dist;
                bestStart = n.start;
            }
        }
        if (on == 0 && bestStart >= 0)
        {
            for (int i = 0; i < count; i++)
            {
                const Note n = getNote(p, u, i);
                if (n.start != bestStart)
                    continue;
                on |= notePitchClasses(p, u, n);
                if (onLow < 0 || n.pitch < onLow)
                    onLow = n.pitch;
            }
        }
        h.mask |= on;
        if (onLow >= 0 && (h.low < 0 || onLow < h.low))
            h.low = onLow;
    }
    return h;
}

// a bass note does not ring on into a chord it clashes with: cut where its note leaves the harmony
static void cutAtChordChanges(Sequencer::strPattern* p, int track, uint8_t sources)
{
    const int count = noteCount(p, track);
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        const int pc = n.pitch % 12;
        const int end = n.start + n.length;
        for (int t = (n.start / kTicksPerStep + 1) * kTicksPerStep; t < end; t += kTicksPerStep)
        {
            const Harmony h = harmonyAt(p, track, t, sources);
            if (h.mask != 0 && !(h.mask & (1u << pc)))
            {
                n.length = (uint16_t)(t - n.start);
                setNote(p, track, i, n);
                // the next note no longer slides out of it
                for (int j = 0; j < count; j++)
                {
                    Note m = getNote(p, track, j);
                    if ((m.flags & kNoteFlagSlide) && m.start > n.start && m.start < end)
                    {
                        m.flags &= (uint8_t)~kNoteFlagSlide;
                        setNote(p, track, j, m);
                    }
                }
                break;
            }
        }
    }
}

void generateAcid(Sequencer::strPattern* p, int track, const AcidOptions& o)
{
    if (!validTrack(track) || p == nullptr)
        return;

    TrackSettings s = getSettings(p, track);
    int center = s.baseNote >= 24 ? s.baseNote - 24 : s.baseNote; // bass register
    int steps = trackSteps(p, track);
    const bool follow = !(o.notes == AcidNotes::Pick && o.pickedCount > 0);

    clearNotes(p, track);

    int prevIdx = -1;
    int density = clampInt(o.density, 1, 10) * 10;
    for (int step = 0; step < steps; step++)
    {
        if (!percent(density))
            continue;

        int pitch = center;
        if (o.notes == AcidNotes::Pick && o.pickedCount > 0)
        {
            pitch = o.picked[nextRandom() % o.pickedCount];
        }
        else
        {
            uint16_t mask = harmonyAt(p, track, step * kTicksPerStep, o.sources).mask;
            if (mask == 0)
            {
                // nothing to follow: minor pentatonic on the base note
                int root = center % 12;
                static const int kPenta[5] = { 0, 3, 5, 7, 10 };
                for (int k = 0; k < 5; k++)
                    mask |= (uint16_t)(1u << ((root + kPenta[k]) % 12));
            }
            int classes[12], nc = 0;
            for (int pc = 0; pc < 12; pc++)
                if (mask & (1u << pc))
                    classes[nc++] = pc;
            int pc = classes[nextRandom() % (uint32_t)nc];
            // the octave that lands closest to the bass register
            pitch = center - ((center - pc) % 12 + 12) % 12;
            if (center - pitch > 6)
                pitch += 12;
            if (percent(15))
                pitch += 12;
        }

        Note n{};
        n.start = (uint16_t)(step * kTicksPerStep);
        n.length = (uint16_t)(kTicksPerStep / 2);
        n.pitch = (uint8_t)clampInt(pitch, 0, 127);
        bool accent = percent(clampInt(o.accent, 0, 10) * 10);
        n.velocity = accent ? 118 : 88;
        if (accent)
            n.flags |= kNoteFlagAccent;
        if (percent(clampInt(o.envelope, 0, 10) * 10))
            setNoteEnv(n, 1 + (int)(nextRandom() % 15));

        if (prevIdx >= 0 && percent(clampInt(o.slide, 0, 10) * 10))
        {
            // slide: the note before is held into this one and this one glides
            Note prev = getNote(p, track, prevIdx);
            prev.length = (uint16_t)(n.start - prev.start + kTicksPerStep / 8);
            setNote(p, track, prevIdx, prev);
            n.flags |= kNoteFlagSlide;
        }

        int idx = addNote(p, track, n);
        if (idx < 0)
            break;
        prevIdx = idx;
    }
    if (follow)
        cutAtChordChanges(p, track, o.sources);
}

const char* const kBassStyleNames[kBassStyleCount] = { "Acid", "Bounce", "Garage", "Jungle", "Hiphop", "House", "Dub" };

namespace
{
// a style's bar: per 16th, the chance (0..9) of a hit, its length in 16ths, and what it plays:
// 'r' root, 'o' root an octave up, 'f' fifth, 'n' any note of the moment, '.' rest
struct BassBar
{
    uint8_t weight[16];
    uint8_t len[16];
    char degree[17];
    uint8_t slide;   // % chance of a slide into a note
    uint8_t gatePct; // the note's length in % of its slot
};
const BassBar kBassBars[kBassStyleCount] = {
    // Acid: (generateAcid)
    { {}, {}, "", 0, 0 },
    // Bounce: root on the beat, octave on the off-beat, pickups
    { { 9, 0, 8, 2, 7, 0, 8, 3, 9, 0, 8, 2, 7, 0, 8, 4 }, { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
      "r.on" "r.on" "r.on" "r.on", 0, 70 },
    // Garage: 2-step, syncopated, some slides
    { { 9, 0, 0, 6, 0, 0, 8, 0, 0, 0, 7, 4, 0, 0, 6, 2 }, { 3, 1, 1, 2, 1, 1, 3, 1, 1, 1, 1, 2, 1, 1, 2, 1 },
      "r..n" "..f." "..ro" "..nn", 25, 90 },
    // Jungle: long subs
    { { 9, 0, 0, 0, 0, 0, 5, 0, 0, 0, 8, 0, 0, 0, 4, 0 }, { 6, 1, 1, 1, 1, 1, 3, 1, 1, 1, 4, 1, 1, 1, 2, 1 },
      "r..." "..f." "..r." "..n.", 20, 95 },
    // Hiphop: boom-bap, laid back
    { { 9, 0, 0, 5, 0, 0, 0, 6, 4, 0, 7, 0, 0, 4, 0, 3 }, { 3, 1, 1, 2, 1, 1, 1, 1, 2, 1, 3, 1, 1, 2, 1, 1 },
      "r..n" "...n" "f.r." ".n.n", 10, 85 },
    // House: off-beat stabs
    { { 0, 0, 9, 0, 0, 0, 9, 3, 0, 0, 9, 0, 0, 0, 9, 3 }, { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
      "..r." "..oo" "..r." "..fn", 0, 60 },
    // Dub: roots and fifths with space
    { { 8, 0, 0, 7, 6, 0, 0, 0, 8, 0, 0, 6, 5, 0, 0, 0 }, { 3, 1, 1, 1, 2, 1, 1, 1, 3, 1, 1, 1, 2, 1, 1, 1 },
      "r..n" "f..." "r..n" "n...", 5, 90 },
};

// the octave of pitch class `pc` nearest the bass register
int nearCenter(int center, int pc)
{
    int pitch = center - ((center - pc) % 12 + 12) % 12;
    if (center - pitch > 6)
        pitch += 12;
    return pitch;
}
} // namespace

void generateBassline(Sequencer::strPattern* p, int track, const AcidOptions& o)
{
    if (!validTrack(track) || p == nullptr)
        return;
    if (o.style == kBassAcid || o.style >= kBassStyleCount)
    {
        generateAcid(p, track, o);
        return;
    }
    const BassBar& bar = kBassBars[o.style];
    TrackSettings s = getSettings(p, track);
    const int center = s.baseNote >= 24 ? s.baseNote - 24 : s.baseNote;
    const int steps = trackSteps(p, track);
    const bool pick = o.notes == AcidNotes::Pick && o.pickedCount > 0;
    int pickedLow = 127;
    for (int i = 0; i < o.pickedCount; i++)
        pickedLow = o.picked[i] < pickedLow ? o.picked[i] : pickedLow;
    const uint16_t anyMask = pitchClassesAt(p, track, 0, true, o.sources);
    // the root when nothing plays: the lowest note anywhere in the other tracks, else the base note
    int fallbackRoot = center % 12;
    for (int pc = 0; pc < 12; pc++)
        if (anyMask & (1u << pc))
        {
            fallbackRoot = pc;
            break;
        }

    clearNotes(p, track);
    const int density = clampInt(o.density, 1, 10);
    int prevIdx = -1;
    for (int step = 0; step < steps; step++)
    {
        const int k = step % 16;
        int chance = bar.weight[k] * 10 * density / 7;
        if (bar.weight[k] == 0)
            chance = density > 7 ? (density - 7) * 6 : 0; // busier: extra 16ths
        if (!percent(clampInt(chance, 0, 100)))
            continue;
        const int tick = step * kTicksPerStep;
        // the root and the notes of the moment
        int root;
        uint16_t mask;
        if (pick)
        {
            root = pickedLow;
            mask = 0;
        }
        else
        {
            const Harmony h = harmonyAt(p, track, tick, o.sources);
            root = nearCenter(center, h.low >= 0 ? h.low % 12 : fallbackRoot);
            mask = h.mask;
            if (mask == 0)
            {
                static const int kPenta[5] = { 0, 3, 5, 7, 10 };
                for (int j = 0; j < 5; j++)
                    mask |= (uint16_t)(1u << ((root % 12 + kPenta[j]) % 12));
            }
        }
        char d = bar.degree[k];
        if (d == '.' || d == 0)
            d = 'n';
        if (d == 'r' && percent(12))
            d = 'n'; // now and then another note on a root spot
        int pitch = root;
        switch (d)
        {
        case 'o': pitch = root + 12; break;
        case 'f':
            pitch = root + 7;
            if (!pick && !(mask & (1u << ((root + 7) % 12))))
            {
                // no fifth in the chord of the moment: its note nearest a fifth up
                int best = root, bestDist = 99;
                for (int pc = 0; pc < 12; pc++)
                {
                    if (!(mask & (1u << pc)) || pc == root % 12)
                        continue;
                    const int cand = root + ((pc - root % 12) % 12 + 12) % 12;
                    const int dist = cand > root + 7 ? cand - root - 7 : root + 7 - cand;
                    if (dist < bestDist)
                    {
                        bestDist = dist;
                        best = cand;
                    }
                }
                pitch = best;
            }
            if (pick)
            {
                // the picked note nearest a fifth up
                int best = root, bestDist = 99;
                for (int i = 0; i < o.pickedCount; i++)
                {
                    const int dist = o.picked[i] - (root + 7) < 0 ? root + 7 - o.picked[i] : o.picked[i] - (root + 7);
                    if (dist < bestDist)
                    {
                        bestDist = dist;
                        best = o.picked[i];
                    }
                }
                pitch = best;
            }
            break;
        case 'n':
            if (pick)
                pitch = o.picked[nextRandom() % o.pickedCount];
            else
            {
                int classes[12], nc = 0;
                for (int pc = 0; pc < 12; pc++)
                    if (mask & (1u << pc))
                        classes[nc++] = pc;
                pitch = nc ? nearCenter(center, classes[nextRandom() % (uint32_t)nc]) : root;
            }
            break;
        default: break;
        }
        Note n{};
        n.start = (uint16_t)tick;
        int lenSteps = bar.len[k] ? bar.len[k] : 1;
        if (step + lenSteps > steps)
            lenSteps = steps - step;
        n.length = (uint16_t)clampInt(lenSteps * kTicksPerStep * bar.gatePct / 100, kTicksPerStep / 4, 0x7FFF);
        n.pitch = (uint8_t)clampInt(pitch, 0, 127);
        const bool accent = bar.weight[k] >= 8 ? percent(clampInt(o.accent, 0, 10) * 10) : percent(clampInt(o.accent, 0, 10) * 4);
        n.velocity = (uint8_t)(accent ? 116 : (bar.weight[k] >= 7 ? 96 : 80));
        if (accent)
            n.flags |= kNoteFlagAccent;
        if (percent(clampInt(o.envelope, 0, 10) * 10))
            setNoteEnv(n, 1 + (int)(nextRandom() % 15));
        // a slide: the style's own feel, more with the Slide setting
        const int slideChance = bar.slide * clampInt(o.slide, 0, 10) / 3;
        if (prevIdx >= 0 && percent(clampInt(slideChance, 0, 90)))
        {
            Note prev = getNote(p, track, prevIdx);
            if (prev.start + prev.length >= n.start - kTicksPerStep)
            {
                prev.length = (uint16_t)(n.start - prev.start + kTicksPerStep / 8);
                setNote(p, track, prevIdx, prev);
                n.flags |= kNoteFlagSlide;
            }
        }
        // no overlap with the note before (a mono line)
        if (prevIdx >= 0 && !(n.flags & kNoteFlagSlide))
        {
            Note prev = getNote(p, track, prevIdx);
            if (prev.start + prev.length > n.start)
            {
                prev.length = (uint16_t)(n.start - prev.start);
                setNote(p, track, prevIdx, prev);
            }
        }
        const int idx = addNote(p, track, n);
        if (idx < 0)
            break;
        prevIdx = idx;
    }
    if (!pick)
        cutAtChordChanges(p, track, o.sources);
}

int renderArp(Sequencer::strPattern* p, int track)
{
    if (!validTrack(track) || p == nullptr)
        return 0;
    TrackSettings s = getSettings(p, track);
    if (s.arpMode == kArpOff)
        return 0;

    int srcSteps = trackSteps(p, track);
    int outSteps = srcSteps < 64 ? 64 : srcSteps;
    int srcTicks = srcSteps * kTicksPerStep;
    int masterTicks = masterSteps(p) * kTicksPerStep; // the track restarts with the pattern
    int outTicks = outSteps * kTicksPerStep;
    int rate = kArpRateTicks[s.arpRate];

    // copy of the source notes (they are replaced below)
    int count = noteCount(p, track);
    __NOINIT(EXTERNAL_RAM) static Note src[kMaxNotes]; // (UI only: off the stack)
    for (int i = 0; i < count; i++)
        src[i] = getNote(p, track, i);

    __NOINIT(EXTERNAL_RAM) static Note out[kMaxNotes];
    int outCount = 0;
    ArpState a{};
    for (int tick = 0; tick < outTicks && outCount < kMaxNotes; tick++)
    {
        ArpOut o;
        if (arpCountdown(a, o) && outCount < kMaxNotes)
        {
            Note n{};
            n.start = (uint16_t)tick;
            n.length = (uint16_t)clampInt(o.gate, 1, 0x7FFF);
            n.pitch = o.pitch;
            n.velocity = o.velocity;
            out[outCount++] = n;
        }
        int t = (tick % masterTicks) % srcTicks;
        for (int i = 0; i < count; i++)
        {
            if (src[i].start != t || src[i].length == 0)
                continue;
            int chance = src[i].chance();
            if (chance < 100 && !percent(chance))
                continue;
            addHeld(a, src[i].pitch, src[i].velocity ? src[i].velocity : 100, src[i].length);
        }
        if (a.heldCount > 0 && tick % rate == 0 && arpStep(a, s, (uint32_t)tick, o) && outCount < kMaxNotes)
        {
            Note n{};
            n.start = (uint16_t)tick;
            n.length = (uint16_t)o.gate;
            n.pitch = o.pitch;
            n.velocity = o.velocity;
            out[outCount++] = n;
        }
    }
    if (outCount == 0)
        return 0;

    clearNotes(p, track);
    for (int i = 0; i < outCount; i++)
        addNote(p, track, out[i]);
    s.arpMode = kArpOff;
    s.apeOn = false;
    setSettings(p, track, s);
    setTrackSteps(p, track, outSteps);
    return outCount;
}

void setLiveMetronome(bool on)
{
    s_liveMetronome = on;
}

bool liveMetronome()
{
    return s_liveMetronome;
}

Sequencer::strPattern* current()
{
    return sequencer.getActualPattern();
}

bool isMelodic(int track)
{
    return isMelodic(current(), track);
}

uint32_t random32()
{
    return nextRandom();
}

// =====================================================================
// playback (audio context)
// =====================================================================

volatile bool g_fillActive = false;

AUDIO_CORE_RAM void playMicroStep(int track, int tickInPattern, int patternTicks)
{
    ensureInit();
    if (!validTrack(track))
        return;
    (void)patternTicks;

    TrackPlayState& st = playState[track];
    uint32_t runTick = st.runTicks++;

    const Sequencer::strPattern* p = current();
    Header h;
    bool has = readHeader(p, track, h);
    int trackTicks = effectiveSteps(p, track, has ? &h : nullptr) * kTicksPerStep;
    int tick = tickInPattern % trackTicks;
    s_playTick[track] = tick;
    if (tick == 0 && runTick > 0)
        st.pass++; // round again
    if (g_trackTickHook != nullptr)
        g_trackTickHook(track, tick, trackTicks);
    automation::tick(mtProject.values.actualPattern, track, tick); // the track's automation lanes

    // 1. count down / release sounding notes and held arp notes
    for (auto& a : st.notes)
    {
        if (a.remaining < 0)
            continue;
        a.remaining--;
        if (a.remaining <= 0)
            releaseActive(track, a);
    }
    bool muted = mtProject.values.trackMute[track] != 0;

    ArpOut ratchet;
    bool ratchetNow = arpCountdown(st.arp, ratchet);

    if (muted || !has)
    {
        st.rollLeft = 0;
        for (int f = 0; f < kSliceFxCount; f++)
            s_sliceFx[track].left[f] = 0;
        return;
    }

    const uint8_t* raw = rawBytes(p, track);
    TrackSettings settings = decodeSettings(raw + kSlotSettings * kSlotBytes, h);
    settings.apeSeed = readExtras(raw).seed;
    uint8_t instrument = instrumentOrDefault(h.sound, track);
    // slice tracks play like drums: one chop at a time
    bool drum = !(h.flags & kHeaderFlagMelodic) || isBeatSliceSound(instrument);
    bool arp = settings.arpMode != kArpOff;

    // 2. second hit of a Go Ape double
    if (ratchetNow && arp)
        startNote(track, st, instrument, ratchet.pitch, ratchet.velocity, ratchet.gate, false);

    // 2b. a drum step's ratchet: is its next hit due? (played after the new
    // notes: a hit starting now ends the roll instead)
    const bool drumSteps = drum && (h.flags & kHeaderFlagDrumSteps) && !(h.flags & kHeaderFlagMelodic);
    const bool rollDue = st.rollLeft > 0 && --st.rollIn <= 0;

    // 3. notes that begin on this micro step

    // 3a. a slice track's FX lane: the effects that start now come on first,
    // so the slices starting at the same moment already get them
    const bool sliceTrk = drum && isSampleInstrument(instrument) && isBeatSliceSound(instrument);
    SliceFxState& sx = s_sliceFx[track];
    if (sliceTrk)
    {
        for (int i = 0; i < h.count; i++)
        {
            if (noteStartAt(p, track, i) != tick)
                continue;
            Note n;
            loadNote(p, track, i, n);
            if (n.length == 0 || !isSliceFxPitch(n.pitch))
                continue;
            const int chance = n.chance();
            if (chance < 100 && !percent(chance))
                continue;
            if (!condPasses(noteCond(n), st.pass))
                continue;
            const int fill = noteFill(n);
            if ((fill > 0 && !g_fillActive) || (fill < 0 && g_fillActive))
                continue;
            const int f = sliceFxOfPitch(n.pitch);
            sx.left[f] = (int16_t)clampInt(n.length, 1, 0x7FFF);
            sx.len[f] = n.length;
            sx.age[f] = 0;
            sx.value[f] = n.velocity ? n.velocity : 100;
        }
    }

    for (int i = 0; i < h.count; i++)
    {
        if (noteStartAt(p, track, i) != tick) // (most notes: the start alone)
            continue;
        Note n;
        loadNote(p, track, i, n);
        if (n.length == 0)
            continue;
        if (sliceTrk && isSliceFxPitch(n.pitch))
            continue; // an FX lane note: no sound of its own (3a)

        if (st.skipTick == tick)
        {
            bool skip = false;
            for (int k = 0; k < st.skipCount; k++)
                if (st.skipPitch[k] == n.pitch)
                {
                    skip = true;
                    st.skipPitch[k] = 0xFF; // only once
                }
            if (skip)
                continue;
        }

        int chance = n.chance();
        if (chance < 100 && !percent(chance))
            continue;
        if (!condPasses(noteCond(n), st.pass))
            continue;
        // fill marks: only in a fill / never in a fill
        const int fill = noteFill(n);
        if ((fill > 0 && !g_fillActive) || (fill < 0 && g_fillActive))
            continue;

        uint8_t velocity = n.velocity ? n.velocity : 100;
        if (arp)
        {
            addHeld(st.arp, n.pitch, velocity, n.length);
        }
        else
        {
            // drum tracks are monophonic: a new hit cuts the one before.
            // Hits of up to one step ring out until then; longer ones are gated.
            bool oneShot = drum && n.length <= kTicksPerStep;
            if (drum)
            {
                chokeTrack(track, st);
                st.rollLeft = 0; // a new hit ends a ratchet
            }
            if (drumSteps)
            {
                // the step's own sample (one of the track's extras), and its ratchet:
                // hits evenly spread over the note's length (whole steps)
                uint8_t ins = instrument;
                const int k = noteSample(n);
                if (k > 0)
                {
                    const uint8_t v = raw[kSlotSliceMap * kSlotBytes + k - 1];
                    if (h.reserved == kAltMapMagic && v != 0 && isSampleInstrument(v - 1) &&
                        mtProject.instrument[v - 1].isActive == 1)
                        ins = (uint8_t)(v - 1);
                }
                // the step's effects (FX1, FX2), for every hit of its ratchet too
                // (a step with BONOBONGO locks has no sample effects, and the other way round)
                const StepFx sfx = getStepFx(p, track, (n.start + kTicksPerStep / 2) / kTicksPerStep);
                const bool locks = sfx.set == kStepFxSetLocks;
                for (int k2 = 0; k2 < 2; k2++)
                {
                    st.rollFx[2 * k2] = locks ? 0 : stepFxEngineType(sfx.kind[k2]);
                    st.rollFx[2 * k2 + 1] = locks ? 0 : sfx.value[k2];
                    st.rollLocks[2 * k2] = locks ? sfx.kind[k2] : 0;
                    st.rollLocks[2 * k2 + 1] = locks ? sfx.value[k2] : 0;
                }
                const int hits = kRatchetHits[noteRatchet(n)];
                if (hits > 1)
                {
                    const int interval = kTicksPerStep / hits;
                    int span = (n.length + kTicksPerStep / 2) / kTicksPerStep;
                    span = span < 1 ? 1 : (span > 8 ? 8 : span);
                    startNote(track, st, ins, n.pitch, velocity, interval, true, 0, st.rollFx, st.rollLocks);
                    st.rollLeft = (int16_t)(span * hits - 1);
                    st.rollIn = (int16_t)interval;
                    st.rollInterval = (int16_t)interval;
                    st.rollPitch = n.pitch;
                    st.rollVel = velocity;
                    st.rollInstrument = ins;
                }
                else
                    startNote(track, st, ins, n.pitch, velocity, n.length, oneShot, 0, st.rollFx, st.rollLocks);
            }
            else if (sliceTrk)
            {
                // a slice, with whatever the FX lane has on now
                int length = n.length;
                bool one = oneShot;
                uint8_t vel = velocity;
                uint8_t fx[4];
                sliceFxForHit(sx, fx, length, one, vel);
                sx.lastPitch = n.pitch;
                sx.lastVel = velocity;
                startNote(track, st, instrument, n.pitch, vel, length, one, 0, fx);
            }
            else
            {
                // a chord synth's locked note: its palette chord goes with it
                const int slot = noteChordSlot(n);
                if (slot > 0 && g_chordSynth != nullptr && g_chordSynth(instrument) == kChordSynthLocks)
                    s_nextChordCount = chordLockNotes(p, slot, n.pitch, s_nextChord);
                startNote(track, st, instrument, n.pitch, velocity, n.length, oneShot, n.flags);
            }
        }
    }

    // 3b. Roll on: the slice playing is hit again at the roll's rate
    if (sliceTrk && !arp && sx.lastPitch >= kFirstSliceNote)
    {
        uint8_t v;
        float along;
        uint16_t age;
        if (sliceFxOn(sx, kSfxRoll, v, along, age) && age > 0 && age % kSliceRollTicks[sliceRollIndex(v)] == 0)
        {
            int length = kSliceRollTicks[sliceRollIndex(v)];
            bool one = true;
            uint8_t vel = sx.lastVel ? sx.lastVel : 100;
            uint8_t fx[4];
            sliceFxForHit(sx, fx, length, one, vel);
            chokeTrack(track, st);
            startNote(track, st, instrument, sx.lastPitch, vel, length, one, 0, fx);
        }
    }
    // the FX lane's effects count down
    if (sliceTrk)
    {
        for (int f = 0; f < kSliceFxCount; f++)
        {
            if (sx.left[f] > 0)
            {
                sx.left[f]--;
                sx.age[f]++;
            }
            if (sx.live & (1u << f))
                sx.liveAge[f]++;
        }
    }

    if (rollDue && st.rollLeft > 0)
    {
        chokeTrack(track, st);
        startNote(track, st, st.rollInstrument, st.rollPitch, st.rollVel, st.rollInterval, true, 0, st.rollFx, st.rollLocks);
        st.rollLeft--;
        st.rollIn = st.rollInterval;
    }

    if (st.skipTick == tick)
        st.skipTick = -1;

    // 4. arpeggiator clock: from the start of playback, so Go Ape sequences
    //    line up with the bars
    ArpOut o;
    if (arp && st.arp.heldCount > 0 && (runTick % kArpRateTicks[settings.arpRate]) == 0 &&
        arpStep(st.arp, settings, runTick, o))
    {
        startNote(track, st, instrument, o.pitch, o.velocity, o.gate, false);
    }
}

void stopTrack(int track)
{
    ensureInit();
    if (!validTrack(track))
        return;
    TrackPlayState& st = playState[track];
    for (auto& a : st.notes)
        if (a.remaining >= 0)
            releaseActive(track, a);
    st.arp.heldCount = 0;
    st.arp.ratchetIn = 0;
    st.rollLeft = 0;
    SliceFxState& sx = s_sliceFx[track];
    for (int f = 0; f < kSliceFxCount; f++)
        sx.left[f] = 0;
    sx.lastPitch = 0;
}

void stopAll()
{
    ensureInit();
    automation::stop(); // automated parameters back to the sounds' own values
    for (int t = 0; t < kTracks; t++)
    {
        stopTrack(t);
        playState[t].runTicks = 0; // the next playback starts its arp cycle fresh
        playState[t].pass = 0;
    }

    // silence every sample voice we started (ringing one-shots, loops)
    for (int v = 0; v < kTracks; v++)
    {
        // voices still marked "on" here belong to a key the user is holding
        if ((s_triggeredVoices & (1u << v)) && !voiceUse[v].on)
        {
            instrumentPlayer[v].noteOff();
            s_triggeredVoices &= (uint8_t)~(1u << v);
        }
        s_legacyPlayed[v] = false;
    }
}

int voiceOwner(int voice)
{
    if (voice < 0 || voice >= kTracks)
        return 0;
    return s_lastVoiceOwner[voice] >= 0 ? s_lastVoiceOwner[voice] : voice;
}

uint16_t soundingPitchClasses()
{
    if (!initDone)
        return 0;
    const Sequencer::strPattern* p = current();
    if (p == nullptr)
        return 0;
    uint16_t mask = 0;
    for (int u = 0; u < kTracks; u++)
    {
        if (!harmonySource(p, -1, u, 0xFF))
            continue;
        for (const auto& a : playState[u].notes)
            if (a.remaining >= 0)
                mask |= (uint16_t)(1u << (a.pitch % 12));
        const Audition& au = audition[u];
        if (au.on)
            for (int i = 0; i < au.count && i < kMaxChordNotes; i++)
                mask |= (uint16_t)(1u << (au.pitches[i] % 12));
    }
    return mask;
}

void markLegacyPlayed(int track)
{
    if (validTrack(track))
        s_legacyPlayed[track] = true;
}

int playheadTick(int track)
{
    if (!validTrack(track) || !sequencer.isPlay())
        return -1;
    return s_playTick[track];
}

int lastSyllable(int track)
{
    return validTrack(track) ? s_lastSyllable[track] : 0;
}

bool isSounding(int track)
{
    if (!validTrack(track) || !initDone)
        return false;
    if (audition[track].on)
        return true;
    for (const auto& a : playState[track].notes)
        if (a.remaining >= 0)
            return true;
    return false;
}

// =====================================================================
// live playing (UI context)
// =====================================================================

int auditionSounding(int track, uint8_t* out, int max)
{
    if (!validTrack(track) || !audition[track].on)
        return 0;
    const Audition& a = audition[track];
    int n = 0;
    for (int i = 0; i < a.count && n < max; i++)
        out[n++] = a.pitches[i];
    return n;
}

// a chord synth: the chord's lowest note, the chord's shape locked on it (Chord Canopy after dark)
void auditionLocked(int track, const uint8_t* chord, int count, uint8_t velocity)
{
    uint8_t sorted[kChordLockMax];
    int n = 0;
    for (int i = 0; i < count && n < kChordLockMax; i++)
    {
        int k = n++;
        for (; k > 0 && sorted[k - 1] > chord[i]; k--)
            sorted[k] = sorted[k - 1];
        sorted[k] = chord[i];
    }
    if (n == 0)
        return;
    auditionChordWith(track, -1, sorted, 1, velocity, sorted, n);
}

void auditionChord(int track, const uint8_t* pitches, int count, uint8_t velocity)
{
    auditionChordWith(track, -1, pitches, count, velocity);
}

void auditionSample(int track, uint8_t instrument, uint8_t pitch, uint8_t velocity)
{
    auditionChordWith(track, instrument, &pitch, 1, velocity);
}

void auditionChordWith(int track, int forceInstrument, const uint8_t* pitches, int count, uint8_t velocity,
                       const uint8_t* lockShape, int lockShapeCount)
{
    ensureInit();
    if (!validTrack(track) || count <= 0 || pitches == nullptr)
        return;
    auditionOff(track);
    // a PERC track plays its drum synth (a sample picked from the library still plays the sample)
    if (forceInstrument < 0 && g_percHit != nullptr && g_percHit(track, pitches[0] > 127 ? 127 : pitches[0], velocity, nullptr))
        return;

    const Sequencer::strPattern* p = current();
    uint8_t instrument = forceInstrument >= 0 ? (uint8_t)forceInstrument : getSound(p, track);
    bool sample = isSampleInstrument(instrument);
    if (sample && mtProject.instrument[instrument].isActive != 1)
        return; // empty sample slot: nothing to play
    if (isBeatSliceSound(instrument) && isSliceFxPitch(pitches[0]))
        return; // a slice track's FX lane row: no sound of its own

    Audition& a = audition[track];
    a.instrument = instrument;
    a.oneShot = sample && (!isMelodic(p, track) || isBeatSliceSound(instrument));
    a.count = 0;
    a.on = true;

    if (count > kMaxChordNotes)
        count = kMaxChordNotes;
    for (int i = 0; i < count; i++)
    {
        uint8_t pitch = pitches[i] > 127 ? 127 : pitches[i];
        int voice = -1;
        uint8_t serial = 0;
        if (sample)
        {
            {
                AudioLock lock;
                serial = ++playState[track].serialCounter;
                voice = allocVoice(track, serial, -1, true);
            }
            setVoiceJungleSpeed(voice, 0.0f);
            instrumentPlayer[voice].noteOn(instrument, (int8_t)pitch, velocityToVolume(instrument, velocity), 0, 0, 0,
                                           0);
        }
        else
        {
            s_lastSyllable[track & (kTracks - 1)] = (uint8_t)(g_liveSyllable % kSyllables);
            // a chord synth playing a Canopy chord as one note: the chord goes with it
            uint8_t lock[kChordLockMax];
            int lockCount = 0;
            if (count == 1 && lockShape != nullptr && lockShapeCount > 1)
            {
                // a chord that is not in the palette (the chord list): its own shape on this note
                lockCount = lockShapeCount < kChordLockMax ? lockShapeCount : kChordLockMax;
                for (int k = 0; k < lockCount; k++)
                    lock[k] = (uint8_t)clampInt((int)pitch + lockShape[k] - lockShape[0], 0, 127);
            }
            else if (count == 1 && g_liveChordSlot > 0 && g_chordSynth != nullptr &&
                     g_chordSynth(instrument) == kChordSynthLocks)
                lockCount = chordLockNotes(p, g_liveChordSlot, pitch, lock);
            soundOnPoly(instrument, pitch, velocity, g_liveSyllable, lock, lockCount);
        }
        a.pitches[a.count] = pitch;
        a.voices[a.count] = (int8_t)voice;
        a.serials[a.count] = serial;
        a.count++;
    }
}

// one more note in the track's audition (the others keep sounding)
void auditionAdd(int track, uint8_t pitch, uint8_t velocity)
{
    ensureInit();
    if (!validTrack(track))
        return;
    Audition& a = audition[track];
    const Sequencer::strPattern* p = current();
    const uint8_t instrument = getSound(p, track);
    const bool sample = isSampleInstrument(instrument);
    if (g_percHit != nullptr && g_percHit(track, pitch > 127 ? 127 : pitch, velocity, nullptr))
        return;
    if (sample && mtProject.instrument[instrument].isActive != 1)
        return;
    if (!a.on || a.instrument != instrument)
    {
        auditionOff(track);
        a.instrument = instrument;
        a.oneShot = sample && (!isMelodic(p, track) || isBeatSliceSound(instrument));
        a.count = 0;
        a.on = true;
    }
    if (a.count >= kMaxChordNotes)
        return;
    pitch = pitch > 127 ? 127 : pitch;
    int voice = -1;
    uint8_t serial = 0;
    if (sample)
    {
        {
            AudioLock lock;
            serial = ++playState[track].serialCounter;
            voice = allocVoice(track, serial, -1, true);
        }
        setVoiceJungleSpeed(voice, 0.0f);
        instrumentPlayer[voice].noteOn(instrument, (int8_t)pitch, velocityToVolume(instrument, velocity), 0, 0, 0, 0);
    }
    else
    {
        s_lastSyllable[track & (kTracks - 1)] = (uint8_t)(g_liveSyllable % kSyllables);
        soundOnPoly(instrument, pitch, velocity, g_liveSyllable);
    }
    a.pitches[a.count] = pitch;
    a.voices[a.count] = (int8_t)voice;
    a.serials[a.count] = serial;
    a.count++;
}

// one note of the track's audition off
void auditionRemove(int track, uint8_t pitch)
{
    if (!validTrack(track) || !audition[track].on)
        return;
    Audition& a = audition[track];
    for (int i = 0; i < a.count; i++)
    {
        if (a.pitches[i] != pitch)
            continue;
        if (a.voices[i] >= 0)
        {
            bool mine = false;
            {
                AudioLock lock;
                VoiceUse& u = voiceUse[a.voices[i]];
                mine = u.on && u.track == track && u.serial == a.serials[i];
                if (mine)
                    u.on = false;
            }
            if (mine && !a.oneShot)
                instrumentPlayer[a.voices[i]].noteOff();
        }
        else
        {
            soundOffPoly(a.instrument, a.pitches[i]);
        }
        for (int k = i; k + 1 < a.count; k++)
        {
            a.pitches[k] = a.pitches[k + 1];
            a.voices[k] = a.voices[k + 1];
            a.serials[k] = a.serials[k + 1];
        }
        a.count--;
        if (a.count == 0)
            a.on = false;
        return;
    }
}

extern bool g_recArmed; // the Rec toggle (gibgobUi)
extern int g_recTrack;  // the track a live take is on (gibgobUi)

namespace
{
// the live chord of each track (external RAM: the fast RAM is full)
alignas(ChordPlayer) __NOINIT(EXTERNAL_RAM) static uint8_t s_chordMem[kTracks * sizeof(ChordPlayer)];
ChordPlayer* s_chord = nullptr;
ChordPlayer* chords()
{
    if (s_chord == nullptr)
    {
        s_chord = reinterpret_cast<ChordPlayer*>(s_chordMem);
        for (int t = 0; t < kTracks; t++)
            new (&s_chord[t]) ChordPlayer();
    }
    return s_chord;
}
int8_t s_chordButton[kTracks] = { -1, -1, -1, -1, -1, -1, -1, -1 };
uint32_t s_chordNow = 0;

struct ChordOut : ChordPlayer::Out
{
    int track;
    bool record;
    void on(uint8_t pitch, uint8_t velocity) override
    {
        auditionAdd(track, pitch, velocity);
        if (record)
            liveRecordOn(track, &pitch, 1, velocity, true);
    }
    void off(uint8_t pitch) override
    {
        auditionRemove(track, pitch);
        if (record)
            liveRecordOff(track, &pitch, 1);
    }
};

float msPerTick()
{
    const float bpm = sequencer.getCurrentTempo();
    return 60000.0f / ((bpm > 20.0f ? bpm : 120.0f) * 4.0f * kTicksPerStep);
}

ArpConf arpConf(const TrackSettings& s)
{
    return ArpConf{ s.feel.arpMode, kArpRateTicks[clampInt(s.arpRate, 0, kArpRateCount - 1)], s.arpOctaves, s.arpGate };
}
} // namespace

void chordPress(int track, int button, const uint8_t* pitches, int count, uint8_t velocity)
{
    ensureInit();
    if (!validTrack(track))
        return;
    const Sequencer::strPattern* p = current();
    const TrackSettings s = getSettings(p, track);
    ChordOut out;
    out.track = track;
    out.record = g_recArmed && sequencer.isPlay();
    const bool playing = sequencer.isPlay();
    chords()[track].start(pitches, count, velocity, s.feel, arpConf(s), s_chordNow, msPerTick(), playing,
                         playing ? (int)playState[track].runTicks : 0, out);
    s_chordButton[track] = (int8_t)button;
}

void chordRelease(int track, int button)
{
    if (!validTrack(track) || s_chordButton[track] != button)
        return;
    ChordOut out;
    out.track = track;
    out.record = g_recArmed && sequencer.isPlay();
    chords()[track].stop(out);
    s_chordButton[track] = -1;
}

void chordPoll(uint32_t nowMs)
{
    s_chordNow = nowMs;
    if (s_chord == nullptr)
        return; // nothing played yet
    const bool playing = sequencer.isPlay();
    for (int t = 0; t < kTracks; t++)
    {
        if (!s_chord[t].active())
            continue;
        ChordOut out;
        out.track = t;
        out.record = g_recArmed && playing;
        s_chord[t].poll(nowMs, msPerTick(), playing, playing ? (int)playState[t].runTicks : 0, out);
    }
}

bool chordHeld(int track)
{
    return validTrack(track) && s_chordButton[track] >= 0;
}

void auditionOn(int track, uint8_t pitch, uint8_t velocity)
{
    auditionChord(track, &pitch, 1, velocity);
}

void auditionOff(int track)
{
    ensureInit();
    if (!validTrack(track) || !audition[track].on)
        return;
    Audition& a = audition[track];
    for (int i = 0; i < a.count; i++)
    {
        if (a.voices[i] >= 0)
        {
            bool mine = false;
            {
                AudioLock lock;
                VoiceUse& u = voiceUse[a.voices[i]];
                mine = u.on && u.track == track && u.serial == a.serials[i];
                if (mine)
                    u.on = false;
            }
            if (mine && !a.oneShot)
                instrumentPlayer[a.voices[i]].noteOff();
        }
        else
        {
            soundOffPoly(a.instrument, a.pitches[i]);
        }
    }
    a.count = 0;
    a.on = false;
}

bool liveRecordOn(int track, const uint8_t* pitches, int count, uint8_t velocity, bool holdLength)
{
    if (!validTrack(track) || pitches == nullptr || count <= 0 || !sequencer.isPlay())
        return false;
    g_recTrack = track;
    Sequencer::strPattern* p = current();
    int patternTicks = trackSteps(p, track) * kTicksPerStep;
    int now = clampInt(s_playTick[track], 0, patternTicks - 1);
    int tick = now;
    bool ahead = false;
    if (s_quantizedRec)
    {
        tick = ((now + kTicksPerStep / 2) / kTicksPerStep) * kTicksPerStep;
        if (tick >= patternTicks)
            tick = 0;
        ahead = tick > now || (tick == 0 && now > 0);
    }

    bool any = false;
    for (int i = 0; i < count && i < kMaxChordNotes; i++)
    {
        Note n{};
        n.start = (uint16_t)tick;
        n.length = (uint16_t)kTicksPerStep;
        n.pitch = pitches[i] > 127 ? 127 : pitches[i];
        n.velocity = velocity ? velocity : 100;
        n.flags = holdLength ? kNoteFlagRecording : 0;
        if (g_singsSyllables != nullptr && g_singsSyllables(getSound(p, track)))
            setNoteSyllable(n, g_liveSyllable);
        // a chord synth: a Canopy chord is one note that keeps its palette chord
        if (count == 1 && g_liveChordSlot > 0 && g_chordSynth != nullptr &&
            g_chordSynth(getSound(p, track)) == kChordSynthLocks)
            setNoteChordSlot(n, g_liveChordSlot);
        if (addNote(p, track, n) < 0)
            break;
        any = true;
    }
    if (any && ahead)
    {
        // heard already: don't play it again when the playhead gets there
        TrackPlayState& st = playState[track];
        DISABLE_AUDIO_INTERRUPTS();
        st.skipCount = 0;
        for (int i = 0; i < count && i < kMaxChordNotes; i++)
            st.skipPitch[st.skipCount++] = pitches[i] > 127 ? 127 : pitches[i];
        st.skipTick = (int16_t)tick;
        ENABLE_AUDIO_INTERRUPTS();
    }
    return any;
}

void liveRecordOff(int track, const uint8_t* pitches, int pitchCount)
{
    if (!validTrack(track))
        return;
    Sequencer::strPattern* p = current();
    int patternTicks = trackSteps(p, track) * kTicksPerStep;
    int now = clampInt(s_playTick[track], 0, patternTicks - 1);
    int count = noteCount(p, track);
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        if (!(n.flags & kNoteFlagRecording))
            continue;
        if (pitches != nullptr)
        {
            bool match = false;
            for (int k = 0; k < pitchCount; k++)
                if (pitches[k] == n.pitch)
                    match = true;
            if (!match)
                continue;
        }
        int len = now - n.start;
        if (len <= 0)
            len += patternTicks;
        if (s_quantizedRec)
            len = ((len + kTicksPerStep / 2) / kTicksPerStep) * kTicksPerStep; // whole steps
        n.length = (uint16_t)clampInt(len, s_quantizedRec ? kTicksPerStep : kTicksPerStep / 8, 0x7FFF);
        n.flags &= (uint8_t)~kNoteFlagRecording;
        setNote(p, track, i, n);
    }
}

} // namespace gibgob
