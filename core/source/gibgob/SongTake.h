#ifndef GIBGOB_SONGTAKE_H_
#define GIBGOB_SONGTAKE_H_

// GibGob OS song record: the take itself, without the hardware (host-testable).
// The audio hands it every block of the very end of the output (after the master FX, the
// CHIMP effects and the limiter); it waits for play, records, and after the stop records
// the ring-out (reverb, delay) until the output goes quiet, then trims the silence.

#include <stdint.h>

namespace gibgob
{
namespace songrec
{

constexpr int kRate = 44100;

class Take
{
  public:
    enum class Phase : uint8_t
    {
        Off,
        Armed,     // waiting for play (from a stop: armed while playing waits for the next play)
        Recording, // the song plays
        Tail,      // stopped: the effects ring out
        Done,      // frames() of stereo sound in the buffer
    };

    static constexpr int kQuietPeak = 24;              // below this the output counts as silent (about -63 dBFS)
    static constexpr uint32_t kQuietFrames = kRate * 3 / 10; // this long quiet after the stop: the take ends
    static constexpr uint32_t kMaxTailFrames = kRate * 8;   // the ring-out never runs longer than this
    static constexpr uint32_t kKeepAfterSound = kRate / 10;  // kept after the last sound (no clipped decay)

    // buffer: interleaved stereo, room for `frames` frames
    void arm(int16_t* buffer, uint32_t frames);
    void cancel();
    // the audio: one block of each side (nullptr: silence); playing = the sequencer plays (not counting in)
    void block(const int16_t* l, const int16_t* r, int n, bool playing);

    Phase phase() const { return m_phase; }
    uint32_t frames() const { return m_frames; }
    uint32_t capacity() const { return m_capacity; }
    bool full() const { return m_full; }
    const int16_t* data() const { return m_buf; }

  private:
    void write(const int16_t* l, const int16_t* r, int n);
    void finish();

    int16_t* m_buf = nullptr;
    uint32_t m_capacity = 0;
    volatile Phase m_phase = Phase::Off;
    volatile uint32_t m_frames = 0;
    uint32_t m_tailStart = 0;
    uint32_t m_lastSound = 0; // frame just after the last loud block
    uint32_t m_quiet = 0;
    bool m_sawStop = false;
    bool m_full = false;
};

// a 44-byte PCM WAV header: 16 bit stereo, 44.1 kHz
void wavHeader(uint8_t out[44], uint32_t frames);

} // namespace songrec
} // namespace gibgob

#endif
