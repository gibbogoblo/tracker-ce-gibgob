#ifndef GIBGOB_STARTER_H_
#define GIBGOB_STARTER_H_

// GibGob OS genre starters: what a new project starts with after the welcome window's tempo.
//   Hip hop: a random hip hop kick, snare, clap and hat sample on tracks 1-4
//   Garage : tracks 1-4 BONOBONGO, a random kick, snare, clap and hat from the kits
//   Jungle : a random Think break on track 1, a Slice track in 8 even slices
// Here: which library samples fit and the random picks (no hardware); the Mini side
// (fGibGobHome.cpp) reads the library index or the folders and loads them.

#include <stdint.h>

namespace gibgob
{
namespace perc
{
struct Sound;
}
namespace starter
{

enum Choice : uint8_t
{
    kHiphop = 0,
    kGarage,
    kJungle,
    kChoiceCount
};

enum Role : uint8_t
{
    kKick = 0,
    kSnare,
    kClap,
    kHat,
    kThink, // a Think break
    kRoleCount
};

static constexpr int kPathMax = 160;

// does a sample fit a role (its library genre, category and kind: Library.h)
bool fits(int role, const char* path, int category, int kind);

// a random one of each role, the genre's own first (reservoir: each offered sample as likely)
struct Picker
{
    char path[kRoleCount][2][kPathMax]; // [role][0: the genre's, 1: any genre]
    uint32_t seen[kRoleCount][2];
    uint32_t rng;
    int genre; // library::Genre wanted

    void begin(int libraryGenre, uint32_t seed);
    // one sample: its path, library genre, category and kind
    void offer(const char* path, int genre, int category, int kind);
    // the pick for a role, nullptr: none at all
    const char* pick(int role) const;
    uint32_t next();
};

// the library index's line ("g;c;flags;recent;tenths;path") as the library would see it: the genre
// and category set on the Mini, else guessed; false: not a sample line
bool parseIndexLine(const char* line, int& genre, int& category, int& kind, const char*& path);

// Garage: a random BONOBONGO sound for a role from the kits (claps: the kits' clap snares)
void bongoSound(int role, uint32_t& rng, perc::Sound& out);

} // namespace starter
} // namespace gibgob

#endif
