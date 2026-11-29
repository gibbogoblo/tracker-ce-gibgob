// GibGob OS: changing what a track is (TrackKind.h).
#include "gibgob/TrackKind.h"

#include "VoiceStreamManager.h"
#include "fileManager.h"
#include "gibgob/perc/PercDevice.h"
#include "mtSliceManager.h"
#include "mtStructs.h"

#include <math.h>

namespace gibgob
{

namespace
{
bool sampleLoaded(uint8_t instrument)
{
    return isSampleInstrument(instrument) && mtProject.instrument[instrument].isActive == 1;
}

bool specialMode(uint8_t mode)
{
    return mode == playModeSlice || mode == playModeBeatSlice || mode == playModeStretch;
}
} // namespace

bool kindPossible(const Sequencer::strPattern* p, int track, TrackKind kind)
{
    if (p == nullptr || track < 0 || track >= kTracks)
        return false;
    if (kind == TrackKind::Slice || kind == TrackKind::Stretch)
        return sampleLoaded(getSound(p, track));
    return kind < TrackKind::Count;
}

TrackKind nextKind(const Sequencer::strPattern* p, int track, int dir)
{
    const int n = (int)TrackKind::Count;
    int k = (int)trackKind(p, track);
    for (int i = 0; i < n; i++)
    {
        k = ((k + (dir > 0 ? 1 : -1)) % n + n) % n;
        if (kindPossible(p, track, (TrackKind)k))
            return (TrackKind)k;
    }
    return trackKind(p, track);
}

bool setSamplePlayMode(uint8_t instrument, uint8_t playMode)
{
    if (!sampleLoaded(instrument) || playMode >= playModeCount)
        return false;
    strInstrument& in = mtProject.instrument[instrument];
    const uint8_t prev = in.playMode;
    if (prev == playMode)
        return true;
    stopAll();
    in.playMode = playMode;
    if (instrument < kSampleInstrumentsCount && mtProject.sampleMemory[instrument].isStreamed)
    {
        if (!isPlayModeStreamable(playMode))
        {
            if (!newFileManager.promoteStreamedInstrumentToRam(instrument))
            {
                in.playMode = prev; // too big for the memory
                return false;
            }
        }
        else
            voiceStreamManager.refreshInstrumentSliceCache(instrument);
    }
    if (playMode != playModeWavetable)
        in.sample.type = 0;
    if (playMode == playModeBeatSlice && in.sliceNumber == 0)
        sliceManager.autoSlice(&in); // the slices are found in the background
    if (playMode == playModeStretch && stretchSteps(instrument) == 0)
        setStretchSteps(instrument, guessStretchSteps(instrument));
    newFileManager.setInstrumentStructChanged(instrument);
    return true;
}

// (the stretch length lives in the wavetable's window field: a Stretch sample is no wavetable)
int stretchSteps(uint8_t instrument)
{
    if (!isSampleInstrument(instrument))
        return 0;
    const uint32_t v = mtProject.instrument[instrument].wavetableCurrentWindow;
    return v >= 1 && v <= 512 ? (int)v : 0;
}

void setStretchSteps(uint8_t instrument, int steps)
{
    if (!isSampleInstrument(instrument))
        return;
    steps = steps < 1 ? 1 : (steps > 512 ? 512 : steps);
    mtProject.instrument[instrument].wavetableCurrentWindow = (uint32_t)steps;
    newFileManager.setInstrumentStructChanged(instrument);
}

int guessStretchSteps(uint8_t instrument)
{
    if (!sampleLoaded(instrument))
        return 16;
    const strInstrument& in = mtProject.instrument[instrument];
    const float seconds = (float)in.sample.length / 44100.0f;
    const float bpm = mtProject.values.globalTempo > 20.0f ? mtProject.values.globalTempo : 120.0f;
    const float steps = seconds * bpm / 60.0f * 4.0f;
    int best = 1;
    for (int s = 1; s <= 512; s *= 2)
        if (fabsf(log2f((float)s) - log2f(steps > 0.5f ? steps : 0.5f)) <
            fabsf(log2f((float)best) - log2f(steps > 0.5f ? steps : 0.5f)))
            best = s;
    return best;
}

bool setTrackKind(Sequencer::strPattern* p, int track, TrackKind kind)
{
    if (!kindPossible(p, track, kind))
        return false;
    const uint8_t snd = getSound(p, track);
    const bool sample = sampleLoaded(snd);
    switch (kind)
    {
        case TrackKind::Drum:
        case TrackKind::Melodic:
            // a Slice or Stretch sample plays as a plain sample again
            if (sample && specialMode(mtProject.instrument[snd].playMode) &&
                !setSamplePlayMode(snd, playModeSingleShot))
                return false;
            stopTrack(track);
            setTrackType(p, track, kind == TrackKind::Drum ? TrackType::Drum : TrackType::Melodic);
            return true;
        case TrackKind::Bongo:
            stopTrack(track);
            setTrackType(p, track, TrackType::Bongo);
            perc::becameBongo(track);
            return true;
        case TrackKind::Slice:
            if (!setSamplePlayMode(snd, playModeBeatSlice))
                return false;
            stopTrack(track);
            setTrackType(p, track, TrackType::Drum);
            return true;
        case TrackKind::Stretch:
            if (!setSamplePlayMode(snd, playModeStretch))
                return false;
            stopTrack(track);
            setTrackType(p, track, TrackType::Melodic);
            return true;
        default: return false;
    }
}

} // namespace gibgob
