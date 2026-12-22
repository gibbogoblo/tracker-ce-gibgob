#include "AudioProfile.h"
#if __has_include("config.h")
#include "config.h"
#endif
#ifndef AUDIO_CORE_RAM
#define AUDIO_CORE_RAM
#endif

#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif
#ifndef __NOINIT
#define __NOINIT(x)
#endif
#ifndef __BSS
#define __BSS(x)
#endif

namespace audioprof
{

namespace
{
constexpr int kMaxRanges = 12;
constexpr uint32_t kBlockUs = 2902; // 128 samples at 44.1 kHz

struct Range
{
    uintptr_t begin, end;
    Part part;
};

struct State
{
    uint32_t magic;
    Range ranges[kMaxRanges];
    int rangeCount;
    // this block
    uint32_t cur[kPartCount];
    uint32_t curSub[kSubCount];
    // the window (since the last read)
    uint32_t sum[kPartCount];
    uint32_t sumSub[kSubCount];
    uint64_t sumTotal;
    uint32_t blocks;
    uint32_t peakTotal;
    uint32_t peak[kPartCount];
    uint16_t late, shed;
    Snapshot shown;
};
constexpr uint32_t kMagic = 0x47475046; // "GGPF"

// (the fast memory is full: the figures live in the external memory, set up at start-up)
__NOINIT(EXTERNAL_RAM) State s_state;
// the two words the synths read every block, in the on-chip memory
__BSS(SRAM_OC) uint32_t s_blockStart;
__BSS(SRAM_OC) uint32_t s_blockCycles;
__BSS(SRAM_OC) uint32_t s_cyclesPerUs;
__BSS(SRAM_OC) uint32_t s_lastMark;
__BSS(SRAM_OC) volatile bool s_on;

// Four complete half-second buckets plus the current partial bucket.
// The interrupt does no division, display work or graph traversal here.
struct Bucket
{
    uint32_t peak;
    uint16_t blocks, late, skipped[3];
};
__BSS(SRAM_OC) Bucket recent[5];
__BSS(SRAM_OC) unsigned current;
__BSS(SRAM_OC) History frozen;

uint8_t percent(uint64_t cycles, uint32_t blocks)
{
    if (s_blockCycles == 0 || blocks == 0)
        return 0;
    const uint64_t p = cycles * 100u / ((uint64_t)s_blockCycles * blocks);
    return (uint8_t)(p > 255 ? 255 : p);
}
} // namespace

uint32_t now()
{
#if defined(__arm__)
    return *reinterpret_cast<volatile uint32_t*>(0xE0001004u); // DWT->CYCCNT
#else
    return 0;
#endif
}

void init(uint32_t cyclesPerUs)
{
    memset(&s_state, 0, sizeof(s_state));
    memset(recent, 0, sizeof(recent));
    frozen = {};
    current = 0;
    s_state.magic = kMagic;
    s_cyclesPerUs = cyclesPerUs;
    s_blockCycles = cyclesPerUs * kBlockUs;
    s_on = false;
}

void addRange(const void* begin, size_t bytes, Part p)
{
    if (s_state.magic != kMagic || s_state.rangeCount >= kMaxRanges || begin == nullptr)
        return;
    Range& r = s_state.ranges[s_state.rangeCount++];
    r.begin = (uintptr_t)begin;
    r.end = (uintptr_t)begin + bytes;
    r.part = p;
}

void enable(bool on)
{
    if (on && !s_on && s_state.magic == kMagic)
    {
        s_on = false; // (the audio leaves the figures alone while they are cleared)
        memset(s_state.sum, 0, sizeof(s_state.sum));
        memset(s_state.sumSub, 0, sizeof(s_state.sumSub));
        memset(s_state.peak, 0, sizeof(s_state.peak));
        s_state.sumTotal = 0;
        s_state.blocks = 0;
        s_state.peakTotal = 0;
        s_state.late = s_state.shed = 0;
        memset(&s_state.shown, 0, sizeof(s_state.shown));
        // Once enabled, the ISR writes only to the detailed counters.
        s_on = true;
        __asm volatile("" ::: "memory");
        frozen = {};
        uint32_t high = 0;
        for (auto& b : recent)
        {
            frozen.blocks += b.blocks;
            frozen.late += b.late;
            for (int i = 0; i < 3; ++i)
                frozen.skipped[i] += b.skipped[i];
            if (b.peak > high)
                high = b.peak;
            b = {};
        }
        current = 0;
        frozen.peak = percent(high, 1);
    }
    else if (!on)
        s_on = false;
}

// Main thread, with audio interrupts masked.
History liveHistory()
{
    History h{};
    if (s_on) return h;
    uint32_t peak = 0;
    for (const auto& b : recent)
    {
        h.blocks += b.blocks;
        h.late += b.late;
        for (int i = 0; i < 3; ++i) h.skipped[i] += b.skipped[i];
        if (b.peak > peak) peak = b.peak;
    }
    h.peak = percent(peak, 1);
    return h;
}

const History& beforeHelp()
{
    return frozen;
}

bool enabled()
{
    return s_on;
}

void read(Snapshot& out)
{
    memset(&out, 0, sizeof(out));
    if (!s_on)
        return;
    // a copy taken with the audio held off for a moment
    State copy;
    __asm volatile("" ::: "memory");
#if defined(__arm__)
    uint32_t primask;
    __asm volatile("mrs %0, primask\n cpsid i" : "=r"(primask)::"memory");
#endif
    memcpy(copy.sum, s_state.sum, sizeof(copy.sum));
    memcpy(copy.sumSub, s_state.sumSub, sizeof(copy.sumSub));
    memcpy(copy.peak, s_state.peak, sizeof(copy.peak));
    copy.sumTotal = s_state.sumTotal;
    copy.blocks = s_state.blocks;
    copy.peakTotal = s_state.peakTotal;
    copy.late = s_state.late;
    copy.shed = s_state.shed;
    memset(s_state.sum, 0, sizeof(s_state.sum));
    memset(s_state.sumSub, 0, sizeof(s_state.sumSub));
    memset(s_state.peak, 0, sizeof(s_state.peak));
    s_state.sumTotal = 0;
    s_state.blocks = 0;
    s_state.peakTotal = 0;
    s_state.late = s_state.shed = 0;
#if defined(__arm__)
    __asm volatile("msr primask, %0" ::"r"(primask) : "memory");
#endif
    if (copy.blocks == 0)
        return;
    out.valid = true;
    out.avgTotal = percent(copy.sumTotal, copy.blocks);
    out.peakTotal = percent(copy.peakTotal, 1);
    for (int i = 0; i < kPartCount; i++)
    {
        out.avg[i] = percent(copy.sum[i], copy.blocks);
        out.peak[i] = percent(copy.peak[i], 1);
    }
    for (int i = 0; i < kSubCount; i++)
        out.subAvg[i] = percent(copy.sumSub[i], copy.blocks);
    out.late = copy.late;
    out.shed = copy.shed;
}

void refresh()
{
    Snapshot snap;
    read(snap);
    if (snap.valid)
        s_state.shown = snap;
}

const Snapshot& shown()
{
    return s_state.shown;
}

AUDIO_CORE_RAM void blockStart()
{
    s_blockStart = now();
    if (!s_on)
        return;
    memset(s_state.cur, 0, sizeof(s_state.cur));
    memset(s_state.curSub, 0, sizeof(s_state.curSub));
    s_lastMark = s_blockStart;
}

AUDIO_CORE_RAM void sequencerDone()
{
    if (!s_on)
        return;
    const uint32_t t = now();
    s_state.cur[kSequencer] += t - s_lastMark;
    s_lastMark = t;
}

AUDIO_CORE_RAM Part partOf(const void* node)
{
    const uintptr_t a = (uintptr_t)node;
    for (int i = 0; i < s_state.rangeCount; i++)
    {
        const Range& r = s_state.ranges[i];
        if (a >= r.begin && a < r.end)
            return r.part;
    }
    return kOther;
}

AUDIO_CORE_RAM void addCycles(Part p, uint32_t cycles)
{
    s_state.cur[p] += cycles;
}

AUDIO_CORE_RAM void addSub(Sub sub, uint32_t cycles)
{
    if (s_on)
        s_state.curSub[sub] += cycles;
}

AUDIO_CORE_RAM void blockEnd(uint32_t blockCycles)
{
    if (!s_on)
    {
        if (!s_blockCycles)
            return;
        Bucket& b = recent[current];
        if (blockCycles > b.peak)
            b.peak = blockCycles;
        if (blockCycles > s_blockCycles)
            ++b.late;
        if (++b.blocks == 172)
        {
            current = current == 4 ? 0 : current + 1;
            recent[current] = {};
        }
        return;
    }
    State& st = s_state;
    for (int i = 0; i < kPartCount; i++)
        st.sum[i] += st.cur[i];
    for (int i = 0; i < kSubCount; i++)
        st.sumSub[i] += st.curSub[i];
    st.sumTotal += blockCycles;
    st.blocks++;
    if (blockCycles > st.peakTotal)
    {
        st.peakTotal = blockCycles;
        memcpy(st.peak, st.cur, sizeof(st.peak));
    }
    if (s_blockCycles != 0 && blockCycles > s_blockCycles && st.late < 0xFFFF)
        st.late++;
}

AUDIO_CORE_RAM void countShed(int part)
{
    if (!s_on && part >= 0 && part < 3)
        ++recent[current].skipped[part];
    if (s_on && s_state.shed < 0xFFFF)
        s_state.shed++;
}

uint32_t blockStartCycles()
{
    return s_blockStart;
}

uint32_t blockCycles()
{
    return s_blockCycles;
}

} // namespace audioprof
