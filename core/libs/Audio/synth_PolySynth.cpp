#ifdef FEATURE_SYNTH

#include "synth_PolySynth.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "PolySynth/Instrument.h"
#include "PolySynth/Synth.h"
#include "Synth.h"
#include "Platform.h"
#include "Tracker.h"
#include "config.h"
#include "synth_part_clip.h"
#include "AudioProfile.h"
#include <cr_section_macros.h>
#include <span>
//#include "Audio.h"
//#include "dspinst.h'
//#include "util_math.h"
//#include <cr_section_macros.h>

// GibGob OS: what each synth part puts out (the editor's diagnosis line
// reads and clears these) and how often the synths were muted for running late
volatile float g_gibgobPartPeak[kSynthParts] = {};
volatile uint32_t g_gibgobSynthOverloads = 0;
volatile uint32_t g_gibgobSynthLateUs = 0; // the longest synth update, microseconds
volatile float g_gibgobPartPost[kSynthParts] = {};   // after the part's volume
volatile float g_gibgobPartGainDb[kSynthParts] = {}; // the volume used

// what each part took to render lately, in cycles (the overload guard)
__BSS(SRAM_OC) static uint32_t s_partCycles[kSynthParts];
// A one-off attack can be much more expensive than the sustain. Remember two
// actual renders, separately from the estimate that decays during a skip.
__BSS(SRAM_OC) static uint32_t s_previousCost[kSynthParts];

AUDIO_CORE_RAM void PolySynth::update(void)
{
    if (isBlocked)
    {
        return;
    }

    // GibGob OS overload guard. The audio has one block (2.9 ms) to make a block of sound; if
    // it takes longer, the sound breaks up, and when it keeps taking longer nothing else gets to
    // run (the screen freezes). So a synth part is only started when it still fits: the time
    // since the block began plus what the part took lately must leave room for what comes after
    // the synths (the mixers, the effects, the master). A part that doesn't fit is left out of
    // this one block only (it is quiet for 3 ms instead of everything breaking up).
    static constexpr uint32_t kDeadlinePercent = 74;
    const bool guard = !AudioStream::renderMode && audioprof::blockCycles() != 0;
    const uint32_t blockStart = audioprof::blockStartCycles();
    const uint32_t deadline = audioprof::blockCycles() / 100u * kDeadlinePercent;
    const uint32_t startCycles = guard ? audioprof::now() : 0;

    static_assert(std::is_same<polysynth::sample_t, float>::value);

    static std::array<polysynth::sample_t, polysynth::kAudioBufferSize> tempBufSendsCommonLeft;
    static std::array<polysynth::sample_t, polysynth::kAudioBufferSize> tempBufSendsCommonRight;

    static std::array<std::array<polysynth::sample_t, polysynth::kAudioBufferSize>, 2> tempBufSend;

    for (int partIdx = 0; partIdx < kSynthParts; partIdx++)
    {
        auto& part = trackerSynth->parts[partIdx];

        if (part.loading.load(std::memory_order_acquire) || part.instrument->getVoiceCount() == 0)
        {
            if (!AudioStream::renderMode)
            {
                lastDry[partIdx][0] = lastDry[partIdx][1] = 0;
                continue;
            }

            audio_block_t* blockZero = allocate();
            if (blockZero == NULL)
            {
                return;
            }
            std::fill(std::begin(blockZero->data), std::end(blockZero->data), 0);
            transmit(blockZero, partIdx);
            transmit(blockZero, kRightChannelOffset + partIdx);
            transmit(blockZero, kSend1Offset + partIdx);
            transmit(blockZero, kSend2Offset + partIdx);
            release(blockZero);
            continue;
        }

#ifdef AUDIO_NULL_IS_SILENCE
        if (!AudioStream::renderMode && trackerSynth->synth != nullptr &&
            trackerSynth->synth->prepareSilentInstrument(partIdx))
        {
            lastDry[partIdx][0] = lastDry[partIdx][1] = 0;
            continue;
        }
#endif

        uint32_t partStart = 0;
        if (guard)
        {
            partStart = audioprof::now();
            const uint32_t elapsed = partStart - blockStart;
            if (elapsed + s_partCycles[partIdx] > deadline)
            {
                // (what it took lately fades, so it is tried again soon)
                s_partCycles[partIdx] -= s_partCycles[partIdx] / 8u;
                g_gibgobSynthOverloads = g_gibgobSynthOverloads + 1;
                audioprof::countShed(partIdx);
                // On the first skipped block only, taper the last dry sample
                // instead of jumping to zero. Never spend the reserved FX budget.
                if (!resumeAfterShed[partIdx] && elapsed < deadline - deadline / 20u)
                {
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const int last = lastDry[partIdx][ch];
                        if (!last)
                            continue;
                        audio_block_t* tail = allocate();
                        if (!tail)
                            break;
                        constexpr int ramp = 32;
                        for (int i = 0; i < ramp; ++i)
                            tail->data[i] = static_cast<int16_t>(last * (ramp - 1 - i) / ramp);
                        std::fill(std::begin(tail->data) + ramp, std::end(tail->data), 0);
                        transmit(tail, partIdx + ch * kRightChannelOffset);
                        release(tail);
                    }
                }
                resumeAfterShed[partIdx] = true;
                continue;
            }
        }

        bool isStereo =
          part.patch != nullptr && part.patch->getMetadata().outputChannels ==
                                     polysynth::Patch::Metadata::OutputChannels::kStereo;

        bool hasSends = part.patch != nullptr && part.patch->getMetadata().rendersAuxSends;
        const bool reuseUnmodifiedMono = (!hasSends && !isStereo && gainDB[partIdx] == 0.0f);

        audio_block_t* blockPostFaderLeft = allocate();
        audio_block_t* blockPostFaderRight = isStereo ? allocate() : NULL;
        audio_block_t* blockSendsCommonOrSend1 = allocate();
        audio_block_t* blockSend2 = hasSends ? allocate() : NULL;

        if (blockPostFaderLeft == NULL || (isStereo && blockPostFaderRight == NULL) ||
            blockSendsCommonOrSend1 == NULL || (hasSends && blockSend2 == NULL))
        {
            if (blockPostFaderLeft != NULL)
            {
                release(blockPostFaderLeft);
            }

            if (blockPostFaderRight != NULL)
            {
                release(blockPostFaderRight);
            }

            if (blockSendsCommonOrSend1 != NULL)
            {
                release(blockSendsCommonOrSend1);
            }

            if (blockSend2 != NULL)
            {
                release(blockSend2);
            }

            return;
        }

        std::array<polysynth::AudioBufferRef, 2> tempSendsBufArray = { tempBufSend[0],
                                                                       tempBufSend[1] };

        trackerSynth->synth->renderAudioBuffer(
          { tempBufSendsCommonLeft, tempBufSendsCommonRight },
          std::span<polysynth::AudioBufferRef>(tempSendsBufArray),
          partIdx);

        if (guard)
        {
            // After a skipped block the downstream signal was silence. Bring the
            // signal back over 0.73 ms, including sends. Offline renders never ramp.
            if (resumeAfterShed[partIdx])
            {
                resumeAfterShed[partIdx] = false;
                constexpr int ramp = 32;
                static_assert(ramp <= polysynth::kAudioBufferSize);
                for (int i = 0; i < ramp; ++i)
                {
                    const float gain = i * (1.0f / ramp);
                    tempBufSendsCommonLeft[i] *= gain;
                    if (isStereo)
                        tempBufSendsCommonRight[i] *= gain;
                    if (hasSends)
                    {
                        tempBufSend[0][i] *= gain;
                        tempBufSend[1][i] *= gain;
                    }
                }
            }
            const uint32_t took = audioprof::now() - partStart;
            const uint32_t previous = s_previousCost[partIdx];
            const uint32_t recent = took > previous ? took : previous;
            const uint32_t estimate = s_partCycles[partIdx];
            // Retain the slow peak for normal jitter. After two measured
            // renders at least 20% below it, let a stale spike fall faster.
            const bool recovered = previous && recent < estimate - estimate / 5u;
            const uint32_t fading = estimate - estimate / (recovered ? 4u : 16u);
            s_partCycles[partIdx] = took > fading ? took : fading;
            s_previousCost[partIdx] = took;
        }
        {
            float peak = g_gibgobPartPeak[partIdx];
            for (const float v : tempBufSendsCommonLeft)
            {
                const float a = v < 0.0f ? -v : v;
                peak = a > peak ? a : peak;
            }
            g_gibgobPartPeak[partIdx] = peak;
            if (guard)
            {
                const uint32_t us = (audioprof::now() - startCycles) / (audioprof::blockCycles() / 2902u);
                if (us > g_gibgobSynthLateUs)
                    g_gibgobSynthLateUs = us;
            }
        }

        if (!hasSends)
        {
            static_assert(kSynthParts == 3);
            static part_clip::GainCache<kSynthParts> gainCache = {
                { __builtin_nanf(""), __builtin_nanf(""), __builtin_nanf("") },
                { 0.0f, 0.0f, 0.0f }
            };
            const float postGainAmp =
              reuseUnmodifiedMono
                ? 1.0f
                : gainCache.get(partIdx, gainDB[partIdx], polysynth::sdk::dbToAmplitude);

            if (isStereo)
            {
                const float peak = part_clip::stereoPart<polysynth::kAudioBufferSize>(
                  tempBufSendsCommonLeft.data(), tempBufSendsCommonRight.data(), postGainAmp,
                  blockSendsCommonOrSend1->data, blockPostFaderLeft->data, blockPostFaderRight->data);
                if (peak > g_gibgobPartPost[partIdx])
                    g_gibgobPartPost[partIdx] = peak;
                g_gibgobPartGainDb[partIdx] = gainDB[partIdx];
            }
            else
            {
                part_clip::monoPart<polysynth::kAudioBufferSize>(
                  tempBufSendsCommonLeft.data(), postGainAmp, reuseUnmodifiedMono,
                  blockSendsCommonOrSend1->data, blockPostFaderLeft->data);
            }

            transmit(blockSendsCommonOrSend1, kSend1Offset + partIdx);
            transmit(blockSendsCommonOrSend1, kSend2Offset + partIdx);
            release(blockSendsCommonOrSend1);
        }
        else
        {
            // Dedicated sends have separate buffers. Clip the dry channels in place.

            {
                auto* srcSend1 = tempBufSend[0].begin();
                auto* srcSend2 = tempBufSend[1].begin();

                auto* destSend1 = blockSendsCommonOrSend1->data;
                auto* destSend2 = blockSend2->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(destSend1++) = static_cast<int16_t>(*(srcSend1++) * INT16_MAX);
                    *(destSend2++) = static_cast<int16_t>(*(srcSend2++) * INT16_MAX);
                }
            }

            transmit(blockSendsCommonOrSend1, kSend1Offset + partIdx);
            transmit(blockSend2, kSend2Offset + partIdx);
            release(blockSendsCommonOrSend1);
            if (blockSend2 != NULL)
            {
                release(blockSend2);
            }

            polysynth::AudioBufferRef tempBufRef = tempBufSendsCommonLeft;
            polysynth::sdk::saturateSoftClip(tempBufRef, gainDB[partIdx]);
            {
                float post = g_gibgobPartPost[partIdx];
                for (const float v : tempBufSendsCommonLeft)
                {
                    const float a = v < 0.0f ? -v : v;
                    post = a > post ? a : post;
                }
                g_gibgobPartPost[partIdx] = post;
                g_gibgobPartGainDb[partIdx] = gainDB[partIdx];
            }

            if (isStereo)
            {
                tempBufRef = tempBufSendsCommonRight;
                polysynth::sdk::saturateSoftClip(tempBufRef, gainDB[partIdx]);
            }

            if (isStereo)
            {
                auto* srcL = tempBufSendsCommonLeft.begin();
                auto* srcR = tempBufSendsCommonRight.begin();

                auto* destL = blockPostFaderLeft->data;
                auto* destR = blockPostFaderRight->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(destL++) = static_cast<int16_t>(*(srcL++) * INT16_MAX);
                    *(destR++) = static_cast<int16_t>(*(srcR++) * INT16_MAX);
                }
            }
            else
            {
                auto* src = tempBufSendsCommonLeft.begin();
                auto* dest = blockPostFaderLeft->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(dest++) = static_cast<int16_t>(*(src++) * INT16_MAX);
                }
            }
        }

        if (guard)
        {
            constexpr int end = polysynth::kAudioBufferSize - 1;
            lastDry[partIdx][0] = blockPostFaderLeft->data[end];
            lastDry[partIdx][1] = isStereo ? blockPostFaderRight->data[end] : lastDry[partIdx][0];
        }
        transmit(blockPostFaderLeft, partIdx);
        transmit(isStereo ? blockPostFaderRight : blockPostFaderLeft,
                 kRightChannelOffset + partIdx);
        release(blockPostFaderLeft);
        if (blockPostFaderRight != NULL)
        {
            release(blockPostFaderRight);
        }
    }
}

void PolySynth::init(Synth* trackerSynth)
{
    PolySynth::trackerSynth = trackerSynth;
    std::fill_n(s_partCycles, kSynthParts, 0u);
    std::fill_n(s_previousCost, kSynthParts, 0u);
    for (auto& pair : lastDry)
        pair[0] = pair[1] = 0;
    std::fill_n(resumeAfterShed, kSynthParts, false);
    isBlocked = false;
}

AUDIO_CORE_FLASH void PolySynth::setGain(int idx, float gainDB)
{
    assert(idx < kSynthParts);
    PolySynth::gainDB[idx] = gainDB;
}

#endif
