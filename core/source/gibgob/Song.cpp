#include "gibgob/Song.h"

#include "mtStructs.h"

#include <string.h>

namespace gibgob
{
namespace song
{

namespace
{
constexpr uint8_t kBoundsMagic = 0x5C; // in MIDI instrument 7's spare bytes: the bounds are kept
constexpr int kFirstBoundInstr = 2;    // MIDI instruments 2 .. 6: 5 x 7 = 35 bytes (32 used)

bool bit(const uint8_t* b, int i)
{
    return (b[i >> 3] >> (i & 7)) & 1;
}
} // namespace

int decode(const uint8_t* playlist, const uint8_t* bounds, Clip* out, int maxOut)
{
    // a new project: "1" and then the end is the stock default, not a song yet
    if (bounds == nullptr && playlist[0] == 1 && playlist[1] == 0)
        return 0;
    int n = 0;
    for (int i = 0; i < kPlaylistSize && playlist[i] != 0; i++)
    {
        const bool starts = n == 0 || (bounds != nullptr ? bit(bounds, i) : playlist[i] != out[n - 1].pattern) ||
                            out[n - 1].pattern != playlist[i] || out[n - 1].repeats >= kMaxRepeats;
        if (starts)
        {
            if (n >= maxOut)
                break;
            out[n].pattern = playlist[i];
            out[n].repeats = 1;
            n++;
        }
        else
        {
            out[n - 1].repeats++;
        }
    }
    return n;
}

bool encode(const Clip* clips, int n, uint8_t* playlist, uint8_t* bounds)
{
    int total = 0;
    for (int c = 0; c < n; c++)
        total += clips[c].repeats < 1 ? 1 : clips[c].repeats;
    if (total > kPlaylistSize - 1)
        return false; // (a 0 after the last pass ends the song)
    memset(playlist, 0, kPlaylistSize);
    memset(bounds, 0, kBoundBytes);
    int at = 0;
    for (int c = 0; c < n; c++)
    {
        bounds[at >> 3] |= (uint8_t)(1u << (at & 7));
        const int r = clips[c].repeats < 1 ? 1 : (clips[c].repeats > kMaxRepeats ? kMaxRepeats : clips[c].repeats);
        for (int k = 0; k < r; k++)
            playlist[at++] = clips[c].pattern;
    }
    if (n == 0)
        playlist[0] = 1; // the stock default: the sequencer always has a pattern to play
    return true;
}

int clipAt(const Clip* clips, int n, int playlistPos, int* repeat)
{
    int at = 0;
    for (int c = 0; c < n; c++)
    {
        if (playlistPos < at + clips[c].repeats)
        {
            if (repeat != nullptr)
                *repeat = playlistPos - at;
            return playlistPos >= at ? c : -1;
        }
        at += clips[c].repeats;
    }
    return -1;
}

int clipStart(const Clip* clips, int n, int clip)
{
    int at = 0;
    for (int c = 0; c < n && c < clip; c++)
        at += clips[c].repeats;
    return at;
}

// ---------------------------------------------------------------------------
int clips(Clip* out, int maxOut)
{
    const auto& v = mtProject.values;
    if (v.midiInstrument[7].reserved[0] != kBoundsMagic)
        return decode(mtProject.song.playlist, nullptr, out, maxOut);
    uint8_t bounds[kBoundBytes];
    for (int i = 0; i < kBoundBytes; i++)
        bounds[i] = v.midiInstrument[kFirstBoundInstr + i / 7].reserved[i % 7];
    // no clips kept and the stock default playlist: empty
    bool any = false;
    for (int i = 0; i < kBoundBytes; i++)
        any = any || bounds[i] != 0;
    if (!any && mtProject.song.playlist[0] == 1 && mtProject.song.playlist[1] == 0)
        return 0;
    bounds[0] |= 1; // (the first pass always starts a clip)
    return decode(mtProject.song.playlist, bounds, out, maxOut);
}

bool setClips(const Clip* c, int n)
{
    uint8_t playlist[kPlaylistSize];
    uint8_t bounds[kBoundBytes];
    if (!encode(c, n, playlist, bounds))
        return false;
    if (n == 0)
        memset(bounds, 0, sizeof(bounds)); // no clips: the default playlist reads as empty
    memcpy(mtProject.song.playlist, playlist, kPlaylistSize);
    auto& v = mtProject.values;
    for (int i = 0; i < kBoundBytes; i++)
        v.midiInstrument[kFirstBoundInstr + i / 7].reserved[i % 7] = bounds[i];
    v.midiInstrument[7].reserved[0] = kBoundsMagic;
    return true;
}

// ---------------------------------------------------------------------------
namespace
{
constexpr uint8_t kLaunchMagic = 0x6C;
constexpr int kLaunchInstr = 8; // MIDI instruments 8 (patterns 1 .. 7) and 9 (pattern 8, mode, magic)
} // namespace

Launch launch()
{
    const auto& v = mtProject.values;
    Launch l;
    if (v.midiInstrument[kLaunchInstr + 1].reserved[2] != kLaunchMagic)
    {
        for (int i = 0; i < kLaunchClips; i++)
            l.pattern[i] = (uint8_t)(i + 1);
        l.restart = true;
        return l;
    }
    for (int i = 0; i < kLaunchClips; i++)
        l.pattern[i] = v.midiInstrument[kLaunchInstr + i / 7].reserved[i % 7];
    l.restart = v.midiInstrument[kLaunchInstr + 1].reserved[1] == 0;
    return l;
}

void setLaunch(const Launch& l)
{
    auto& v = mtProject.values;
    for (int i = 0; i < kLaunchClips; i++)
        v.midiInstrument[kLaunchInstr + i / 7].reserved[i % 7] = l.pattern[i];
    v.midiInstrument[kLaunchInstr + 1].reserved[1] = l.restart ? 0 : 1;
    v.midiInstrument[kLaunchInstr + 1].reserved[2] = kLaunchMagic;
}

} // namespace song
} // namespace gibgob
