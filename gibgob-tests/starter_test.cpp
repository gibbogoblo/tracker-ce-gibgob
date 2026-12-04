// genre starters: which samples fit, the random picks, the garage BONOBONGO sounds
#include "gibgob/Library.h"
#include "gibgob/Starter.h"
#include "gibgob/perc/Perc.h"
#include <stdio.h>
#include <string.h>

using namespace gibgob;
static int fails = 0;
#define CHECK(c)                                                    \
    do                                                              \
    {                                                               \
        if (!(c))                                                   \
        {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            fails++;                                                \
        }                                                           \
    } while (0)

static const char* const kPaths[] = {
    "/Instruments/_Breaks & Beats 3_hiphop/one-shots/drum_hits/kicks/BB3_kick_kevin.wav",
    "/Instruments/_Breaks & Beats 3_hiphop/one-shots/drum_hits/snares/BB3_snare_gross.wav",
    "/Instruments/_Breaks & Beats 3_hiphop/one-shots/drum_hits/claps/BB3_clap_digi.wav",
    "/Instruments/_Breaks & Beats 3_hiphop/one-shots/drum_hits/hats/BB3_hat_closed_currysauce.wav",
    "/Instruments/_Breaks & Beats 3_hiphop/one-shots/drum_hits/hats/BB3_hat_open_wide.wav",
    "/Instruments/_Breaks & Beats 3_hiphop/loops/BB3_90_drum_break_bigcheese.wav",
    "/Instruments/_JUNGLE/drum_hits/cj_kick_one_shot_live_mid_skul.wav",
    "/Instruments/_JUNGLE/drum_hits/cj_snare_one_shot_live_jacb.wav",
    "/Instruments/_Think_breaks/KTB1_114_ThinkBreakOne_Original.wav",
    "/Instruments/_Think_breaks/KTB1_114_ThinkBreakTwo_Original.wav",
};

int main()
{
    namespace lib = gibgob::library;
    namespace st = gibgob::starter;
    // every seed picks hip hop's own, never the jungle kick or the open hat
    for (uint32_t seed = 1; seed < 200; seed++)
    {
        st::Picker pk;
        pk.begin(lib::kGenreHiphop, seed * 2654435761u);
        for (const char* p : kPaths)
            pk.offer(p, lib::Index::guessGenre(p), lib::Index::guessCategory(p), lib::Index::guessKind(p, lib::kLengthUnread));
        CHECK(pk.pick(st::kKick) && strstr(pk.pick(st::kKick), "BB3_kick"));
        CHECK(pk.pick(st::kSnare) && strstr(pk.pick(st::kSnare), "BB3_snare"));
        CHECK(pk.pick(st::kClap) && strstr(pk.pick(st::kClap), "clap"));
        CHECK(pk.pick(st::kHat) && strstr(pk.pick(st::kHat), "hat_closed"));
        CHECK(pk.pick(st::kThink) && strstr(pk.pick(st::kThink), "ThinkBreak")); // any genre will do
    }
    // both Think breaks come up
    {
        int one = 0, two = 0;
        for (uint32_t seed = 1; seed < 100; seed++)
        {
            st::Picker pk;
            pk.begin(lib::kGenreJungle, seed * 2654435761u);
            for (const char* p : kPaths)
                pk.offer(p, lib::Index::guessGenre(p), lib::Index::guessCategory(p), lib::Index::guessKind(p, lib::kLengthUnread));
            one += strstr(pk.pick(st::kThink), "One") != nullptr;
            two += strstr(pk.pick(st::kThink), "Two") != nullptr;
        }
        CHECK(one > 20 && two > 20);
    }
    // an index line: the length counts, a genre set on the Mini wins
    {
        int g, c, k;
        const char* p;
        CHECK(st::parseIndexLine("0;0;0;0;3;/Samples/x/kick.wav", g, c, k, p));
        CHECK(k == lib::kKindShot && c == lib::kCatKicks && strcmp(p, "/Samples/x/kick.wav") == 0);
        CHECK(st::parseIndexLine("0;0;0;0;50;/Samples/x/kick.wav", g, c, k, p) && k == lib::kKindLoop);
        CHECK(st::parseIndexLine("2;0;2;0;0;/Samples/hiphop/kick.wav", g, c, k, p) && g == lib::kGenreGarage);
        CHECK(!st::parseIndexLine("GIBGOBLIB 2", g, c, k, p));
    }
    // garage: the kits' kicks, snares (no repeat), claps (repeats, noise) and closed hats
    for (uint32_t seed = 1; seed < 50; seed++)
    {
        uint32_t rng = seed * 7919u;
        perc::Sound s;
        st::bongoSound(st::kKick, rng, s);
        CHECK(s.type == perc::kDrum);
        st::bongoSound(st::kSnare, rng, s);
        CHECK(s.type == perc::kSnare && s.value[perc::pRepeat] == 0);
        st::bongoSound(st::kClap, rng, s);
        CHECK(s.type == perc::kSnare && s.value[perc::pRepeat] >= 2);
        st::bongoSound(st::kHat, rng, s);
        CHECK(s.type == perc::kHihat && !s.hatOpen);
    }
    // Shake the Tree: the playing sample is found in the index, the pick is the same category and
    // kind, its genre first, never itself
    {
        struct Row { const char* path; int g, c, k; };
        const Row rows[] = {
            { "/Samples/_mine/jungle/amen snare 3.wav", lib::kGenreJungle, lib::kCatSnares, lib::kKindShot },
            { "/Samples/_mine/jungle/snare tight.wav", lib::kGenreJungle, lib::kCatSnares, lib::kKindShot },
            { "/Samples/_mine/jungle/snare roll.wav", lib::kGenreJungle, lib::kCatSnares, lib::kKindLoop },
            { "/Samples/hiphop/snare dusty.wav", lib::kGenreHiphop, lib::kCatSnares, lib::kKindShot },
            { "/Samples/_mine/jungle/kick 1.wav", lib::kGenreJungle, lib::kCatKicks, lib::kKindShot },
        };
        int jungle = 0, hiphop = 0;
        for (uint32_t seed = 1; seed < 200; seed++)
        {
            st::ShakePicker sp;
            sp.begin("AMEN SNARE 3", seed);
            for (const Row& r : rows)
                sp.learn(r.path, r.g, r.c, r.k);
            CHECK(sp.found && sp.category == lib::kCatSnares && sp.genre == lib::kGenreJungle);
            for (const Row& r : rows)
                sp.offer(r.path, r.g, r.c, r.k);
            const char* pk = sp.pick();
            CHECK(pk != nullptr && strcmp(pk, rows[1].path) == 0); // the only other jungle snare shot
            // without the jungle one: another genre's snare shot
            st::ShakePicker q;
            q.begin("amen snare 3.wav", seed);
            for (const Row& r : rows)
                q.learn(r.path, r.g, r.c, r.k);
            for (int i = 0; i < 5; i++)
                if (i != 1)
                    q.offer(rows[i].path, rows[i].g, rows[i].c, rows[i].k);
            pk = q.pick();
            CHECK(pk != nullptr && strcmp(pk, rows[3].path) == 0);
            if (pk && strstr(pk, "jungle"))
                jungle++;
            else
                hiphop++;
        }
        CHECK(hiphop > 0 && jungle == 0);
        // not in the index: guessed from its name
        st::ShakePicker g;
        g.begin("my kick 7", 3);
        CHECK(!g.found && g.category == lib::kCatKicks);
    }
    if (fails == 0)
        printf("starter_test: all passed\n");
    return fails ? 1 : 0;
}
