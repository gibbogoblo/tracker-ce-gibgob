#ifndef GIBGOB_AUTOTUNE_NODE_H_
#define GIBGOB_AUTOTUNE_NODE_H_

// GibGob OS: a sample voice's autotune, right after its sample player (before the bit depth,
// filter and amp), so every play mode goes through it: one shot, loops, Slice and Stretch.
// Off (the track's Autotune at 0), blocks pass straight through.

#include "AudioStream.h"

class AudioEffectGibGobAutotune : public AudioStream
{
  public:
    AudioEffectGibGobAutotune()
      : AudioStream(2, inputQueueArray)
    {
    }
    void setVoice(int voice) { m_voice = voice; }
    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
    int m_voice = -1;
};

// The fast memory the voices live in is full, so each voice's node lives in the on-chip RAM.
// A voice makes it while it is being constructed (from a member that takes no room, declared
// between its sample player and its bit depth), so the audio updates them in that order.
AudioEffectGibGobAutotune* makeAutotuneNode(const void* owner);
AudioEffectGibGobAutotune* autotuneNodeOf(const void* owner);
// where the nodes live (the CPU breakdown counts them as the sample voices)
void autotuneNodeMemory(const void** begin, unsigned* bytes);
struct AutotuneNodeMaker
{
    explicit AutotuneNodeMaker(const void* owner) { makeAutotuneNode(owner); }
};

#endif
