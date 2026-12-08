#include "GibGobAutotuneNode.h"

#include "gibgob/Autotune.h"
#include <new>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif
#ifndef __BSS
#define __BSS(x)
#endif

namespace
{
constexpr int kNodes = 8;
// (zeroed before any constructor runs: the voices are made during static initialisation)
__BSS(SRAM_OC) alignas(AudioEffectGibGobAutotune) uint8_t s_nodeMemory[kNodes][sizeof(AudioEffectGibGobAutotune)];
__BSS(SRAM_OC) const void* s_owner[kNodes];
__BSS(SRAM_OC) int s_made;
} // namespace

AudioEffectGibGobAutotune* makeAutotuneNode(const void* owner)
{
    if (s_made >= kNodes) // (only 8 voices are ever made)
        return reinterpret_cast<AudioEffectGibGobAutotune*>(s_nodeMemory[kNodes - 1]);
    const int k = s_made++;
    s_owner[k] = owner;
    return new (s_nodeMemory[k]) AudioEffectGibGobAutotune();
}

void autotuneNodeMemory(const void** begin, unsigned* bytes)
{
    *begin = s_nodeMemory;
    *bytes = sizeof(s_nodeMemory);
}

AudioEffectGibGobAutotune* autotuneNodeOf(const void* owner)
{
    for (int k = 0; k < s_made; k++)
        if (s_owner[k] == owner)
            return reinterpret_cast<AudioEffectGibGobAutotune*>(s_nodeMemory[k]);
    return reinterpret_cast<AudioEffectGibGobAutotune*>(s_nodeMemory[kNodes - 1]);
}

AUDIO_CORE_RAM void AudioEffectGibGobAutotune::update(void)
{
    audio_block_t* l = receiveWritable(0);
    audio_block_t* r = receiveWritable(1);
    const bool input = l != nullptr || r != nullptr;
    const bool on = gibgob::autotune::voiceWants(m_voice);
    if (on && (input || gibgob::autotune::voiceRinging(m_voice)))
    {
        // a missing side (or the tail after the player stopped) is silence
        if (l == nullptr && (l = allocate()) != nullptr)
            memset(l->data, 0, sizeof(l->data));
        if (r == nullptr && (r = allocate()) != nullptr)
            memset(r->data, 0, sizeof(r->data));
        if (l != nullptr && r != nullptr)
            gibgob::autotune::processVoice(m_voice, l->data, r->data, AUDIO_BLOCK_SAMPLES, input);
    }
    else if (!on)
        gibgob::autotune::processVoice(m_voice, nullptr, nullptr, 0, false); // (notes it is off)
    if (l)
    {
        transmit(l, 0);
        release(l);
    }
    if (r)
    {
        transmit(r, 1);
        release(r);
    }
}
