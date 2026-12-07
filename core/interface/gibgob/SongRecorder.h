#ifndef GIBGOB_SONGRECORDER_H_
#define GIBGOB_SONGRECORDER_H_

// GibGob OS song record: a hold of Rec on the song page arms it. The take starts when play does
// and ends at Stop or when the song's last clip has played; the effects ring out, and then the
// song page asks: save it to the card (Export/<project>/Song takes/Take NN.wav) or delete it.
//
// It records the very end of the output: after the master FX, the CHIMP OUT effects and the
// limiter, exactly what comes out of the headphones. The sound waits in the free end of the
// sample memory (gibgob/SongTake.h does the take itself).

#include <stdint.h>

namespace gibgob
{
namespace songrec
{

enum class State : uint8_t
{
    Off,
    Armed,     // waiting for play
    Recording, // the song plays
    Tail,      // stopped: the effects ring out
    Ask,       // save or delete?
    Saving,    // writing the card
};

State state();
// armed <-> off (not while a take is recording, asked about or saved). msg: what happened, for a popup
void toggleArm(char* msg, int msgLen);
// call often (the main loop): watches the take, writes the card
void poll();

float seconds();    // recorded so far (Recording, Tail) / the take's length (Ask, Saving)
float maxSeconds(); // room in the memory (Armed)
bool full();        // the memory ran out: the take ends there
int saveProgress(); // 0..100 (Saving)

// the answer (Ask)
void save();
void discard();

} // namespace songrec
} // namespace gibgob

#endif
