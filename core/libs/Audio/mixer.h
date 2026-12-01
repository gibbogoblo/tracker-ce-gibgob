/* Audio Library for Teensy 3.X
 * Copyright (c) 2014, Paul Stoffregen, paul@pjrc.com
 *
 * Development of this audio library was funded by PJRC.COM, LLC by sales of
 * Teensy and Audio Adaptor boards.  Please support PJRC's efforts to develop
 * open source software by purchasing Teensy or other PJRC products.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice, development funding notice, and this permission
 * notice shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#ifndef audio_mixer_h_
#define audio_mixer_h_

#include "AudioStream.h"
#include "dspApplyGain.h"
#include "util_math.h"

#ifdef AUDIO_NULL_IS_SILENCE
class AudioMixerBase : public AudioStream
{
  protected:
    AudioMixerBase(unsigned char inputs, audio_block_t** queue)
      : AudioStream(inputs, queue)
    {
    }
    void mix(int size, int32_t* multiplier, int32_t* previousMultiplier, SaturationType saturationType);

  public:
    virtual bool isInputSilenced(unsigned int channel) const
    {
        (void)channel;
        return false;
    }
};
#define AUDIO_MIXER_PARENT AudioMixerBase
#else
#define AUDIO_MIXER_PARENT AudioStream
#endif

template<int mixerSize>
class AudioMixer : public AUDIO_MIXER_PARENT
{
  public:
    static constexpr float kUnityGain = 65536.0f;
    static constexpr float kMinGain = -32767.0f;
    static constexpr float kMaxGain = 32767.0f;

    AudioMixer(void)
      : AUDIO_MIXER_PARENT(mixerSize, inputQueueArray)
    {
        for (int i = 0; i < mixerSize; i++)
        {
            multiplier[i] = (int32_t)kUnityGain;
            previousMultiplier[i] = (int32_t)kUnityGain;
        }

        setSaturationType(SaturationType::kHardClip);
    }
    virtual void update(void);
    void gain(unsigned int channel, float gain)
    {
        if (channel >= mixerSize)
        {
            return;
        }

        gain = clamp<float>(gain, kMinGain, kMaxGain);

        previousMultiplier[channel] = multiplier[channel];
        multiplier[channel] = gain * kUnityGain;
    }

    void setSaturationType(SaturationType type) { saturationType = type; }

#ifdef AUDIO_NULL_IS_SILENCE
    bool isInputSilenced(unsigned int channel) const override
    {
        return channel < mixerSize && multiplier[channel] == 0 && previousMultiplier[channel] == 0;
    }
#endif

  protected:
    SaturationType saturationType;
    int32_t multiplier[mixerSize];
    int32_t previousMultiplier[mixerSize];

  private:
    audio_block_t* inputQueueArray[mixerSize];
};

#ifdef AUDIO_NULL_IS_SILENCE
// GibGob OS: the tracks mixer with the kick duck. The inputs in the exempt mask (the kick
// track's) are summed apart from the rest; the output is kick + duck * rest, the duck ramped
// over the block. What the duck took away ((1 - duck) * rest) is kept for the master glue,
// whose detector adds it back: the glue then works as if the duck came after it (a gain is a
// gain), so it never pumps back up into the dips. Without a duck: the plain mixer.
extern volatile int32_t g_gibgobDuckQ16;   // 65536 = no duck
extern volatile uint32_t g_gibgobDuckExempt; // inputs left alone (the kick track's)
extern float g_gibgobDuckAway[2][AUDIO_BLOCK_SAMPLES]; // per output channel, -1..1 scale
extern volatile bool g_gibgobDuckAwayOn[2];

template<int mixerSize>
class AudioMixerDuck : public AudioMixer<mixerSize>
{
  public:
    void setDuckChannel(int c) { duckChannel = c & 1; }
    AUDIO_CORE_RAM virtual void update(void)
    {
        const int32_t duck = g_gibgobDuckQ16;
        const int32_t from = duckPrev;
        duckPrev = duck;
        if (duck >= 65536 && from >= 65536)
        {
            g_gibgobDuckAwayOn[duckChannel] = false;
            this->mix(mixerSize, this->multiplier, this->previousMultiplier, this->saturationType);
            return;
        }
        const uint32_t exempt = g_gibgobDuckExempt;
        int32_t kick[AUDIO_BLOCK_SAMPLES], rest[AUDIO_BLOCK_SAMPLES];
        bool anyKick = false, anyRest = false;
        for (int ch = 0; ch < mixerSize; ch++)
        {
            audio_block_t* block = this->receiveReadOnly(ch);
            if (block == nullptr)
            {
                this->previousMultiplier[ch] = this->multiplier[ch];
                continue;
            }
            if (this->multiplier[ch] == 0 && this->previousMultiplier[ch] == 0)
            {
                this->release(block);
                continue;
            }
            const bool isKick = ((exempt >> ch) & 1) != 0;
            int32_t* dst = isKick ? kick : rest;
            bool& any = isKick ? anyKick : anyRest;
            if (any)
                applyGainThenAdd(dst, block->data, this->multiplier[ch], this->previousMultiplier[ch]);
            else
                applyGainAndCopy(dst, block->data, this->multiplier[ch], this->previousMultiplier[ch]);
            any = true;
            this->release(block);
        }
        float* away = g_gibgobDuckAway[duckChannel];
        if (!anyKick && !anyRest)
        {
            g_gibgobDuckAwayOn[duckChannel] = false;
            return;
        }
        audio_block_t* out = this->allocate();
        if (out == nullptr)
        {
            g_gibgobDuckAwayOn[duckChannel] = false;
            return;
        }
        const int32_t step = (duck - from) / AUDIO_BLOCK_SAMPLES;
        int32_t d = from;
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++, d += step)
        {
            const int32_t r = anyRest ? rest[i] : 0;
            const int32_t kept = (int32_t)(((int64_t)r * d) >> 16);
            kick[i] = (anyKick ? kick[i] : 0) + kept;
            away[i] = (float)(r - kept) * (1.0f / 32768.0f);
        }
        ::saturate(out->data, kick, this->saturationType);
        g_gibgobDuckAwayOn[duckChannel] = anyRest;
        this->transmit(out);
        this->release(out);
    }

  private:
    int32_t duckPrev = 65536;
    int duckChannel = 0;
};
#endif

#endif
