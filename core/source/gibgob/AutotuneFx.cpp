#include "gibgob/AutotuneFx.h"

#include <math.h>
#include <string.h>

namespace gibgob
{
namespace autotune
{

const char* const kScaleNames[kScaleCount] = { "Chromatic", "Major", "Minor",    "Penta major", "Penta minor",
                                               "Harm minor", "Dorian", "Blues", "Chords" };
const char* const kKeyNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

namespace
{
// intervals above the key, as bit masks (bit 0 = the key)
constexpr uint16_t kScaleMasks[kScaleCount] = {
    0x0FFF,                                                               // chromatic
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11), // major
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10), // natural minor
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),                 // major pentatonic
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),                // minor pentatonic
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11), // harmonic minor
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10), // dorian
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 10),     // blues
    0,                                                                    // chords (from the tracks)
};

constexpr float kHopSeconds = (float)(Tuner::kHop * Tuner::kDecim) / (float)Tuner::kRate;
constexpr float kInv32768 = 1.0f / 32768.0f;

// sin^2(pi p) for p in [0, 1): the grain window (Bhaskara's sine, within 0.2 %). The other head's
// gain is 1 - this, so the two always add up to exactly 1.
inline float window(float p)
{
    const float q = p * (1.0f - p);
    const float s = 16.0f * q / (5.0f - 4.0f * q);
    return s * s;
}

inline int16_t sat16(float v)
{
    if (v > 32767.0f)
        return 32767;
    if (v < -32768.0f)
        return -32768;
    return (int16_t)lrintf(v);
}
} // namespace

uint16_t allowedNotes(int scale, int key, uint16_t harmony)
{
    if (scale < 0 || scale >= kScaleCount)
        scale = kChromatic;
    if (scale == kChords)
        return harmony & 0x0FFF ? (uint16_t)(harmony & 0x0FFF) : (uint16_t)0x0FFF;
    key = ((key % 12) + 12) % 12;
    const uint32_t m = kScaleMasks[scale];
    return (uint16_t)(((m << key) | (m >> (12 - key))) & 0x0FFF);
}

void Tuner::init(Memory* memory)
{
    m_mem = memory;
    reset();
}

void Tuner::reset()
{
    if (m_mem)
        memset(m_mem, 0, sizeof(Memory));
    m_write = 0;
    m_phase = 0.5f; // head A fully on, head B silent
    m_grainA = m_grainB = m_grainTarget = 512.0f;
    m_ratio = m_ratioTarget = 1.0f;
    m_ratioStep = 0.0f;
    m_lp = 0.0f;
    m_decimCount = m_anaWrite = m_hopCount = m_filled = 0;
    m_period = 0.0f;
    m_voiced = false;
    m_unvoicedHops = 0;
    m_target = -1;
    m_corr = 0.0f;
    m_lastHarmony = 0;
}

float Tuner::readTap(int ch, float delay) const
{
    const float pos = (float)m_write - delay;
    const float fl = floorf(pos);
    const int i0 = (int)fl;
    const float frac = pos - fl;
    const int16_t* d = m_mem->delay[ch];
    const float a = d[i0 & (kDelay - 1)];
    const float b = d[(i0 + 1) & (kDelay - 1)];
    return a + (b - a) * frac;
}

void Tuner::process(int16_t* l, int16_t* r, int n, const Settings& s, uint16_t harmony)
{
    if (m_mem == nullptr || l == nullptr)
        return;
    if (harmony)
        m_lastHarmony = harmony;
    constexpr float kMinDelay = 256.0f; // look-ahead: lines the correction up with the analysis (hard tune flattens vibrato)
    for (int i = 0; i < n; i++)
    {
        const int16_t inL = l[i];
        const int16_t inR = r ? r[i] : inL;
        m_write = (m_write + 1) & (kDelay - 1);
        m_mem->delay[0][m_write] = inL;
        m_mem->delay[1][m_write] = inR;

        // analysis: low-passed (~1.5 kHz, keeps the fundamental strong), every 4th sample kept
        const float mono = ((float)inL + (float)inR) * (0.5f * kInv32768);
        m_lp += 0.19f * (mono - m_lp);
        if (++m_decimCount >= kDecim)
        {
            m_decimCount = 0;
            m_mem->ana[m_anaWrite] = m_lp;
            m_anaWrite = (m_anaWrite + 1) & (kAna - 1);
            if (m_filled < kAna)
                m_filled++;
            if (++m_hopCount >= kHop)
            {
                m_hopCount = 0;
                if (m_filled >= kWin + kMaxLag)
                    detect(s, harmony ? harmony : m_lastHarmony);
            }
        }

        // the shifter
        if (m_ratioStep != 0.0f)
        {
            m_ratio += m_ratioStep;
            if ((m_ratioStep > 0.0f && m_ratio >= m_ratioTarget) || (m_ratioStep < 0.0f && m_ratio <= m_ratioTarget))
            {
                m_ratio = m_ratioTarget;
                m_ratioStep = 0.0f;
            }
        }
        // both heads move at the same speed through the delay line (their grains may differ for a
        // moment); a head takes up a new grain length only as it wraps, where its gain is 0
        const float before = m_phase;
        m_phase += (1.0f - m_ratio) * 2.0f / (m_grainA + m_grainB);
        if (m_phase >= 1.0f || m_phase < 0.0f)
        {
            m_phase += m_phase >= 1.0f ? -1.0f : 1.0f;
            m_grainA = m_grainTarget;
        }
        else if ((before < 0.5f) != (m_phase < 0.5f))
            m_grainB = m_grainTarget; // head B is at its wrap
        float pB = m_phase + 0.5f;
        if (pB >= 1.0f)
            pB -= 1.0f;
        const float gA = window(m_phase);
        const float gB = 1.0f - gA;
        const float dA = kMinDelay + m_phase * m_grainA;
        const float dB = kMinDelay + pB * m_grainB;
        l[i] = sat16(readTap(0, dA) * gA + readTap(0, dB) * gB);
        if (r)
            r[i] = sat16(readTap(1, dA) * gA + readTap(1, dB) * gB);
    }
}

void Tuner::detect(const Settings& s, uint16_t harmony)
{
    constexpr int kLen = kWin + kMaxLag;
    float* x = m_mem->lin;
    const int start = (m_anaWrite - kLen) & (kAna - 1);
    for (int j = 0; j < kLen; j++)
        x[j] = m_mem->ana[(start + j) & (kAna - 1)];

    float energy = 0.0f;
    for (int j = 0; j < kWin; j++)
        energy += x[j] * x[j];
    const bool loud = energy > (float)kWin * 0.004f * 0.004f; // above about -48 dBFS

    float tau = 0.0f;
    if (loud)
    {
        // YIN: difference function, cumulative-mean normalised
        float* d = m_mem->diff;
        d[0] = 1.0f;
        float running = 0.0f;
        for (int t = 1; t <= kMaxLag; t++)
        {
            float sum = 0.0f;
            const float* a = x;
            const float* b = x + t;
            for (int j = 0; j < kWin; j++)
            {
                const float v = a[j] - b[j];
                sum += v * v;
            }
            running += sum;
            d[t] = running > 0.0f ? sum * (float)t / running : 1.0f;
        }
        int best = -1;
        for (int t = kMinLag; t < kMaxLag; t++)
        {
            if (d[t] < 0.15f)
            {
                while (t + 1 < kMaxLag && d[t + 1] < d[t])
                    t++;
                best = t;
                break;
            }
        }
        if (best < 0)
        {
            int m = kMinLag;
            for (int t = kMinLag + 1; t < kMaxLag; t++)
                if (d[t] < d[m])
                    m = t;
            if (d[m] < 0.3f)
                best = m;
        }
        if (best > 0)
        {
            const float a = d[best - 1], b = d[best], c = d[best + 1];
            const float den = a - 2.0f * b + c;
            float shift = den > 1e-9f ? 0.5f * (a - c) / den : 0.0f;
            if (shift > 0.5f)
                shift = 0.5f;
            if (shift < -0.5f)
                shift = -0.5f;
            tau = (float)best + shift;
        }
    }

    float targetCorr = 0.0f;
    if (tau > 0.0f)
    {
        m_voiced = true;
        m_unvoicedHops = 0;
        m_period = tau * (float)kDecim;
        // grain: a whole number of periods per half, about 300 samples or more
        int k = (int)(300.0f / m_period + 0.5f);
        if (k < 1)
            k = 1;
        while (k > 1 && 2.0f * k * m_period > (float)kMaxGrain)
            k--;
        float g = 2.0f * k * m_period;
        if (g > (float)kMaxGrain)
            g = (float)kMaxGrain;
        m_grainTarget = g;

        const float note = 69.0f + 12.0f * log2f((float)kRate / m_period / 440.0f);
        const uint16_t allowed = allowedNotes(s.scale, s.key, harmony);
        const int centre = (int)lrintf(note);
        int best = -1;
        float bestDist = 99.0f;
        for (int k2 = centre - 6; k2 <= centre + 6; k2++)
        {
            if (!(allowed & (1u << (((k2 % 12) + 12) % 12))))
                continue;
            const float dist = fabsf(note - (float)k2);
            if (dist < bestDist)
            {
                bestDist = dist;
                best = k2;
            }
        }
        // stay on the note it is on unless another is clearly nearer (no flicker between two)
        if (m_target >= 0 && (allowed & (1u << (m_target % 12))) && fabsf(note - (float)m_target) < bestDist + 0.3f)
            best = m_target;
        m_target = best;
        targetCorr = best >= 0 ? (float)best - note : 0.0f;
        if (targetCorr > 6.0f)
            targetCorr = 6.0f;
        if (targetCorr < -6.0f)
            targetCorr = -6.0f;
        if (s.speed == 0)
            m_corr = targetCorr;
        else
        {
            const float tauSeconds = (float)s.speed * 0.004f; // up to 0.4 s
            const float alpha = 1.0f - expf(-kHopSeconds / tauSeconds);
            m_corr += (targetCorr - m_corr) * alpha;
        }
    }
    else
    {
        m_voiced = false;
        // breaths and consonants: hold the correction a moment, then let go
        if (++m_unvoicedHops > 4)
            m_corr *= 0.8f;
        if (m_unvoicedHops > 40)
            m_target = -1;
    }

    const float want = exp2f((float)s.amount * 0.01f * m_corr / 12.0f);
    m_ratioTarget = want;
    m_ratioStep = (want - m_ratio) / (float)(kHop * kDecim);
    if (m_ratioStep == 0.0f)
        m_ratio = want;
}

} // namespace autotune
} // namespace gibgob
