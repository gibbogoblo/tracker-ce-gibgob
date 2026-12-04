#include "gibgob/Starter.h"

#include "gibgob/Library.h"
#include "gibgob/perc/Perc.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace gibgob
{
namespace starter
{

namespace lib = gibgob::library;

namespace
{
// `word` anywhere in `hay`, no case
bool has(const char* hay, const char* word)
{
    const size_t wl = strlen(word);
    for (const char* p = hay; *p; ++p)
    {
        size_t k = 0;
        while (k < wl && p[k] && tolower((unsigned char)p[k]) == word[k])
            ++k;
        if (k == wl)
            return true;
    }
    return false;
}

const char* fileOf(const char* path)
{
    const char* s = strrchr(path, '/');
    return s ? s + 1 : path;
}
} // namespace

bool fits(int role, const char* path, int category, int kind)
{
    const char* file = fileOf(path);
    const bool hit = kind != lib::kKindLoop;
    switch (role)
    {
        case kKick: return hit && category == lib::kCatKicks;
        case kSnare: return hit && category == lib::kCatSnares && !has(file, "clap");
        case kClap: return hit && category == lib::kCatSnares && has(file, "clap");
        case kHat:
            // a closed hat: the beat's ticking, not a crash or an open hat
            return hit && category == lib::kCatHats && (has(file, "hat") || has(file, "hh")) &&
                   !has(file, "open") && !has(file, "_oh") && !has(file, " oh");
        case kThink: return kind != lib::kKindShot && has(path, "think");
        default: return false;
    }
}

uint32_t Picker::next()
{
    // xorshift32
    uint32_t x = rng ? rng : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng = x;
    return x;
}

void Picker::begin(int libraryGenre, uint32_t seed)
{
    memset(path, 0, sizeof(path));
    memset(seen, 0, sizeof(seen));
    rng = seed ? seed : 1u;
    genre = libraryGenre;
}

void Picker::offer(const char* p, int g, int category, int kind)
{
    if (strlen(p) >= (size_t)kPathMax)
        return;
    for (int r = 0; r < kRoleCount; r++)
    {
        if (!fits(r, p, category, kind))
            continue;
        for (int tier = 0; tier < 2; tier++)
        {
            if (tier == 0 && g != genre)
                continue;
            // the n-th sample that fits replaces the pick with a chance of 1 in n
            const uint32_t n = ++seen[r][tier];
            if (next() % n == 0)
                snprintf(path[r][tier], kPathMax, "%s", p);
        }
    }
}

const char* Picker::pick(int role) const
{
    if (role < 0 || role >= kRoleCount)
        return nullptr;
    if (seen[role][0] > 0)
        return path[role][0];
    if (seen[role][1] > 0)
        return path[role][1];
    return nullptr;
}

bool parseIndexLine(const char* line, int& genre, int& category, int& kind, const char*& path)
{
    int g = 0, c = 0, flags = 0, recent = 0, used = 0;
    if (sscanf(line, "%d;%d;%d;%d;%n", &g, &c, &flags, &recent, &used) < 4 || used <= 0)
        return false;
    unsigned tenths = 0;
    if (line[used] != '/')
    {
        int more = 0;
        if (sscanf(line + used, "%u;%n", &tenths, &more) < 1 || more <= 0)
            return false;
        used += more;
    }
    if (line[used] != '/')
        return false;
    path = line + used;
    genre = (flags & lib::kFlagGenreSet) && g >= 0 && g < lib::kGenreCount ? g : lib::Index::guessGenre(path);
    category = (flags & lib::kFlagCatSet) && c >= 0 && c < lib::kCatCount ? c : lib::Index::guessCategory(path);
    kind = lib::Index::guessKind(path, (uint16_t)(tenths > lib::kLengthBad ? lib::kLengthBad : tenths));
    return true;
}

void bongoSound(int role, uint32_t& rng, perc::Sound& out)
{
    auto rnd = [&rng]()
    {
        uint32_t x = rng ? rng : 0x9E3779B9u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rng = x;
        return x;
    };
    const int kits = perc::kitCount();
    if (kits <= 0)
    {
        perc::initSound(out, role == kKick ? perc::kDrum : role == kHat ? perc::kHihat : perc::kSnare);
        return;
    }
    const int slot = role == kKick ? perc::kSlotD1 : role == kHat ? perc::kSlotClosedHat : perc::kSlotSnare;
    // a snare or a clap: the kits' snares are one or the other (a clap repeats its attack, mostly noise)
    auto isClap = [](const perc::Sound& s) { return s.value[perc::pRepeat] >= 2 && s.value[perc::pNoiseMix] >= 60; };
    const int start = (int)(rnd() % (uint32_t)kits);
    for (int k = 0; k < kits; k++)
    {
        perc::soundFromKit((start + k) % kits, slot, out);
        if (role == kSnare && (out.value[perc::pRepeat] != 0))
            continue;
        if (role == kClap && !isClap(out))
            continue;
        return;
    }
    // none like that: the random kit's, a clap made of its snare
    perc::soundFromKit(start, slot, out);
    if (role == kClap)
    {
        out.value[perc::pRepeat] = 4;
        out.value[perc::pNoiseMix] = 110;
    }
}

// the file name without folder or .wav, lower case
static void baseName(const char* path, char* out, int outLen)
{
    const char* f = fileOf(path);
    int n = 0;
    for (; f[n] && n < outLen - 1; n++)
        out[n] = (char)tolower((unsigned char)f[n]);
    out[n] = 0;
    if (n > 4 && strcmp(out + n - 4, ".wav") == 0)
        out[n - 4] = 0;
}

void ShakePicker::begin(const char* fileName, uint32_t seed)
{
    baseName(fileName ? fileName : "", want, sizeof(want));
    category = lib::Index::guessCategory(want);
    genre = lib::Index::guessGenre(want);
    kind = lib::Index::guessKind(want, lib::kLengthUnread);
    found = false;
    memset(path, 0, sizeof(path));
    seen[0] = seen[1] = 0;
    rng = seed ? seed : 1u;
}

void ShakePicker::learn(const char* p, int g, int c, int k)
{
    if (found || !want[0])
        return;
    char b[48];
    baseName(p, b, sizeof(b));
    if (strcmp(b, want) != 0)
        return;
    found = true;
    category = c;
    genre = g;
    kind = k;
}

void ShakePicker::offer(const char* p, int g, int c, int k)
{
    if (category == lib::kCatNone || c != category || strlen(p) >= (size_t)kPathMax)
        return;
    // one-shots for a one-shot, loops for a loop (an unknown length goes either way)
    const bool wantLoop = kind == lib::kKindLoop;
    if (k != lib::kKindUnknown && (k == lib::kKindLoop) != wantLoop)
        return;
    char b[48];
    baseName(p, b, sizeof(b));
    if (strcmp(b, want) == 0)
        return; // not itself
    for (int tier = 0; tier < 2; tier++)
    {
        if (tier == 0 && (genre == lib::kGenreNone || g != genre))
            continue;
        const uint32_t n = ++seen[tier];
        uint32_t x = rng;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rng = x;
        if (x % n == 0)
            snprintf(path[tier], kPathMax, "%s", p);
    }
}

const char* ShakePicker::pick() const
{
    if (seen[0] > 0)
        return path[0];
    if (seen[1] > 0)
        return path[1];
    return nullptr;
}

} // namespace starter
} // namespace gibgob
