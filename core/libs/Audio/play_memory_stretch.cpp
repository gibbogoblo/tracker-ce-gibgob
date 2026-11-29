// GibGob OS: the Stretch play mode (stretch_core.h): the tempo sets how fast the sample goes by,
// the note its pitch. The stretch length (in steps) is the instrument's wavetableCurrentWindow
// (a Stretch sample is no wavetable); the grain length its granular grain length (ms).
#include "Audio.h"
#include "play_memory.h"
#include "stretch_core.h"
#include <cr_section_macros.h>

namespace
{
// one core per voice and channel (and one for the previews, which have no voice); in the on-chip
// RAM (the fast memory is full)
constexpr int kCores = 8 * 2 + 1;
__BSS(SRAM_OC) StretchCore s_cores[kCores];

inline StretchCore& coreOf(int voiceIndex, int channel)
{
    if (voiceIndex < 0 || voiceIndex >= 8)
        return s_cores[kCores - 1];
    return s_cores[voiceIndex * 2 + (channel & 1)];
}

// timeline frames per output sample: the whole of [first, last) in `steps` steps at the tempo
inline float stretchSpeed(uint32_t frames, uint32_t steps)
{
    const float bpm = mtProject.values.globalTempo > 20.0f ? mtProject.values.globalTempo : 120.0f;
    const float framesPerStep = 44100.0f * 15.0f / bpm;
    const float total = (float)(steps < 1 ? 1 : steps) * framesPerStep;
    return (float)frames / total;
}
} // namespace

AUDIO_CORE_FLASH void AudioPlayMemory::playStretch(uint8_t instrIdx, int8_t note)
{
    AudioNoInterrupts();
    if (instrIdx > kSampleInstrumentsCount - 1)
        instrIdx = kSampleInstrumentsCount - 1;
    if (note > MAX_NOTE)
        note = MAX_NOTE;
    lastInstrIdxInPlay = currentInstrIdxInPlay;
    currentInstrIdxInPlay = instrIdx;
    currentInstrIdx = instrIdx;

    refreshStartParameters();
    constrainCurrentTune(note);
    setStartPitch(note);
    applyFinetuneOnPitch(note);
    calculateGlidePitch(note);
    lastNote = note;

    const strInstrument& in = mtProject.instrument[currentInstrIdx];
    const uint16_t startPoint = pointsForceFlag ? forcedStartPoint : in.startPoint;
    const uint16_t endPoint = pointsForceFlag ? forcedEndPoint : in.endPoint;
    if (startPoint >= endPoint || currentStartAddress == nullptr || currentSampleLength < 2)
    {
        AudioInterrupts();
        return;
    }
    pointsInSamples.start = (uint32_t)((float)startPoint * ((float)currentSampleLength / MAX_16BIT));
    pointsInSamples.end = (uint32_t)((float)endPoint * ((float)currentSampleLength / MAX_16BIT));
    if (pointsInSamples.end > currentSampleLength)
        pointsInSamples.end = currentSampleLength;
    pointsInSamples.loop1 = pointsInSamples.loop2 = 0;

    uint16_t ms = in.granular.grainLength;
    ms = ms < 10 ? 10 : (ms > 200 ? 200 : ms);
    // the grain starts are matched on the left channel, so a stereo sample's two channels jump alike
    const int16_t* guide = (const int16_t*)mtProject.sampleMemory[currentInstrIdx].address[0];
    coreOf(voiceIndex, channel).start((const int16_t*)currentStartAddress, pointsInSamples.start, pointsInSamples.end,
                                      (uint32_t)ms * 44100u / 1000u, guide);
    playing = 1;
    AudioInterrupts();
}

AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateStretch()
{
    audio_block_t* block = allocate();
    if (!block)
        return nullptr;
    if (!playing)
    {
        release(block);
        return nullptr;
    }
    StretchCore& core = coreOf(voiceIndex, channel);
    // a glide: the pitch moves as in the other modes
    if (constrainsInSamples.pitchSmoothing && pitchSmoothingControlCounter <= constrainsInSamples.pitchSmoothing)
    {
        const uint32_t left = constrainsInSamples.pitchSmoothing - pitchSmoothingControlCounter;
        const uint32_t n = left < AUDIO_BLOCK_SAMPLES ? left : AUDIO_BLOCK_SAMPLES;
        pitchControl += pitchSmoothingControl * (float)n;
        pitchSmoothingControlCounter += n;
    }
    uint32_t steps = mtProject.instrument[currentInstrIdx].wavetableCurrentWindow;
    steps = steps >= 1 && steps <= 512 ? steps : 16;
    const float speed = stretchSpeed(pointsInSamples.end - pointsInSamples.start, steps);
    if (!core.render(block->data, AUDIO_BLOCK_SAMPLES, speed, pitchControl))
        playing = 0;
    return block;
}
