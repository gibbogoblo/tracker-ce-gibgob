// MANDRILL F - GibGob OS synth plugin (.psyn): four-operator FM, built to bite.
// Thin glue between the Polyend synth SDK and the DSP core in mandrillf/mandrillf_dsp.h
// (also used by the tests and the WAV previews).
// The GibGob section is named "Inferno": the furnace look (soot black, a white-hot header, ember
// edges, the mandrill's blue for the cursor).
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "mandrillf/mandrillf_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class ManfParamId : int
{
    // FM
    kAlgorithm = 0,
    kIndex,
    kFeedback,
    kDetune,
    kVelIndex,
    kPunch,
    kPunchTime,
    kTune,
    kFine,
    kGlide,
    // operators
    kOp1Ratio,
    kOp1Level,
    kOp1Decay,
    kOp1Shape,
    kOp2Ratio,
    kOp2Level,
    kOp2Decay,
    kOp2Shape,
    kOp3Ratio,
    kOp3Level,
    kOp3Decay,
    kOp3Shape,
    kOp4Ratio,
    kOp4Level,
    kOp4Decay,
    kOp4Shape,
    // destroy
    kFold,
    kDrive,
    kCrush,
    // filter
    kFilterMode,
    kCutoff,
    kReso,
    kKeyTrack,
    kFilterEnv,
    kFilterAttack,
    kFilterDecay,
    // amp
    kAttack,
    kDecay,
    kSustain,
    kRelease,
    kVelocity,
    kVolume,
    kPan,
    // LFOs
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
    // effects
    kChorus,
    kChorusRate,
    kChorusDepth,
    kTape,
    kWidth,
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
constexpr const char* kDestNames[manf::kDestCount] = {
    "Off", "Pitch", "Index", "Feedback", "Fold", "Cutoff", "Detune", "Tremolo", "Pan",
};
constexpr const char* kDelayTypeNames[morph::kDelayTypeCount] = { "Off", "Digital", "Tape", "Ping-pong" };
constexpr const char* kDelayTimeNames[morph::kDelayTimeCount] = {
    "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2",
};
constexpr const char* kReverbTypeNames[morph::kReverbTypeCount] = { "Off", "Plate", "Dark", "Shimmer" };
constexpr const char* kFilterModeNames[manf::kFilterModeCount] = { "Off", "Low pass", "Band pass", "High pass" };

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

auto listFormatter(const char* const* names, int count)
{
    return [names, count](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return std::string(names[toIndex(value, count)]); };
}

auto ratioFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return std::string(manf::ratios()[toIndex(value, manf::kRatioCount)].name); };
}

auto opDecayFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        if (value >= manf::kDecayHold)
            return std::string("Hold");
        return value < 1.0f ? fmt::format("{:d} ms", static_cast<int>(std::lround(value * 1000.0f)))
                            : fmt::format("{:.2f} s", value);
    };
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

auto punchFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const int st = static_cast<int>(std::lround(value));
        return st == 0 ? std::string("Off") : fmt::format("+{:d} st", st);
    };
}

} // namespace

class MandrillFVoice : public sdk::CustomSynthVoice<MandrillFVoice, ManfParamId>
{
  public:
    explicit MandrillFVoice(int index) : voiceIndex(index)
    {
        static uint32_t s_seed = 1;
        dsp.init(s_seed++);
    }

    ~MandrillFVoice()
    {
        delete[] modMemory;
        delete[] reverbMemory;
        delete[] delayMemory;
    }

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

    void renderPostProcessAudio(const InstrumentVoiceContext& ctx, AudioBufferStereoRef outputBuffer) final
    {
        auto left = outputBuffer[0];
        auto right = outputBuffer[1];
        const int n = static_cast<int>(std::min(left.size(), right.size()));
        if (params.wantsModFx() && !mod.ready() && !modAllocFailed)
            takeModMemory();
        params.fillMod(modParams);
        mod.process(modParams, left.data(), right.data(), n);

        params.fillFx(fxParams);
        if (!params.wantsSpaceFx())
        {
            if (fx.ready())
                fx.process(fxParams, ctx.tempo, fxMod, nullptr, nullptr, 0);
            return;
        }
        if (fxMissing())
            takeFxMemory();
        if (fxAllocFailed)
            return;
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

    manf::Params params;

  private:
    void takeModMemory()
    {
        modMemory = new (std::nothrow) uint8_t[monk::ModFx::kMemoryBytes];
        if (modMemory == nullptr)
            modAllocFailed = true;
        else
            mod.attach(modMemory);
    }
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
    manf::Voice dsp;
    monk::ModFx mod;
    monk::Params modParams;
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

#define MP(id) (*ManfParamId::id)
#define ADD_FLOAT(id, field, ...)                                                                  \
    helper.addParam(MP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.field = *x; })
#define ADD_FX_FLOAT(id, field, ...)                                                               \
    helper.addParam(MP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x)                                    \
                    {                                                                              \
                        v.params.field = *x;                                                       \
                        v.effectsChanged();                                                        \
                    })
#define ADD_LIST(id, field, count, def, name, formatter, after)                                    \
    helper.addParam(MP(id),                                                                        \
                    Param{ .displayName = name,                                                    \
                           .defaultValue = static_cast<Patch::paramvalue_short_t>(def),            \
                           .minValue = 0,                                                          \
                           .maxValue = static_cast<Patch::paramvalue_short_t>((count) - 1),        \
                           .isEnum = true,                                                         \
                           .valueFormatter = formatter },                                          \
                    [](auto& v, Patch::optional_paramvalue_t x)                                    \
                    {                                                                              \
                        v.params.field = static_cast<uint8_t>(toIndex(*x, (count)));               \
                        after;                                                                     \
                    })
#define ADD_ENUM(id, field, names, def, name, after)                                               \
    ADD_LIST(id, field, static_cast<int>(sizeof(names) / sizeof(names[0])), def, name, enumFormatter(names), after)
// one operator: ratio, level, decay, shape
#define ADD_OP(n, i)                                                                               \
    ADD_LIST(kOp##n##Ratio, op[i].ratio, manf::kRatioCount, d.op[i].ratio, "Op" #n " ratio",       \
             ratioFormatter(), (void)0);                                                           \
    ADD_FLOAT(kOp##n##Level, op[i].level, .displayName = "Op" #n " level",                         \
              .defaultValue = d.op[i].level, .minValue = 0, .maxValue = 1,                         \
              .valueFormatter = createPercentFormatter());                                         \
    ADD_FLOAT(kOp##n##Decay, op[i].decay, .displayName = "Op" #n " decay",                         \
              .defaultValue = d.op[i].decay, .minValue = 0.005f, .maxValue = manf::kDecayHold,     \
              .editCurve = Curve::kExponential, .valueFormatter = opDecayFormatter());             \
    ADD_LIST(kOp##n##Shape, op[i].shape, manf::kShapeCount, d.op[i].shape, "Op" #n " shape",       \
             listFormatter(manf::shapeNames(), manf::kShapeCount), (void)0)

void MandrillFVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<ManfParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<ManfParamId>::value + 1);
    ParamHelper<MandrillFVoice> helper(metadata, paramHandlers);
    const manf::Params d;

    // ---- FM
    helper.addParam(MP(kAlgorithm),
                    Param{ .displayName = "Algorithm",
                           .defaultValue = static_cast<Patch::paramvalue_short_t>(d.algorithm),
                           .minValue = 0,
                           .maxValue = manf::kAlgCount - 1,
                           .isEnum = true,
                           .midiCC = *MidiCCs::kOscParam0,
                           .valueFormatter = listFormatter(manf::algorithmNames(), manf::kAlgCount) },
                    [](auto& v, Patch::optional_paramvalue_t x)
                    { v.params.algorithm = static_cast<uint8_t>(toIndex(*x, manf::kAlgCount)); });
    ADD_FLOAT(kIndex, index, .displayName = "Index", .defaultValue = d.index, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFeedback, feedback, .displayName = "Feedback", .defaultValue = d.feedback, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDetune, detune, .displayName = "Detune", .defaultValue = d.detune, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kVelIndex, velIndex, .displayName = "Vel>Index", .defaultValue = d.velIndex, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPunch, punch, .displayName = "Punch", .defaultValue = d.punch, .minValue = 0, .maxValue = 48,
              .valueFormatter = punchFormatter());
    ADD_FLOAT(kPunchTime, punchTime, .displayName = "Punch time", .defaultValue = d.punchTime, .minValue = 0.003f,
              .maxValue = 1.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    helper.addParam(MP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());
    ADD_FLOAT(kGlide, glide, .displayName = "Glide", .defaultValue = d.glide, .minValue = 0, .maxValue = 1.0f,
              .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());

    // ---- operators
    ADD_OP(1, 0);
    ADD_OP(2, 1);
    ADD_OP(3, 2);
    ADD_OP(4, 3);

    // ---- destroy
    ADD_FLOAT(kFold, fold, .displayName = "Fold", .defaultValue = d.fold, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 4, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDrive, drive, .displayName = "Drive", .defaultValue = d.drive, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 5, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kCrush, crush, .displayName = "Crush", .defaultValue = d.crush, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 6, .valueFormatter = createPercentFormatter());

    // ---- filter
    ADD_ENUM(kFilterMode, filterMode, kFilterModeNames, d.filterMode, "Filter", (void)0);
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 40.0f,
              .maxValue = 18000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kKeyTrack, keyTrack, .displayName = "Key track", .defaultValue = d.keyTrack, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFilterEnv, filterEnv, .displayName = "Filter env", .defaultValue = d.filterEnv, .minValue = -1,
              .maxValue = 1, .midiCC = *MidiCCs::kFilterEnvAmount, .valueFormatter = bipolarPercent());
    ADD_FLOAT(kFilterAttack, filterAttack, .displayName = "F attack", .defaultValue = d.filterAttack,
              .minValue = 0.001f, .maxValue = 4.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kFilterEnvAttack, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kFilterDecay, filterDecay, .displayName = "F decay", .defaultValue = d.filterDecay, .minValue = 0.01f,
              .maxValue = 6.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kFilterEnvDecay,
              .valueFormatter = createTimeFormatter());

    // ---- amp
    ADD_FLOAT(kAttack, attack, .displayName = "Attack", .defaultValue = d.attack, .minValue = 0.001f, .maxValue = 6.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvAttack,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kDecay, decay, .displayName = "Decay", .defaultValue = d.decay, .minValue = 0.01f, .maxValue = 8.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvDecay,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kSustain, sustain, .displayName = "Sustain", .defaultValue = d.sustain, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kAmpEnvSustain, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kRelease, release, .displayName = "Release", .defaultValue = d.release, .minValue = 0.01f,
              .maxValue = 8.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvRelease,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kVelocity, velocity, .displayName = "Velocity", .defaultValue = d.velocity, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kVelocityVolume, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kVolume, volume, .displayName = "Volume", .defaultValue = d.volume, .minValue = 0, .maxValue = 1.5f,
              .macroOperation = Patch::Metadata::Param::MacroOperation::kMult,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPan, pan, .displayName = "Pan", .defaultValue = 0.0f, .minValue = -1, .maxValue = 1,
              .valueFormatter = panFormatter());

    // ---- LFOs
    ADD_ENUM(kLfo1Shape, lfo[0].shape, kLfoShapeNames, d.lfo[0].shape, "LFO1 shape", (void)0);
    ADD_FLOAT(kLfo1Rate, lfo[0].rateHz, .displayName = "LFO1 rate", .defaultValue = d.lfo[0].rateHz,
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kLfo1Frequency, .valueFormatter = rateFormatter());
    ADD_ENUM(kLfo1Sync, lfo[0].sync, kSyncNames, d.lfo[0].sync, "LFO1 sync", (void)0);
    ADD_ENUM(kLfo1Trig, lfo[0].trig, kTrigNames, d.lfo[0].trig, "LFO1 trig", (void)0);
    ADD_ENUM(kLfo1Dest, lfo[0].dest, kDestNames, d.lfo[0].dest, "LFO1 dest", (void)0);
    ADD_FLOAT(kLfo1Amount, lfo[0].amount, .displayName = "LFO1 amount", .defaultValue = d.lfo[0].amount,
              .minValue = -1, .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = bipolarPercent());
    ADD_ENUM(kLfo2Shape, lfo[1].shape, kLfoShapeNames, d.lfo[1].shape, "LFO2 shape", (void)0);
    ADD_FLOAT(kLfo2Rate, lfo[1].rateHz, .displayName = "LFO2 rate", .defaultValue = d.lfo[1].rateHz,
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kLfo2Frequency, .valueFormatter = rateFormatter());
    ADD_ENUM(kLfo2Sync, lfo[1].sync, kSyncNames, d.lfo[1].sync, "LFO2 sync", (void)0);
    ADD_ENUM(kLfo2Trig, lfo[1].trig, kTrigNames, d.lfo[1].trig, "LFO2 trig", (void)0);
    ADD_ENUM(kLfo2Dest, lfo[1].dest, kDestNames, d.lfo[1].dest, "LFO2 dest", (void)0);
    ADD_FLOAT(kLfo2Amount, lfo[1].amount, .displayName = "LFO2 amount", .defaultValue = d.lfo[1].amount,
              .minValue = -1, .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = bipolarPercent());

    // ---- effects
    ADD_FX_FLOAT(kChorus, chorus, .displayName = "Chorus", .defaultValue = d.chorus, .minValue = 0, .maxValue = 1,
                 .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kChorusRate, chorusRate, .displayName = "Chorus rate", .defaultValue = d.chorusRate, .minValue = 0.05f,
              .maxValue = 6.0f, .editCurve = Curve::kExponential, .valueFormatter = rateFormatter());
    ADD_FLOAT(kChorusDepth, chorusDepth, .displayName = "Chorus depth", .defaultValue = d.chorusDepth, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FX_FLOAT(kTape, tape, .displayName = "Tape", .defaultValue = d.tape, .minValue = 0, .maxValue = 1,
                 .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kWidth, width, .displayName = "Width", .defaultValue = d.width, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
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

    // ---- layouts: layout33 drives the GibGob OS editor (its pages: Osc Filter Amp LFO Env FX), the
    // flat one the stock editor
    using E = EditorElement;
    auto el = [](ManfParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };
    using P = ManfParamId;

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the furnace look
          { .name = "Inferno", .shortName = "GibGob",
            .elements = { el(P::kAlgorithm), el(P::kIndex), el(P::kFeedback), el(P::kOp2Ratio),
                          el(P::kOp3Ratio), el(P::kDetune), el(P::kFold), el(P::kDrive), el(P::kCrush),
                          el(P::kCutoff), el(P::kPunch), el(P::kDecay) } },
          { .name = "FM", .shortName = "Osc",
            .subsections = {
              { .name = "FM", .elements = { el(P::kAlgorithm), el(P::kIndex), el(P::kFeedback), el(P::kDetune),
                                            el(P::kVelIndex), el(P::kTune), el(P::kFine), el(P::kGlide) } },
              { .name = "Op 1", .elements = { el(P::kOp1Ratio), el(P::kOp1Level), el(P::kOp1Decay), el(P::kOp1Shape) } },
              { .name = "Op 2", .elements = { el(P::kOp2Ratio), el(P::kOp2Level), el(P::kOp2Decay), el(P::kOp2Shape) } },
              { .name = "Op 3", .elements = { el(P::kOp3Ratio), el(P::kOp3Level), el(P::kOp3Decay), el(P::kOp3Shape) } },
              { .name = "Op 4", .elements = { el(P::kOp4Ratio), el(P::kOp4Level), el(P::kOp4Decay), el(P::kOp4Shape) } },
            } },
          { .name = "Filter", .shortName = "Filter",
            .subsections = {
              { .name = "Filter", .elements = { el(P::kFilterMode), el(P::kCutoff), el(P::kReso), el(P::kKeyTrack) } },
              { .name = "Envelope", .elements = { el(P::kFilterEnv), el(P::kFilterAttack), el(P::kFilterDecay) } },
            } },
          { .name = "Amp", .shortName = "Amp",
            .subsections = {
              { .name = "Envelope", .elements = { el(P::kAttack), el(P::kDecay), el(P::kSustain), el(P::kRelease) } },
              { .name = "Out", .elements = { el(P::kVelocity), el(P::kVolume), el(P::kPan) } },
            } },
          { .name = "LFOs", .shortName = "LFO",
            .subsections = {
              { .name = "LFO 1", .elements = { el(P::kLfo1Shape), el(P::kLfo1Rate), el(P::kLfo1Sync),
                                               el(P::kLfo1Trig), el(P::kLfo1Dest), el(P::kLfo1Amount) } },
              { .name = "LFO 2", .elements = { el(P::kLfo2Shape), el(P::kLfo2Rate), el(P::kLfo2Sync),
                                               el(P::kLfo2Trig), el(P::kLfo2Dest), el(P::kLfo2Amount) } },
            } },
          { .name = "Destroy", .shortName = "Env",
            .subsections = {
              { .name = "Destroy", .elements = { el(P::kFold), el(P::kDrive), el(P::kCrush) } },
              { .name = "Punch", .elements = { el(P::kPunch), el(P::kPunchTime) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Chorus", .elements = { el(P::kChorus), el(P::kChorusRate), el(P::kChorusDepth),
                                                el(P::kTape), el(P::kWidth) } },
              { .name = "Delay", .elements = { el(P::kDelayType), el(P::kDelayTime), el(P::kDelayFeedback),
                                               el(P::kDelayMix) } },
              { .name = "Reverb", .elements = { el(P::kReverbType), el(P::kReverbDecay), el(P::kReverbTone),
                                                el(P::kReverbMix) } },
            } },
        },
    };

    Patch::Metadata::EditorLayout flat;
    for (const auto& section : metadata.layout33.sections)
    {
        if (section.shortName == "GibGob")
            continue;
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Index", .modifiers = { { MP(kIndex), 1.0f } }, .bipolar = true };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Feedback", .modifiers = { { MP(kFeedback), 1.0f } }, .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Fold", .modifiers = { { MP(kFold), 1.0f } }, .bipolar = false };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Cutoff", .modifiers = { { MP(kCutoff), 1.0f } }, .bipolar = true };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Crush", .modifiers = { { MP(kCrush), 1.0f } }, .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Decay", .modifiers = { { MP(kDecay), 1.0f } }, .bipolar = true };
    };

    metadata.instrumentTypeId = 71;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::MandrillFVoice)
