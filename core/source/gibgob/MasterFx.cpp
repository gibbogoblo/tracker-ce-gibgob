#include "gibgob/MasterFx.h"
#include "gibgob/MasterColour.h"

#if __has_include("config.h")
#include "config.h" // AUDIO_CORE_RAM: the audio code runs from fast RAM on the device
#endif
#ifndef AUDIO_CORE_RAM
#define AUDIO_CORE_RAM
#endif

#include <math.h>
#include <new>
#include <string.h>

namespace gibgob
{
namespace master
{

namespace
{
constexpr float kSr = 44100.0f;
constexpr float kPi = 3.14159265f;
constexpr int kDelayFrames = 2048; // per channel per slot: wobble / wow
constexpr int kDelayMask = kDelayFrames - 1;

const char* const kWidth[] = { "0%", "20%", "40%", "60%", "80%", "100%", "120%", "140%", "160%", "180%", "200%" };
const char* const kMonoBass[] = { "Off", "80", "120", "200" };
const float kMonoBassHz[] = { 0.0f, 80.0f, 120.0f, 200.0f };

#define N(a) (uint8_t)(sizeof(a) / sizeof((a)[0]))

const ColourInfo kColours[kColourCount] = {
    { "Off", 0, {}, { 0, 0, 0, 0 } },
    // Airwindows Tape + CHOW Tape's wow & flutter + EffeTune's hiss and dropouts (MasterColour.h)
    { "Cassette", 4, { { "Drive", 11, nullptr }, { "Wow & flutter", 11, nullptr }, { "Hiss", 11, nullptr }, { "Age", 11, nullptr } },
      { 4, 3, 3, 2 } },
    // EffeTune Vinyl Artifacts + CHOW's wow
    { "Vinyl", 4, { { "Crackle", 11, nullptr }, { "Pops", 11, nullptr }, { "Warp", 11, nullptr }, { "Wear", 11, nullptr } },
      { 5, 4, 3, 5 } },
    // Airwindows DeRez3
    { "Lo-fi", 4, { { "Rate", 11, nullptr }, { "Bits", 11, nullptr }, { "Tone", 11, nullptr }, { "Mix", 11, nullptr } },
      { 4, 4, 3, 10 } },
    { "Width", 2, { { "Width", N(kWidth), kWidth }, { "Mono bass", N(kMonoBass), kMonoBass } }, { 7, 2, 0, 0 } },
};

inline float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}
// one-pole low-pass coefficient for a cutoff
inline float onePole(float hz)
{
    if (hz <= 0.0f)
        return 1.0f;
    const float c = 1.0f - expf(-2.0f * kPi * hz / kSr);
    return clampf(c, 0.0001f, 1.0f);
}
// soft saturation, unity for small signals
inline float sat(float x)
{
    x = clampf(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
inline uint32_t xorshift(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
inline float noise(uint32_t& s) // -1..1
{
    return (float)(int32_t)xorshift(s) * (1.0f / 2147483648.0f);
}
} // namespace

const GlueStyleInfo& glueStyleInfo(int style)
{
    // attack, release (ms), ratio, the detector's high-pass (so the bass does not pump the mix)
    static const GlueStyleInfo kStyles[kGlueStyleCount] = {
        { "Hip hop", 30.0f, 400.0f, 4.0f, 90.0f },
        { "Garage", 10.0f, 100.0f, 2.0f, 60.0f },
        { "Jungle", 1.0f, 60.0f, 6.0f, 120.0f },
        { "Clean", 10.0f, 300.0f, 2.0f, 0.0f },
    };
    return kStyles[(style >= 0 && style < kGlueStyleCount) ? style : 0];
}

const ColourInfo& colourInfo(int type)
{
    return kColours[(type >= 0 && type < kColourCount) ? type : 0];
}

Slot defaultSlot(int type)
{
    Slot s;
    s.type = (uint8_t)((type >= 0 && type < kColourCount) ? type : 0);
    for (int k = 0; k < kSlotParams; k++)
        s.p[k] = kColours[s.type].defaults[k];
    return s;
}

float duckReleaseSteps(int release)
{
    static const float kSteps[4] = { 1.0f, 2.0f, 4.0f, 8.0f };
    return kSteps[release & 3];
}

bool Settings::operator==(const Settings& o) const
{
    uint8_t a[kPackedBytes], b[kPackedBytes];
    pack(*this, a);
    pack(o, b);
    return memcmp(a, b, kPackedBytes) == 0;
}

// ---------------------------------------------------------------- packing
namespace
{
struct BitWriter
{
    uint8_t* out;
    int bit = 0;
    void put(uint32_t v, int bits)
    {
        for (int i = 0; i < bits; i++, bit++)
            if ((v >> i) & 1)
                out[bit >> 3] |= (uint8_t)(1u << (bit & 7));
    }
};
struct BitReader
{
    const uint8_t* in;
    int bit = 0;
    uint32_t get(int bits)
    {
        uint32_t v = 0;
        for (int i = 0; i < bits; i++, bit++)
            if ((in[bit >> 3] >> (bit & 7)) & 1)
                v |= 1u << i;
        return v;
    }
};
inline uint8_t limit(uint32_t v, int count, int def)
{
    return (uint8_t)((int)v < count ? (int)v : def);
}
} // namespace

void pack(const Settings& s, uint8_t out[kPackedBytes])
{
    memset(out, 0, kPackedBytes);
    BitWriter w{ out };
    w.put(s.duckOn ? 1 : 0, 1);
    w.put(s.duckTrack & 7, 3);
    w.put(s.duckDepth & 15, 4);
    w.put(s.duckRelease & 3, 2);
    w.put(s.duckShape & 1, 1);
    w.put(s.duckNoise ? 1 : 0, 1);
    w.put(s.glue & 15, 4);
    w.put(s.glueStyle & 3, 2);
    for (int i = 0; i < kSlots; i++)
    {
        w.put(s.slot[i].type & 7, 3);
        for (int k = 0; k < kSlotParams; k++)
            w.put(s.slot[i].p[k] & 15, 4);
    }
}

Settings unpack(const uint8_t in[kPackedBytes])
{
    Settings s;
    BitReader r{ in };
    s.duckOn = r.get(1) != 0;
    s.duckTrack = (uint8_t)r.get(3);
    s.duckDepth = limit(r.get(4), 11, 6);
    s.duckRelease = (uint8_t)r.get(2);
    s.duckShape = (uint8_t)r.get(1);
    s.duckNoise = r.get(1) != 0;
    s.glue = limit(r.get(4), 11, 0);
    s.glueStyle = (uint8_t)r.get(2);
    for (int i = 0; i < kSlots; i++)
    {
        const uint32_t type = r.get(3);
        s.slot[i].type = (uint8_t)(type < (uint32_t)kColourCount ? type : (uint32_t)kColourOff);
        const ColourInfo& ci = kColours[s.slot[i].type];
        for (int k = 0; k < kSlotParams; k++)
        {
            const uint32_t v = r.get(4);
            s.slot[i].p[k] = k < ci.paramCount ? limit(v, ci.params[k].count, ci.defaults[k]) : 0;
        }
    }
    return s;
}

// ---------------------------------------------------------------- processor
struct SlotState
{
    // shared
    uint32_t rng = 0x9E3779B9u;
    float lpL = 0.0f, lpR = 0.0f;   // tone low-pass
    float lp2L = 0.0f, lp2R = 0.0f; // second pole (lo-fi)
    float hpL = 0.0f, hpR = 0.0f;   // wear high-pass state
    float noiseLp = 0.0f, noiseHp = 0.0f;
    float* delay = nullptr; // 2 x kDelayFrames
    int write = 0;
    float phase1 = 0.0f, phase2 = 0.0f, drift = 0.0f;
    // cassette dropouts
    float dropEnv = 0.0f, dropTarget = 0.0f;
    int dropLeft = 0;
    // vinyl crackle
    float click = 0.0f, pop = 0.0f;
    // lo-fi
    float holdPhase = 1.0f, holdL = 0.0f, holdR = 0.0f;
    // width
    float sideLp = 0.0f;
    // the ported colours
    colour::Cassette cassette;
    colour::Vinyl vinyl;
    colour::Lofi lofi;

    void reset(float* mem)
    {
        float* keep = mem;
        *this = SlotState();
        delay = keep;
        if (delay)
            memset(delay, 0, sizeof(float) * 2 * kDelayFrames);
    }
};

struct Engine::Impl
{
    SlotState slot[kSlots];
    uint8_t lastType[kSlots] = { 0xFF, 0xFF };
    float glueEnv = 0.0f; // detector (linear)
    float glueLpL = 0.0f, glueLpR = 0.0f; // the detector's high-pass
    float glueGain = 1.0f;
};

const uint32_t Engine::kMemoryBytes = (uint32_t)(sizeof(Engine::Impl) + 16 + kSlots * 2 * kDelayFrames * sizeof(float));

void Engine::attach(void* memory)
{
    if (memory == nullptr)
        return;
    uint8_t* m = (uint8_t*)memory;
    impl = new (m) Impl();
    float* d = (float*)(m + ((sizeof(Impl) + 15) & ~15u));
    for (int i = 0; i < kSlots; i++)
        impl->slot[i].reset(d + i * 2 * kDelayFrames);
}

void Engine::setSettings(const Settings& s)
{
    pending = s;
    changed = true;
}

void Engine::noteStarted(int track)
{
    if (live.duckOn && track == live.duckTrack)
        duckTriggers = duckTriggers + 1;
}

AUDIO_CORE_RAM float Engine::duckBlock(int n, float tempo)
{
    if (changed)
    {
        live = pending;
        changed = false;
    }
    if (duckTriggers != duckSeen)
    {
        duckSeen = duckTriggers;
        duckPos = 0.0f;
    }
    float g = 1.0f;
    if (live.duckOn && live.duckDepth > 0)
    {
        const float stepSamples = kSr * 60.0f / (tempo > 20.0f ? tempo : 120.0f) / 4.0f;
        const float R = duckReleaseSteps(live.duckRelease) * stepSamples;
        const float x = duckPos / R;
        const float d = (float)live.duckDepth / 10.0f;
        if (x < 1.0f)
        {
            if (live.duckShape == 0)
            {
                const float u = 1.0f - x;
                g = 1.0f - d * u * u; // smooth: down at once, back in a curve
            }
            else
            {
                // hard: held down for half the release, then back quickly
                g = x < 0.5f ? 1.0f - d : 1.0f - d * 0.5f * (1.0f + cosf(kPi * (x - 0.5f) * 2.0f));
            }
        }
    }
    duckPos += (float)n;
    if (duckPos > 1e8f)
        duckPos = 1e8f;
    duckNow = g;
    return g;
}

AUDIO_CORE_RAM void Engine::process(float* l, float* r, int n, const float* awayL, const float* awayR)
{
    if (impl == nullptr)
        return;
    Impl& s = *impl;
    const Settings& cfg = live;
    const float noiseGain = cfg.duckNoise ? duckNow : 1.0f;

    for (int k = 0; k < kSlots; k++)
    {
        const Slot& sl = cfg.slot[k];
        SlotState& st = s.slot[k];
        if (sl.type != s.lastType[k])
        {
            // a new colour starts from clean state (its delay line empty)
            st.reset(st.delay);
            s.lastType[k] = sl.type;
        }
        switch (sl.type)
        {
            // the ported colours (MasterColour.h): Airwindows Tape + CHOW wow & flutter + EffeTune
            // hiss / dropouts; EffeTune vinyl artifacts + CHOW wow; Airwindows DeRez3
            case kColourCassette:
                st.cassette.configure(sl.p);
                st.cassette.process(l, r, n, st.delay, noiseGain);
                break;
            case kColourVinyl:
                st.vinyl.configure(sl.p);
                st.vinyl.process(l, r, n, st.delay, noiseGain);
                break;
            case kColourLofi:
                st.lofi.configure(sl.p);
                st.lofi.process(l, r, n);
                break;
            case kColourWidth:
            {
                const float width = (float)(sl.p[0] < 11 ? sl.p[0] : 5) * 0.2f;
                const float c = onePole(kMonoBassHz[sl.p[1] < 4 ? sl.p[1] : 0]);
                const bool mono = sl.p[1] > 0;
                // wider than 100%: most Mini samples are mono (no sides to widen), so
                // the sides also get a short, bass-free echo of the middle (14 ms)
                const float spread = width > 1.0f ? (width - 1.0f) * 0.7f : 0.0f;
                const float hp = onePole(350.0f);
                const int haas = 617;
                for (int i = 0; i < n; i++)
                {
                    const float m = 0.5f * (l[i] + r[i]);
                    float sd = 0.5f * (l[i] - r[i]);
                    sd *= width;
                    if (st.delay && spread > 0.0f)
                    {
                        st.delay[st.write] = m;
                        const float late = st.delay[(st.write - haas) & kDelayMask];
                        st.write = (st.write + 1) & kDelayMask;
                        st.noiseLp += (late - st.noiseLp) * hp;
                        sd += (late - st.noiseLp) * spread;
                    }
                    if (mono)
                    {
                        st.sideLp += (sd - st.sideLp) * c;
                        sd -= st.sideLp; // the bass in the middle
                    }
                    l[i] = m + sd;
                    r[i] = m - sd;
                }
                break;
            }
            default: break;
        }
    }

    // glue: a bus compressor with a genre preset; the limiter after it catches the rest
    if (cfg.glue > 0)
    {
        const GlueStyleInfo& gs = glueStyleInfo(cfg.glueStyle);
        const float thresholdDb = -2.4f * (float)cfg.glue;
        const float slope = 1.0f - 1.0f / gs.ratio;
        const float makeupDb = -thresholdDb * slope * 0.4f;
        const float att = 1.0f - expf(-1.0f / (kSr * gs.attackMs * 0.001f));
        const float rel = 1.0f - expf(-1.0f / (kSr * gs.releaseMs * 0.001f));
        const float hp = onePole(gs.detectorHpHz);
        float grMax = 0.0f;
        // the detector runs every sample; the gain is worked out every 16
        // samples and slides there (log and pow are too slow per sample)
        for (int i0 = 0; i0 < n; i0 += 16)
        {
            const int i1 = i0 + 16 < n ? i0 + 16 : n;
            for (int i = i0; i < i1; i++)
            {
                // the detector hears the mix without its lowest bass, and without the duck
                float dl = l[i], dr = r[i];
                if (awayL != nullptr)
                {
                    dl += awayL[i];
                    dr += awayR[i];
                }
                if (hp < 1.0f)
                {
                    s.glueLpL += (dl - s.glueLpL) * hp;
                    s.glueLpR += (dr - s.glueLpR) * hp;
                    dl -= s.glueLpL;
                    dr -= s.glueLpR;
                }
                const float x = fabsf(dl) > fabsf(dr) ? fabsf(dl) : fabsf(dr);
                s.glueEnv += (x - s.glueEnv) * (x > s.glueEnv ? att : rel);
            }
            const float envDb = 20.0f * log10f(s.glueEnv + 1e-9f);
            float over = envDb - thresholdDb;
            float grDb = 0.0f;
            if (over > -3.0f)
            {
                // 6 dB soft knee
                over = over < 3.0f ? (over + 3.0f) * (over + 3.0f) / 12.0f : over;
                grDb = over * slope;
            }
            const float target = powf(10.0f, (makeupDb - grDb) / 20.0f);
            const float step = (target - s.glueGain) / (float)(i1 - i0);
            for (int i = i0; i < i1; i++)
            {
                s.glueGain += step;
                l[i] *= s.glueGain;
                r[i] *= s.glueGain;
            }
            grMax = grDb > grMax ? grDb : grMax;
        }
        glueGrDb = grMax;
    }
    else
    {
        glueGrDb = 0.0f;
    }

    // never let a colour effect leave bad values
    for (int i = 0; i < n; i++)
    {
        if (!(l[i] == l[i]) || l[i] > 8.0f || l[i] < -8.0f)
            l[i] = 0.0f;
        if (!(r[i] == r[i]) || r[i] > 8.0f || r[i] < -8.0f)
            r[i] = 0.0f;
    }
}

} // namespace master
} // namespace gibgob
