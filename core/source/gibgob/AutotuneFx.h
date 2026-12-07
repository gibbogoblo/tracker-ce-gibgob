#ifndef GIBGOB_AUTOTUNEFX_H_
#define GIBGOB_AUTOTUNEFX_H_

// GibGob OS autotune: a real-time pitch corrector for a sample track's voice.
//
// It listens to what the voice plays (a vocal, a lead, a loop...), finds its
// pitch (YIN, on a 4x decimated copy), picks the nearest note allowed by the
// key and scale (or by the chords the other melodic tracks play right now)
// and moves the sound onto it with a pitch shifter.
//
// The shifter is two crossfaded read heads on a short delay line, half a grain
// apart. The grain is a whole number of the input's periods, so the two heads
// are a whole number of periods apart and their mix stays in phase (no
// chorusing or comb colour, even when nothing needs correcting).
//
// Speed 0 snaps at once (the hard, robotic effect), higher speeds glide onto
// the note (up to ~0.4 s) and keep vibrato and slides. Amount is how much of the
// correction is applied (100 = all of it).
//
// No hardware dependencies: it also runs in the host tests.

#include <stdint.h>

namespace gibgob
{
namespace autotune
{

enum Scale : uint8_t
{
    kChromatic = 0,
    kMajor,
    kMinor,
    kPentaMajor,
    kPentaMinor,
    kHarmonicMinor,
    kDorian,
    kBlues,
    kChords, // the notes the other melodic tracks play at that moment (else the last ones)
    kScaleCount
};
extern const char* const kScaleNames[kScaleCount];
extern const char* const kKeyNames[12];

// pitch classes (bit 0 = C) a scale allows in a key; kChords: `harmony`, or every note if empty
uint16_t allowedNotes(int scale, int key, uint16_t harmony);

struct Settings
{
    uint8_t amount = 0;        // 0 = off .. 100 = full correction
    uint8_t key = 0;           // 0 = C .. 11 = B
    uint8_t scale = kChromatic;
    uint8_t speed = 0;         // 0 = instant .. 100 = slow glide
    bool on() const { return amount > 0; }
};

class Tuner
{
  public:
    static constexpr int kRate = 44100;
    static constexpr int kDelay = 2048; // per channel (power of 2)
    static constexpr int kDecim = 4;
    static constexpr int kWin = 128;    // analysis window (decimated samples, 11.6 ms)
    static constexpr int kMaxLag = 160; // 69 Hz
    static constexpr int kMinLag = 10;  // 1.1 kHz
    static constexpr int kAna = 512;    // decimated history (power of 2, >= kWin + kMaxLag)
    static constexpr int kHop = 64;     // decimated samples between two detections (5.8 ms)
    static constexpr int kMaxGrain = kDelay - 320; // leaves room for the look-ahead

    struct Memory
    {
        int16_t delay[2][kDelay];
        float ana[kAna];
        float lin[kWin + kMaxLag];
        float diff[kMaxLag + 1];
    };

    void init(Memory* memory);
    void reset();
    // one block in place; r may be nullptr (mono). harmony: pitch classes sounding now (kChords)
    void process(int16_t* l, int16_t* r, int n, const Settings& s, uint16_t harmony);

    // what it hears and does (for the screen and the tests)
    bool voiced() const { return m_voiced; }
    float pitchHz() const { return m_period > 0 ? (float)kRate / m_period : 0.0f; }
    int targetNote() const { return m_target; } // MIDI note, -1 = none yet
    float correction() const { return m_corr; } // semitones being applied (before Amount)

  private:
    void detect(const Settings& s, uint16_t harmony);
    float readTap(int ch, float delay) const;

    Memory* m_mem = nullptr;
    // delay line
    int m_write = 0;
    float m_phase = 0.0f;
    // each head's grain (taken up when that head is silent, at its wrap); the target from the pitch
    float m_grainA = 512.0f, m_grainB = 512.0f, m_grainTarget = 512.0f;
    float m_ratio = 1.0f, m_ratioStep = 0.0f, m_ratioTarget = 1.0f;
    // analysis
    float m_lp = 0.0f;
    int m_decimCount = 0, m_anaWrite = 0, m_hopCount = 0, m_filled = 0;
    float m_period = 0.0f; // input samples, 0 = none yet
    bool m_voiced = false;
    int m_unvoicedHops = 0;
    int m_target = -1;
    float m_corr = 0.0f;
    uint16_t m_lastHarmony = 0;
};

} // namespace autotune
} // namespace gibgob

#endif
