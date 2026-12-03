// MONKEE P - GibGob OS synth plugin (.psyn): a warm, dreamy electric piano.
// Thin glue between the Polyend synth SDK and the DSP core in monkeep/monkeep_dsp.h
// (also used for the WAV previews and the tests).
// The GibGob section is named "Dream": the dreamy night look (a moon over lavender clouds).
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "monkeep/monkeep_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class MonkParamId : int
{
    // tines
    kTine = 0,
    kBar,
    kBeat,
    kHarmonics,
    kPing,
    kHardness,
    kFelt,
    kTune,
    kFine,
    // bloom
    kBloom,
    kBloomTime,
    kBloomOctave,
    // tone
    kBark,
    kWarmth,
    kBrightness,
    kVelBright,
    kKeyTrack,
    kDrift,
    // keys
    kDecay,
    kRelease,
    kVelToAmp,
    kVolume,
    kPan,
    kSpread,
    // LFO 1, LFO 2
    kLfo1Shape,
    kLfo1Rate,
    kLfo1Sync,
    kLfo1Trig,
    kLfo1Dest,
    kLfo1Amount,
    kLfo2Shape,
    kLfo2Rate,
    kLfo2Sync,
    kLfo2Trig,
    kLfo2Dest,
    kLfo2Amount,
    // tape / ensemble
    kTape,
    kTapeRate,
    kEnsemble,
    kEnsembleRate,
    kEnsembleDepth,
    kWidth,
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

constexpr const char* kLfoShapeNames[morph::kLfoShapeCount] = {
    "Sine", "Triangle", "Saw up", "Saw down", "Square", "S&H", "Smooth rnd",
};
constexpr const char* kSyncNames[morph::kLfoSyncCount] = {
    "Free", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/4D",
};
constexpr const char* kTrigNames[morph::kLfoTrigCount] = { "Free", "Retrig", "Hold" };
constexpr const char* kDestNames[monk::kDestCount] = {
    "Off", "Pitch", "Tremolo", "Pan", "Tone", "Bark", "Tine", "Bloom", "Warmth", "Beat",
};
constexpr const char* kDelayTypeNames[morph::kDelayTypeCount] = { "Off", "Digital", "Tape", "Ping-pong" };
constexpr const char* kDelayTimeNames[morph::kDelayTimeCount] = {
    "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2",
};
constexpr const char* kReverbTypeNames[morph::kReverbTypeCount] = { "Off", "Plate", "Dark", "Shimmer" };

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
    {
        const int pct = static_cast<int>(std::lround(value * 100.0f));
        return pct > 0 ? fmt::format("+{:d} %", pct) : fmt::format("{:d} %", pct);
    };
}

auto rateFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return value < 1.0f ? fmt::format("{:.2f} Hz", value) : fmt::format("{:.1f} Hz", value); };
}

// the bloom's pitch: "Unison" .. "Octave"
auto bloomOctaveFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const int pct = static_cast<int>(std::lround(value * 100.0f));
        if (pct <= 5)
            return std::string("Unison");
        if (pct >= 95)
            return std::string("Octave");
        return fmt::format("{:d} %", pct);
    };
}

} // namespace

class MonkeePVoice : public sdk::CustomSynthVoice<MonkeePVoice, MonkParamId>
{
  public:
    // the host creates the voices with their number; voice 0 runs the
    // instrument's effects (see renderPostProcessAudio)
    explicit MonkeePVoice(int index) : voiceIndex(index)
    {
        static uint32_t s_seed = 1;
        dsp.init(s_seed++);
    }

    ~MonkeePVoice()
    {
        delete[] modMemory;
        delete[] reverbMemory;
        delete[] delayMemory;
    }

    // the effects' memory (tape/ensemble 16 KB, reverb 150 KB, delay 256 KB): taken here,
    // outside the audio, when the patch loads or an effect is switched on
    void effectsChanged()
    {
        if (voiceIndex != 0)
            return;
        if (params.wantsModFx() && !mod.ready() && !modAllocFailed)
            takeModMemory();
        if (params.wantsSpaceFx() && fxMissing())
            takeFxMemory();
    }

    bool isActive() final { return gate || dsp.active(); }

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/, note_t note, float velocity, bool /*isLegatoStep*/) final
    {
        dsp.noteOn(params, static_cast<float>(note), velocity);
        gate = true;
    }

    void onNoteOff(const InstrumentVoiceContext& /*ctx*/, note_t /*note*/) final
    {
        dsp.noteOff(params);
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

    // tape / ensemble, then delay / reverb, once on the instrument's mix (the host calls
    // this on the first voice)
    void renderPostProcessAudio(const InstrumentVoiceContext& ctx, AudioBufferStereoRef outputBuffer) final
    {
        auto left = outputBuffer[0];
        auto right = outputBuffer[1];
        const int n = static_cast<int>(std::min(left.size(), right.size()));
        // the last resort when another voice runs the effects (normally voice 0 took the memory already)
        if (params.wantsModFx() && !mod.ready() && !modAllocFailed)
            takeModMemory();
        mod.process(params, left.data(), right.data(), n); // the tape's saturation needs no memory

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
            points[i] = std::clamp(lastGraphSamples[src], -1.0f, 1.0f);
        }
    }

    static void createMetadata(const Patch& patch, Patch::Metadata& metadata);

    monk::Params params;

  private:
    void takeModMemory()
    {
        modMemory = new (std::nothrow) uint8_t[monk::ModFx::kMemoryBytes];
        if (modMemory == nullptr)
            modAllocFailed = true;
        else
            mod.attach(modMemory);
    }
    // each effect takes its own memory, only once it is switched on (the synths share one pool)
    void takeFxMemory()
    {
        if (params.reverbType != morph::kReverbOff && !fx.reverbReady() && !reverbAllocFailed)
        {
            reverbMemory = new (std::nothrow) uint8_t[morph::Fx::kReverbBytes];
            if (reverbMemory == nullptr)
                reverbAllocFailed = true;
            else
                fx.attachReverb(reverbMemory); // all clear
        }
        if (params.delayType != morph::kDelayOff && !fx.delayReady() && !delayAllocFailed)
        {
            delayMemory = new (std::nothrow) uint8_t[morph::Fx::kDelayBytes];
            if (delayMemory == nullptr)
                delayAllocFailed = true;
            else
                fx.attachDelay(delayMemory);
        }
        fxAllocFailed = !fx.ready(); // neither effect has memory: dry
    }
    bool fxMissing() const
    {
        return (params.reverbType != morph::kReverbOff && !fx.reverbReady() && !reverbAllocFailed) ||
               (params.delayType != morph::kDelayOff && !fx.delayReady() && !delayAllocFailed);
    }

    int voiceIndex = 0;
    monk::Voice dsp;
    monk::ModFx mod;
    morph::Fx fx;
    morph::Params fxParams;
    float fxMod[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    uint8_t* modMemory = nullptr;
    uint8_t* reverbMemory = nullptr;
    uint8_t* delayMemory = nullptr;
    bool reverbAllocFailed = false;
    bool delayAllocFailed = false;
    bool modAllocFailed = false;
    bool fxAllocFailed = false;
    bool gate = false;
    std::array<float, kAudioBufferSize> lastGraphSamples{};
};

// ---------------------------------------------------------------- parameters

#define MP(id) (*MonkParamId::id)
#define ADD_FLOAT(id, field, ...)                                                                  \
    helper.addParam(MP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.field = *x; })
// a knob that switches an effect on: the effect's memory is taken now (outside the audio)
#define ADD_FX_FLOAT(id, field, ...)                                                               \
    helper.addParam(MP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x)                                    \
                    {                                                                              \
                        v.params.field = *x;                                                       \
                        v.effectsChanged();                                                        \
                    })
#define ADD_ENUM(id, field, names, def, name, after)                                               \
    helper.addParam(MP(id),                                                                        \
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

void MonkeePVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<MonkParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<MonkParamId>::value + 1);
    ParamHelper<MonkeePVoice> helper(metadata, paramHandlers);
    const monk::Params d; // the defaults

    // ---- tines
    ADD_FLOAT(kTine, tine, .displayName = "Tine", .defaultValue = d.tine, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBar, bar, .displayName = "Tone bar", .defaultValue = d.bar, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBeat, beat, .displayName = "Beat", .defaultValue = d.beat, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kHarmonics, harmonics, .displayName = "Harmonics", .defaultValue = d.harmonics, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPing, ping, .displayName = "Ping", .defaultValue = d.ping, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 4, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kHardness, hardness, .displayName = "Hardness", .defaultValue = d.hardness, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 5, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFelt, felt, .displayName = "Felt", .defaultValue = d.felt, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    helper.addParam(MP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());

    // ---- bloom
    ADD_FLOAT(kBloom, bloom, .displayName = "Bloom", .defaultValue = d.bloom, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 6, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBloomTime, bloomTime, .displayName = "Bloom time", .defaultValue = d.bloomTime, .minValue = 0.02f,
              .maxValue = 8.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kBloomOctave, bloomOctave, .displayName = "Bloom pitch", .defaultValue = d.bloomOctave, .minValue = 0,
              .maxValue = 1, .valueFormatter = bloomOctaveFormatter());

    // ---- tone
    ADD_FLOAT(kBark, bark, .displayName = "Bark", .defaultValue = d.bark, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kWarmth, warmth, .displayName = "Warmth", .defaultValue = d.warmth, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBrightness, brightness, .displayName = "Brightness", .defaultValue = d.brightness,
              .minValue = 400.0f, .maxValue = 16000.0f, .editCurve = Curve::kExponentialSteep,
              .midiCC = *MidiCCs::kFilterCutoff, .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kVelBright, velBright, .displayName = "Vel bright", .defaultValue = d.velBright, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kKeyTrack, keyTrack, .displayName = "Key track", .defaultValue = d.keyTrack, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDrift, drift, .displayName = "Drift", .defaultValue = d.drift, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());

    // ---- keys
    ADD_FLOAT(kDecay, decay, .displayName = "Decay", .defaultValue = d.decay, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kAmpEnvDecay, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kRelease, release, .displayName = "Release", .defaultValue = d.release, .minValue = 0.01f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvRelease,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kVelToAmp, velToAmp, .displayName = "Velocity", .defaultValue = d.velToAmp, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kVelocityVolume, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kVolume, volume, .displayName = "Volume", .defaultValue = d.volume, .minValue = 0, .maxValue = 1.5f,
              .macroOperation = Patch::Metadata::Param::MacroOperation::kMult,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPan, pan, .displayName = "Pan", .defaultValue = 0.0f, .minValue = -1, .maxValue = 1,
              .valueFormatter = panFormatter());
    ADD_FLOAT(kSpread, spread, .displayName = "Key spread", .defaultValue = d.spread, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());

    // ---- LFO 1 (a gentle autopan by default), LFO 2 (a slow pitch sway)
    ADD_ENUM(kLfo1Shape, lfo[0].shape, kLfoShapeNames, d.lfo[0].shape, "LFO1 shape", (void)0);
    ADD_FLOAT(kLfo1Rate, lfo[0].rateHz, .displayName = "LFO1 rate", .defaultValue = d.lfo[0].rateHz,
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kLfo1Frequency, .valueFormatter = rateFormatter());
    ADD_ENUM(kLfo1Sync, lfo[0].sync, kSyncNames, d.lfo[0].sync, "LFO1 sync", (void)0);
    ADD_ENUM(kLfo1Trig, lfo[0].trig, kTrigNames, d.lfo[0].trig, "LFO1 trig", (void)0);
    ADD_ENUM(kLfo1Dest, lfo[0].dest, kDestNames, d.lfo[0].dest, "LFO1 dest", (void)0);
    ADD_FLOAT(kLfo1Amount, lfo[0].amount, .displayName = "LFO1 amount", .defaultValue = d.lfo[0].amount,
              .minValue = -1, .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = bipolarPercent());
    ADD_ENUM(kLfo2Shape, lfo[1].shape, kLfoShapeNames, d.lfo[1].shape, "LFO2 shape", (void)0);
    ADD_FLOAT(kLfo2Rate, lfo[1].rateHz, .displayName = "LFO2 rate", .defaultValue = d.lfo[1].rateHz,
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kLfo2Frequency, .valueFormatter = rateFormatter());
    ADD_ENUM(kLfo2Sync, lfo[1].sync, kSyncNames, d.lfo[1].sync, "LFO2 sync", (void)0);
    ADD_ENUM(kLfo2Trig, lfo[1].trig, kTrigNames, d.lfo[1].trig, "LFO2 trig", (void)0);
    ADD_ENUM(kLfo2Dest, lfo[1].dest, kDestNames, d.lfo[1].dest, "LFO2 dest", (void)0);
    ADD_FLOAT(kLfo2Amount, lfo[1].amount, .displayName = "LFO2 amount", .defaultValue = d.lfo[1].amount,
              .minValue = -1, .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 10, .valueFormatter = bipolarPercent());

    // ---- tape / ensemble
    ADD_FX_FLOAT(kTape, tape, .displayName = "Tape", .defaultValue = d.tape, .minValue = 0, .maxValue = 1,
                 .midiCC = *MidiCCs::kOscParam0 + 11, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kTapeRate, tapeRate, .displayName = "Wow rate", .defaultValue = d.tapeRate, .minValue = 0.05f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .valueFormatter = rateFormatter());
    ADD_FX_FLOAT(kEnsemble, ensemble, .displayName = "Ensemble", .defaultValue = d.ensemble, .minValue = 0,
                 .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 12, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kEnsembleRate, ensembleRate, .displayName = "Ens rate", .defaultValue = d.ensembleRate,
              .minValue = 0.05f, .maxValue = 6.0f, .editCurve = Curve::kExponential,
              .valueFormatter = rateFormatter());
    ADD_FLOAT(kEnsembleDepth, ensembleDepth, .displayName = "Ens depth", .defaultValue = d.ensembleDepth,
              .minValue = 0, .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kWidth, width, .displayName = "Width", .defaultValue = d.width, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());

    // ---- delay / reverb (a plate on by default)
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
    auto el = [](MonkParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the dreamy night look
          { .name = "Dream", .shortName = "GibGob",
            .elements = { el(MonkParamId::kBark), el(MonkParamId::kBrightness), el(MonkParamId::kWarmth),
                          el(MonkParamId::kBloom), el(MonkParamId::kDecay), el(MonkParamId::kRelease),
                          el(MonkParamId::kLfo1Amount), el(MonkParamId::kLfo2Amount), el(MonkParamId::kEnsemble),
                          el(MonkParamId::kTape), el(MonkParamId::kDelayMix), el(MonkParamId::kReverbMix) } },
          { .name = "Tines", .shortName = "Osc",
            .subsections = {
              { .name = "Tine", .elements = { el(MonkParamId::kTine), el(MonkParamId::kBar), el(MonkParamId::kBeat),
                                              el(MonkParamId::kHarmonics), el(MonkParamId::kPing) } },
              { .name = "Hammer", .elements = { el(MonkParamId::kHardness), el(MonkParamId::kFelt),
                                                el(MonkParamId::kTune), el(MonkParamId::kFine) } },
            } },
          { .name = "Tone", .shortName = "Filter",
            .subsections = {
              { .name = "Pickup", .elements = { el(MonkParamId::kBark), el(MonkParamId::kWarmth),
                                                el(MonkParamId::kDrift) } },
              { .name = "Tone", .elements = { el(MonkParamId::kBrightness), el(MonkParamId::kVelBright),
                                              el(MonkParamId::kKeyTrack) } },
            } },
          { .name = "Keys", .shortName = "Amp",
            .subsections = {
              { .name = "Feel", .elements = { el(MonkParamId::kDecay), el(MonkParamId::kRelease),
                                              el(MonkParamId::kVelToAmp) } },
              { .name = "Out", .elements = { el(MonkParamId::kVolume), el(MonkParamId::kPan),
                                             el(MonkParamId::kSpread) } },
            } },
          { .name = "LFOs", .shortName = "LFO",
            .subsections = {
              { .name = "LFO 1", .elements = { el(MonkParamId::kLfo1Shape), el(MonkParamId::kLfo1Rate),
                                               el(MonkParamId::kLfo1Sync), el(MonkParamId::kLfo1Trig),
                                               el(MonkParamId::kLfo1Dest), el(MonkParamId::kLfo1Amount) } },
              { .name = "LFO 2", .elements = { el(MonkParamId::kLfo2Shape), el(MonkParamId::kLfo2Rate),
                                               el(MonkParamId::kLfo2Sync), el(MonkParamId::kLfo2Trig),
                                               el(MonkParamId::kLfo2Dest), el(MonkParamId::kLfo2Amount) } },
            } },
          { .name = "Bloom", .shortName = "Env",
            .subsections = {
              { .name = "Bloom", .elements = { el(MonkParamId::kBloom), el(MonkParamId::kBloomTime),
                                               el(MonkParamId::kBloomOctave) } },
              { .name = "Tape", .elements = { el(MonkParamId::kTape), el(MonkParamId::kTapeRate) } },
              { .name = "Ensemble", .elements = { el(MonkParamId::kEnsemble), el(MonkParamId::kEnsembleRate),
                                                  el(MonkParamId::kEnsembleDepth), el(MonkParamId::kWidth) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Delay", .elements = { el(MonkParamId::kDelayType), el(MonkParamId::kDelayTime),
                                               el(MonkParamId::kDelayFeedback), el(MonkParamId::kDelayMix) } },
              { .name = "Reverb", .elements = { el(MonkParamId::kReverbType), el(MonkParamId::kReverbDecay),
                                                el(MonkParamId::kReverbTone), el(MonkParamId::kReverbMix) } },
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Bark", .modifiers = { { MP(kBark), 1.0f } }, .bipolar = true };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Brightness",
                                            .modifiers = { { MP(kBrightness), 1.0f } },
                                            .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Bloom", .modifiers = { { MP(kBloom), 1.0f } }, .bipolar = false };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Ensemble",
                                            .modifiers = { { MP(kEnsemble), 1.0f } },
                                            .bipolar = false };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Reverb mix",
                                            .modifiers = { { MP(kReverbMix), 1.0f } },
                                            .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Decay", .modifiers = { { MP(kDecay), 1.0f } }, .bipolar = true };
    };

    metadata.instrumentTypeId = 69;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::MonkeePVoice)
