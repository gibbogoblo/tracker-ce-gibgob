#include "GibGobPerformNode.h"

#include "gibgob/Master.h"
#include "gibgob/Perform.h"
#include "gibgob/perc/PercDevice.h"
#include "AudioProfile.h"
#include "config.h"
#include "mixer.h"
#include <string.h>

AudioEffectGibGobPerform& gibgobPerformNode()
{
    static AudioEffectGibGobPerform node;
    return node;
}

AUDIO_CORE_RAM void AudioEffectGibGobPerform::update(void)
{
    audio_block_t* left = receiveWritable(0);
    audio_block_t* right = receiveWritable(1);

    gibgob::perform::Engine& engine = gibgob::perform::engine();
    if (!engine.ready())
    {
        if (left)
        {
            transmit(left, 0);
            release(left);
        }
        if (right)
        {
            transmit(right, 1);
            release(right);
        }
        return;
    }

    // a missing block is silence: the effects still run (tails, recording)
    if (left == nullptr)
    {
        left = allocate();
        if (left)
            memset(left->data, 0, sizeof(left->data));
    }
    if (right == nullptr)
    {
        right = allocate();
        if (right)
            memset(right->data, 0, sizeof(right->data));
    }
    if (left == nullptr || right == nullptr)
    {
        if (left)
        {
            transmit(left, 0);
            release(left);
        }
        if (right)
        {
            transmit(right, 1);
            release(right);
        }
        return;
    }

    // kept off the interrupt stack (only the audio interrupt uses them)
    static float l[AUDIO_BLOCK_SAMPLES], r[AUDIO_BLOCK_SAMPLES];
    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
    {
        l[i] = (float)left->data[i] * (1.0f / 32768.0f);
        r[i] = (float)right->data[i] * (1.0f / 32768.0f);
    }
    // what the duck took out of this block: the tracks mixer's (libs/Audio/mixer.h, kept in its
    // buffer in the on-chip RAM), BONOBONGO's added to the same buffer below
    float* awayL = g_gibgobDuckAway[0];
    float* awayR = g_gibgobDuckAway[1];
    bool away = g_gibgobDuckAwayOn[0] || g_gibgobDuckAwayOn[1];
    if (!g_gibgobDuckAwayOn[0])
        memset(awayL, 0, sizeof(g_gibgobDuckAway[0]));
    if (!g_gibgobDuckAwayOn[1])
        memset(awayR, 0, sizeof(g_gibgobDuckAway[1]));
    // PERC's drum voices join the mix here: CHIMP OUT and the master effects work on them too.
    // They duck like the sample tracks (the same gain, the same ramp over the block): all but the kick
    static float s_duckPrev = 1.0f;
    const float duckNow = (float)g_gibgobDuckQ16 * (1.0f / 65536.0f);
    const int kick = gibgob::master::duckExemptTrack();
    uint32_t t0 = audioprof::now();
    if (kick >= 0 || s_duckPrev < 1.0f || duckNow < 1.0f)
    {
        gibgob::perc::render(l, r, AUDIO_BLOCK_SAMPLES, s_duckPrev, duckNow, kick, awayL, awayR);
        away = true;
    }
    else
        gibgob::perc::render(l, r, AUDIO_BLOCK_SAMPLES);
    s_duckPrev = duckNow;
    uint32_t t1 = audioprof::now();
    audioprof::addSub(audioprof::kSubPerc, t1 - t0);
    engine.process(l, r, AUDIO_BLOCK_SAMPLES, gibgob::perform::currentClock());
    t0 = audioprof::now();
    audioprof::addSub(audioprof::kSubChimp, t0 - t1);
    // then the master effects (colour, glue: its detector hears the mix without the duck) and the
    // duck for the next block
    gibgob::master::audioBlock(l, r, AUDIO_BLOCK_SAMPLES, away ? awayL : nullptr, away ? awayR : nullptr);
    audioprof::addSub(audioprof::kSubMaster, audioprof::now() - t0);
    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
    {
        float a = l[i] * 32768.0f, b = r[i] * 32768.0f;
        a = a > 32767.0f ? 32767.0f : (a < -32768.0f ? -32768.0f : a);
        b = b > 32767.0f ? 32767.0f : (b < -32768.0f ? -32768.0f : b);
        left->data[i] = (int16_t)a;
        right->data[i] = (int16_t)b;
    }
    transmit(left, 0);
    transmit(right, 1);
    release(left);
    release(right);
}
