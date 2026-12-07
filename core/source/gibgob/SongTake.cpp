#include "gibgob/SongTake.h"

#include <string.h>

namespace gibgob
{
namespace songrec
{

void Take::arm(int16_t* buffer, uint32_t frames)
{
    m_phase = Phase::Off; // (the audio leaves it alone while it is set up)
    m_buf = buffer;
    m_capacity = buffer != nullptr ? frames : 0;
    m_frames = 0;
    m_tailStart = 0;
    m_lastSound = 0;
    m_quiet = 0;
    m_sawStop = false;
    m_full = false;
    if (m_capacity > 0)
        m_phase = Phase::Armed;
}

void Take::cancel()
{
    m_phase = Phase::Off;
    m_frames = 0;
}

void Take::write(const int16_t* l, const int16_t* r, int n)
{
    uint32_t room = m_capacity - m_frames;
    uint32_t count = (uint32_t)n;
    if (count > room)
    {
        count = room;
        m_full = true;
    }
    int16_t* out = m_buf + (size_t)m_frames * 2;
    int peak = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        const int16_t a = l ? l[i] : 0;
        const int16_t b = r ? r[i] : a;
        out[2 * i] = a;
        out[2 * i + 1] = b;
        const int pa = a < 0 ? -a : a;
        const int pb = b < 0 ? -b : b;
        peak = pa > peak ? pa : peak;
        peak = pb > peak ? pb : peak;
    }
    m_frames += count;
    if (peak >= kQuietPeak)
    {
        m_lastSound = m_frames;
        m_quiet = 0;
    }
    else
        m_quiet += count;
}

void Take::finish()
{
    // the ring-out ends a moment after the last sound
    if (m_frames > m_tailStart)
    {
        uint32_t keep = m_lastSound + kKeepAfterSound;
        if (keep < m_tailStart)
            keep = m_tailStart;
        if (keep < m_frames)
            m_frames = keep;
    }
    m_phase = Phase::Done;
}

void Take::block(const int16_t* l, const int16_t* r, int n, bool playing)
{
    switch (m_phase)
    {
        case Phase::Off:
        case Phase::Done:
            return;
        case Phase::Armed:
            if (!playing)
            {
                m_sawStop = true;
                return;
            }
            if (!m_sawStop)
                return; // armed during play: waits for the next play
            m_phase = Phase::Recording;
            [[fallthrough]];
        case Phase::Recording:
            if (!playing)
            {
                m_tailStart = m_frames;
                m_quiet = 0;
                m_phase = Phase::Tail;
            }
            write(l, r, n);
            if (m_full)
                finish();
            return;
        case Phase::Tail:
            if (playing)
            {
                finish(); // played again: the take ends where it stopped ringing
                return;
            }
            write(l, r, n);
            if (m_full || m_quiet >= kQuietFrames || m_frames - m_tailStart >= kMaxTailFrames)
                finish();
            return;
    }
}

namespace
{
void put32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
void put16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
} // namespace

void wavHeader(uint8_t out[44], uint32_t frames)
{
    const uint32_t data = frames * 4;
    memcpy(out, "RIFF", 4);
    put32(out + 4, data + 36);
    memcpy(out + 8, "WAVEfmt ", 8);
    put32(out + 16, 16);
    put16(out + 20, 1); // PCM
    put16(out + 22, 2);
    put32(out + 24, kRate);
    put32(out + 28, kRate * 4);
    put16(out + 32, 4);
    put16(out + 34, 16);
    memcpy(out + 36, "data", 4);
    put32(out + 40, data);
}

} // namespace songrec
} // namespace gibgob
