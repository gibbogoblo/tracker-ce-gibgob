// HOWLER - GibGob OS synth plugin (.psyn): the acid bass. A port of Open303 (Robin Schmidt, MIT)
// with Devil Fish / DB-01 style extras, a drive and the GibGob LFO; the DSP core is in
// howler/howler_dsp.h (also used by the tests and the previews). One voice, as on the 303: a
// slide (the host's "glide in from this note") glides on without a new envelope, a loud note
// (velocity 111+, GibGob's accents) is an accent. The GibGob section is named "Acid": the acid
// house look in the GibGob editor.
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "howler/howler_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class HowlParamId : int
{
    // oscillator
    kWave = 0,
    kSub,
    kTune,
    kFine,
    kSlide,
    // filter
    kFilterType,
    kCutoff,
    kReso,
    kEnvMod,
    kDecay,
    kKeyTrack,
    kBody,
    // accent
    kAccent,
    kAccentDecay,
    kSweep,
    // amp
    kAttack,
    kAmpDecay,
    kRelease,
    kVolume,
    kPan,
    // drive
    kDriveType,
    kDrive,
    kTone,
    kDriveMix,
    // LFO
    kLfoShape,
    kLfoRate,
    kLfoSync,
    kLfoTrig,
    kLfoDest,
    kLfoAmount,
    // delay / reverb
    kDelayType,
    kDelayTime,
    kDelayFeedback,
    kDelayMix,
    kReverbType,
    kReverbDecay,
    kReverbTone,
    kReverbMix,
};

namespace
{

constexpr const char* kFilterNames[howl::kFilterTypeCount] = { "303", "Ladder 24", "Ladder 12", "Band" };
constexpr const char* kDriveNames[howl::kDriveTypeCount] = { "Overdrive", "Distortion", "Fuzz" };
constexpr const char* kDelayTypeNames[morph::kDelayTypeCount] = { "Off", "Digital", "Tape", "Ping-pong" };
constexpr const char* kDelayTimeNames[morph::kDelayTimeCount] = {
    "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2",
};
constexpr const char* kReverbTypeNames[morph::kReverbTypeCount] = { "Off", "Plate", "Dark", "Shimmer" };
constexpr const char* kLfoShapeNames[morph::kLfoShapeCount] = {
    "Sine", "Triangle", "Saw up", "Saw down", "Square", "S&H", "Smooth rnd",
};
constexpr const char* kLfoSyncNames[morph::kLfoSyncCount] = {
    "Free", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/4D",
};
constexpr const char* kLfoTrigNames[3] = { "Free", "Retrig", "Hold" };
constexpr const char* kLfoDestNames[howl::kLfoDestCount] = {
    "Off", "Cutoff", "Resonance", "Env mod", "Pitch", "Wave", "Drive", "Volume",
};

inline int toIndex(float v, int count)
{
    return std::clamp<int>(static_cast<int>(std::lround(v)), 0, count - 1);
}

template<size_t N>
auto enumFormatter(const char* const (&names)[N])
{
    const char* const* table = names;
    return [table](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return std::string(table[toIndex(value, static_cast<int>(N))]); };
}

auto panFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const int pct = static_cast<int>(std::lround(value * 100.0f));
        if (pct == 0)
            return std::string("Centre");
        return pct < 0 ? fmt::format("L {:d}", -pct) : fmt::format("R {:d}", pct);
    };
}

auto bipolarPercent()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return fmt::format("{:+d} %", static_cast<int>(std::lround(value * 100.0f))); };
}

// the wave: Saw, Square, or the blend between
auto waveFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const int pct = static_cast<int>(std::lround(value * 100.0f));
        if (pct <= 0)
            return std::string("Saw");
        if (pct >= 100)
            return std::string("Square");
        return fmt::format("Saw {:d} %", 100 - pct);
    };
}

// the amp decay: its top is Hold (the note stays until it is let go)
auto ampDecayFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        if (value >= howl::Params::kAmpDecayHold - 0.01f)
            return std::string("Hold");
        if (value < 1.0f)
            return fmt::format("{:d} ms", static_cast<int>(std::lround(value * 1000.0f)));
        return fmt::format("{:.2f} s", value);
    };
}

auto msFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return fmt::format("{:d} ms", static_cast<int>(std::lround(value * 1000.0f))); };
}

} // namespace

class HowlerVoice : public sdk::CustomSynthVoice<HowlerVoice, HowlParamId>
{
  public:
    // the host creates the voices with their number; voice 0 runs the delay / reverb
    explicit HowlerVoice(int index) : voiceIndex(index) { dsp.init(); }

    ~HowlerVoice()
    {
        delete[] reverbMemory;
        delete[] delayMemory;
    }

    // the effects' memory (reverb 150 KB, delay 256 KB): taken here, outside the audio, when the
    // patch loads or an effect is switched on
    void effectsChanged()
    {
        if (voiceIndex != 0)
            return;
        if (params.wantsSpaceFx() && fxMissing())
            takeFxMemory();
    }

    bool isActive() final { return gate || dsp.active(); }

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/, note_t note, float velocity, bool isLegatoStep) final
    {
        // a slide: the host set where it comes from; HOWLER glides itself (the 303's way), so the
        // SDK's own straight slide is cleared
        const bool slide = slideSemitones != 0.0f || isLegatoStep;
        slideSemitones = 0.0f;
        dsp.noteOn(params, static_cast<float>(note), velocity, slide);
        gate = true;
    }

    void onNoteOff(const InstrumentVoiceContext& /*ctx*/, note_t /*note*/) final
    {
        dsp.noteOff();
        gate = false;
    }

    void renderVoiceAudio(const InstrumentVoiceContext& ctx, AudioBufferStereoRef outputBuffer) final
    {
        auto left = outputBuffer[0];
        auto right = outputBuffer[1];
        const int n = static_cast<int>(std::min(left.size(), right.size()));
        std::fill(left.begin(), left.begin() + n, 0.0f);
        std::fill(right.begin(), right.begin() + n, 0.0f);
        dsp.render(params, bendForBlock(n), ctx.tempo, left.data(), right.data(), n);
        for (int i = 0; i < n && i < static_cast<int>(lastGraphSamples.size()); ++i)
            lastGraphSamples[i] = 0.5f * (left[i] + right[i]);
    }

    void renderVoiceAudio(const InstrumentVoiceContext& ctx,
                          [[maybe_unused]] std::optional<AudioBufferStereoRef> inputBuffer,
                          AudioBufferStereoRef outputBuffer,
                          std::span<AudioBufferRef> /*auxOutBuffer*/)
    {
        renderVoiceAudio(ctx, outputBuffer);
    }

    // the delay / reverb, once on the instrument's mix (the host calls this on the first voice)
    void renderPostProcessAudio(const InstrumentVoiceContext& ctx, AudioBufferStereoRef outputBuffer) final
    {
        auto left = outputBuffer[0];
        auto right = outputBuffer[1];
        const int n = static_cast<int>(std::min(left.size(), right.size()));
        params.fillFx(fxParams);
        if (!params.wantsSpaceFx())
        {
            if (fx.ready())
                fx.process(fxParams, ctx.tempo, fxMod, nullptr, nullptr, 0); // clears the tails
            return;
        }
        if (fxMissing())
            takeFxMemory();
        if (fxAllocFailed)
            return; // no memory for the effects: dry
        fx.process(fxParams, ctx.tempo, fxMod, left.data(), right.data(), n);
    }

    bool hasPostProcess() const final { return true; }

    void renderGraph(std::span<float> points) override
    {
        for (size_t i = 0; i < points.size(); ++i)
        {
            const size_t src = (i * lastGraphSamples.size()) / std::max<size_t>(1, points.size());
            points[i] = std::clamp(lastGraphSamples[src] * 2.0f, -1.0f, 1.0f);
        }
    }

    static void createMetadata(const Patch& patch, Patch::Metadata& metadata);

    howl::Params params;

  private:
    // each effect takes its own memory, only once it is switched on (the synths share one pool)
    void takeFxMemory()
    {
        if (params.reverbType != morph::kReverbOff && !fx.reverbReady() && !reverbAllocFailed)
        {
            reverbMemory = new (std::nothrow) uint8_t[morph::Fx::kReverbBytes];
            if (reverbMemory == nullptr)
                reverbAllocFailed = true;
            else
                fx.attachReverb(reverbMemory);
        }
        if (params.delayType != morph::kDelayOff && !fx.delayReady() && !delayAllocFailed)
        {
            delayMemory = new (std::nothrow) uint8_t[morph::Fx::kDelayBytes];
            if (delayMemory == nullptr)
                delayAllocFailed = true;
            else
                fx.attachDelay(delayMemory);
        }
        fxAllocFailed = !fx.ready();
    }
    bool fxMissing() const
    {
        return (params.reverbType != morph::kReverbOff && !fx.reverbReady() && !reverbAllocFailed) ||
               (params.delayType != morph::kDelayOff && !fx.delayReady() && !delayAllocFailed);
    }

    int voiceIndex = 0;
    howl::Voice dsp;
    morph::Fx fx;
    morph::Params fxParams;
    float fxMod[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    uint8_t* reverbMemory = nullptr;
    uint8_t* delayMemory = nullptr;
    bool reverbAllocFailed = false;
    bool delayAllocFailed = false;
    bool fxAllocFailed = false;
    bool gate = false;
    std::array<float, kAudioBufferSize> lastGraphSamples{};
};

// ---------------------------------------------------------------- parameters

#define HP(id) (*HowlParamId::id)
#define ADD_FLOAT(id, field, ...)                                                                  \
    helper.addParam(HP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.field = *x; })
#define ADD_ENUM(id, field, names, def, name, after)                                               \
    helper.addParam(HP(id),                                                                        \
                    Param{ .displayName = name,                                                    \
                           .defaultValue = static_cast<Patch::paramvalue_short_t>(def),            \
                           .minValue = 0,                                                          \
                           .maxValue = static_cast<Patch::paramvalue_short_t>(                     \
                             sizeof(names) / sizeof(names[0]) - 1),                                \
                           .isEnum = true,                                                         \
                           .valueFormatter = enumFormatter(names) },                               \
                    [](auto& v, Patch::optional_paramvalue_t x)                                    \
                    {                                                                              \
                        v.params.field = static_cast<uint8_t>(                                     \
                          toIndex(*x, static_cast<int>(sizeof(names) / sizeof(names[0]))));        \
                        after;                                                                     \
                    })

void HowlerVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<HowlParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<HowlParamId>::value + 1);
    ParamHelper<HowlerVoice> helper(metadata, paramHandlers);
    const howl::Params d; // the defaults

    // ---- oscillator
    ADD_FLOAT(kWave, wave, .displayName = "Wave", .defaultValue = d.wave, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0, .valueFormatter = waveFormatter());
    ADD_FLOAT(kSub, sub, .displayName = "Sub osc", .defaultValue = d.sub, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = createPercentFormatter());
    helper.addParam(HP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());
    ADD_FLOAT(kSlide, slide, .displayName = "Slide", .defaultValue = d.slide, .minValue = 0.01f, .maxValue = 0.4f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = msFormatter());

    // ---- filter (the 303's knobs)
    ADD_ENUM(kFilterType, filterType, kFilterNames, d.filterType, "Filter", (void)0);
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 200.0f,
              .maxValue = 5000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kEnvMod, envMod, .displayName = "Env mod", .defaultValue = d.envMod, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDecay, decay, .displayName = "Decay", .defaultValue = d.decay, .minValue = 0.03f, .maxValue = 3.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kOscParam0 + 4,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kKeyTrack, keyTrack, .displayName = "Key track", .defaultValue = d.keyTrack, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBody, body, .displayName = "Body", .defaultValue = d.body, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());

    // ---- accent
    ADD_FLOAT(kAccent, accent, .displayName = "Accent", .defaultValue = d.accent, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 5, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kAccentDecay, accentDecay, .displayName = "Acc decay", .defaultValue = d.accentDecay,
              .minValue = 0.03f, .maxValue = 3.0f, .editCurve = Curve::kExponential,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kSweep, sweep, .displayName = "Acc sweep", .defaultValue = d.sweep, .minValue = 0.002f,
              .maxValue = 0.25f, .editCurve = Curve::kExponential, .valueFormatter = msFormatter());

    // ---- amp
    ADD_FLOAT(kAttack, attack, .displayName = "Attack", .defaultValue = d.attack, .minValue = 0, .maxValue = 0.3f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvAttack, .valueFormatter = msFormatter());
    ADD_FLOAT(kAmpDecay, ampDecay, .displayName = "Amp decay", .defaultValue = d.ampDecay, .minValue = 0.05f,
              .maxValue = howl::Params::kAmpDecayHold, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kAmpEnvDecay, .valueFormatter = ampDecayFormatter());
    ADD_FLOAT(kRelease, release, .displayName = "Release", .defaultValue = d.release, .minValue = 0.001f,
              .maxValue = 2.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvRelease,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kVolume, volume, .displayName = "Volume", .defaultValue = d.volume, .minValue = 0, .maxValue = 1.5f,
              .macroOperation = Patch::Metadata::Param::MacroOperation::kMult,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPan, pan, .displayName = "Pan", .defaultValue = 0.0f, .minValue = -1, .maxValue = 1,
              .valueFormatter = panFormatter());

    // ---- drive
    ADD_ENUM(kDriveType, driveType, kDriveNames, d.driveType, "Drive type", (void)0);
    ADD_FLOAT(kDrive, drive, .displayName = "Drive", .defaultValue = d.drive, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 6, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kTone, tone, .displayName = "Tone", .defaultValue = d.tone, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDriveMix, driveMix, .displayName = "Drive mix", .defaultValue = d.driveMix, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());

    // ---- LFO (one destination)
    ADD_ENUM(kLfoShape, lfo.shape, kLfoShapeNames, d.lfo.shape, "LFO shape", (void)0);
    ADD_FLOAT(kLfoRate, lfo.rateHz, .displayName = "LFO rate", .defaultValue = d.lfo.rateHz, .minValue = 0.02f,
              .maxValue = 40.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kLfo1Frequency,
              .valueFormatter = createFrequencyFormatter());
    ADD_ENUM(kLfoSync, lfo.sync, kLfoSyncNames, 0, "LFO sync", (void)0);
    ADD_ENUM(kLfoTrig, lfo.trig, kLfoTrigNames, 0, "LFO trig", (void)0);
    ADD_ENUM(kLfoDest, lfoDest, kLfoDestNames, howl::kLfoOff, "LFO dest", (void)0);
    ADD_FLOAT(kLfoAmount, lfoAmount, .displayName = "LFO amount", .defaultValue = d.lfoAmount, .minValue = -1,
              .maxValue = 1, .valueFormatter = bipolarPercent());

    // ---- delay / reverb
    ADD_ENUM(kDelayType, delayType, kDelayTypeNames, d.delayType, "Delay", v.effectsChanged());
    ADD_ENUM(kDelayTime, delayTime, kDelayTimeNames, d.delayTime, "Delay time", (void)0);
    ADD_FLOAT(kDelayFeedback, delayFeedback, .displayName = "Delay fdbk", .defaultValue = d.delayFeedback,
              .minValue = 0, .maxValue = 0.95f, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDelayMix, delayMix, .displayName = "Delay mix", .defaultValue = d.delayMix, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kDelaySend, .valueFormatter = createPercentFormatter());
    ADD_ENUM(kReverbType, reverbType, kReverbTypeNames, d.reverbType, "Reverb", v.effectsChanged());
    ADD_FLOAT(kReverbDecay, reverbDecay, .displayName = "Rev decay", .defaultValue = d.reverbDecay, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kReverbTone, reverbTone, .displayName = "Rev tone", .defaultValue = d.reverbTone, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kReverbMix, reverbMix, .displayName = "Rev mix", .defaultValue = d.reverbMix, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kReverbSend, .valueFormatter = createPercentFormatter());

    // ---- layouts: layout33 drives the GibGob OS editor, the flat one the stock editor
    using E = EditorElement;
    auto el = [](HowlParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };
    using P = HowlParamId;

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page: the 303's knobs and the drive; its name picks the acid look
          { .name = "Acid", .shortName = "GibGob",
            .elements = { el(P::kCutoff), el(P::kReso), el(P::kEnvMod), el(P::kDecay), el(P::kAccent),
                          el(P::kWave), el(P::kSlide), el(P::kDrive), el(P::kTune), el(P::kSub),
                          el(P::kFilterType), el(P::kVolume) } },
          { .name = "Oscillator", .shortName = "Osc",
            .subsections = {
              { .name = "Oscillator", .elements = { el(P::kWave), el(P::kSub), el(P::kTune), el(P::kFine) } },
              { .name = "Slide", .elements = { el(P::kSlide) } },
            } },
          { .name = "Filter", .shortName = "Filter",
            .subsections = {
              { .elements = { el(P::kFilterType), el(P::kCutoff), el(P::kReso), el(P::kKeyTrack), el(P::kBody) } },
            } },
          { .name = "Amp", .shortName = "Amp",
            .subsections = {
              { .name = "Amp", .elements = { el(P::kAttack), el(P::kAmpDecay), el(P::kRelease), el(P::kVolume),
                                             el(P::kPan) } },
            } },
          { .name = "LFO", .shortName = "LFO",
            .subsections = {
              { .name = "LFO", .elements = { el(P::kLfoShape), el(P::kLfoRate), el(P::kLfoSync), el(P::kLfoTrig),
                                             el(P::kLfoDest), el(P::kLfoAmount) } },
            } },
          { .name = "Envelope", .shortName = "Env",
            .subsections = {
              { .name = "Filter env", .elements = { el(P::kEnvMod), el(P::kDecay) } },
              { .name = "Accent", .elements = { el(P::kAccent), el(P::kAccentDecay), el(P::kSweep) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Drive", .elements = { el(P::kDriveType), el(P::kDrive), el(P::kTone), el(P::kDriveMix) } },
              { .name = "Delay", .elements = { el(P::kDelayType), el(P::kDelayTime), el(P::kDelayFeedback),
                                               el(P::kDelayMix) } },
              { .name = "Reverb", .elements = { el(P::kReverbType), el(P::kReverbDecay), el(P::kReverbTone),
                                                el(P::kReverbMix) } },
            } },
        },
    };

    // flat layout: one section per page, same order
    Patch::Metadata::EditorLayout flat;
    for (const auto& section : metadata.layout33.sections)
    {
        if (section.shortName == "GibGob")
            continue; // the GibGob editor's Main page repeats parameters from the others
        EditorSection s{ .name = section.name, .shortName = section.shortName };
        for (const auto& sub : section.subsections)
            for (const auto& e : sub.elements)
                s.elements.push_back(e);
        flat.sections.push_back(s);
    }
    metadata.layoutFlat = flat;
    metadata.layout23 = flat;

    metadata.initDefaultMacros = [](auto& macros)
    {
        macros[0] = Patch::Metadata::Macro{ .displayName = "Cutoff", .modifiers = { { HP(kCutoff), 1.0f } },
                                            .bipolar = true };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Resonance", .modifiers = { { HP(kReso), 1.0f } },
                                            .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Env mod", .modifiers = { { HP(kEnvMod), 1.0f } },
                                            .bipolar = true };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Decay", .modifiers = { { HP(kDecay), 1.0f } },
                                            .bipolar = true };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Accent", .modifiers = { { HP(kAccent), 1.0f } },
                                            .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Drive", .modifiers = { { HP(kDrive), 1.0f } },
                                            .bipolar = false };
    };

    metadata.instrumentTypeId = 65;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::HowlerVoice)
