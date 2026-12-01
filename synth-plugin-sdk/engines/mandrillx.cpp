// MANDRILL X - GibGob OS synth plugin (.psyn): aggressive metal, the other way. A hard-sync,
// phase-distorted source with a sync sweep strikes a dispersive waveguide (stretched allpasses,
// a clipper in its loop: Rattle), then a screaming filter (drive in its loop) and Destroy (clip,
// fold, rectify, bitmash, shred); a random step sequence, an envelope follower and an LFO bend it.
// The DSP core is in mandrillx/mandrillx_dsp.h. The GibGob section is named "Hazard": the hazard
// look in the GibGob editor.
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "mandrillx/mandrillx_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class ManxParamId : int
{
    // source
    kSync = 0,
    kSweep,
    kSnap,
    kPitchSnap,
    kShape,
    kXmod,
    kNoise,
    kTune,
    kFine,
    // pipe
    kPipe,
    kPipeRatio,
    kStiffness,
    kPipeDecay,
    kDamp,
    kRattle,
    kStrike,
    // scream
    kFilterMode,
    kCutoff,
    kReso,
    kScream,
    kFilterEnv,
    kFilterDecay,
    // destroy
    kDriveType,
    kDrive,
    kTone,
    kBitmash,
    kShred,
    kShredSize,
    // amp
    kAttack,
    kAmpDecay,
    kRelease,
    kVelocity,
    kVolume,
    kPan,
    // modulation
    kStepRate,
    kStepCount,
    kStepDest,
    kStepAmount,
    kFollowDest,
    kFollowAmount,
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

constexpr const char* kFilterNames[mandx::kFilterModeCount] = { "Low pass", "Band pass", "High pass" };
constexpr const char* kDriveNames[mandx::kDriveTypeCount] = { "Clip", "Fold", "Rectify" };
constexpr const char* kModDestNames[mandx::kModDestCount] = {
    "Off", "Pitch", "Sync", "Shape", "Xmod", "Pipe pitch", "Stiffness", "Rattle", "Cutoff", "Drive", "Bitmash",
    "Shred", "Pan", "Volume",
};
constexpr const char* kStepCountNames[7] = { "2", "3", "4", "5", "6", "7", "8" };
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

// a ratio: "2.76 x"
auto ratioFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value) { return fmt::format("{:.2f} x", value); };
}

// octaves, signed
auto bipolarOct()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value) { return fmt::format("{:+.1f} oct", value); };
}

auto semisFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return fmt::format("{:d} st", static_cast<int>(std::lround(value))); };
}

auto ampDecayFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        if (value >= mandx::Params::kAmpDecayHold - 0.01f)
            return std::string("Hold");
        if (value < 1.0f)
            return fmt::format("{:d} ms", static_cast<int>(std::lround(value * 1000.0f)));
        return fmt::format("{:.2f} s", value);
    };
}

} // namespace

class MandrillXVoice : public sdk::CustomSynthVoice<MandrillXVoice, ManxParamId>
{
  public:
    // the host creates the voices with their number; voice 0 runs the delay / reverb
    explicit MandrillXVoice(int index) : voiceIndex(index) { dsp.init(0x85EBCA6Bu * (uint32_t)(index + 1)); }

    ~MandrillXVoice()
    {
        delete[] reverbMemory;
        delete[] delayMemory;
    }

    // the effects' memory: taken here, outside the audio, when the patch loads or an effect is switched on
    void effectsChanged()
    {
        if (voiceIndex != 0)
            return;
        if (params.wantsSpaceFx() && fxMissing())
            takeFxMemory();
    }

    bool isActive() final { return gate || dsp.active(); }

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/, note_t note, float velocity, bool /*isLegatoStep*/) final
    {
        slideSemitones = 0.0f; // (a strike starts from its own drop)
        dsp.noteOn(params, static_cast<float>(note), velocity);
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
            return;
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

    mandx::Params params;

  private:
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
    mandx::Voice dsp;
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

#define MP(id) (*ManxParamId::id)
#define ADD_FLOAT(id, field, ...)                                                                  \
    helper.addParam(MP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.field = *x; })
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

void MandrillXVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<ManxParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<ManxParamId>::value + 1);
    ParamHelper<MandrillXVoice> helper(metadata, paramHandlers);
    const mandx::Params d; // the defaults

    // ---- source
    ADD_FLOAT(kSync, sync, .displayName = "Sync", .defaultValue = d.sync, .minValue = 1.0f, .maxValue = 16.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kOscParam0, .valueFormatter = ratioFormatter());
    ADD_FLOAT(kSweep, sweep, .displayName = "Sweep", .defaultValue = d.sweep, .minValue = -2.0f, .maxValue = 5.0f,
              .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = bipolarOct());
    ADD_FLOAT(kSnap, snap, .displayName = "Snap", .defaultValue = d.snap, .minValue = 0.003f, .maxValue = 2.0f,
              .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kPitchSnap, pitchSnap, .displayName = "Pitch snap", .defaultValue = d.pitchSnap, .minValue = -24,
              .maxValue = 48, .valueFormatter = semisFormatter());
    ADD_FLOAT(kShape, shape, .displayName = "Shape", .defaultValue = d.shape, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kXmod, xmod, .displayName = "Xmod", .defaultValue = d.xmod, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kNoise, noise, .displayName = "Noise", .defaultValue = d.noise, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    helper.addParam(MP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());

    // ---- pipe
    ADD_FLOAT(kPipe, pipe, .displayName = "Pipe", .defaultValue = d.pipe, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPipeRatio, pipeRatio, .displayName = "Pipe ratio", .defaultValue = d.pipeRatio, .minValue = 0.25f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .valueFormatter = ratioFormatter());
    ADD_FLOAT(kStiffness, stiffness, .displayName = "Stiffness", .defaultValue = d.stiffness, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 4, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPipeDecay, pipeDecay, .displayName = "Pipe decay", .defaultValue = d.pipeDecay, .minValue = 0.02f,
              .maxValue = 8.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kOscParam0 + 5,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kDamp, damp, .displayName = "Damp", .defaultValue = d.damp, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kRattle, rattle, .displayName = "Rattle", .defaultValue = d.rattle, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 6, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kStrike, strike, .displayName = "Strike", .defaultValue = d.strike, .minValue = 0.001f,
              .maxValue = 0.5f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());

    // ---- scream filter
    ADD_ENUM(kFilterMode, filterMode, kFilterNames, d.filterMode, "Filter", (void)0);
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 40.0f,
              .maxValue = 16000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kScream, scream, .displayName = "Scream", .defaultValue = d.scream, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFilterEnv, filterEnv, .displayName = "Flt env", .defaultValue = d.filterEnv, .minValue = -1,
              .maxValue = 1, .valueFormatter = bipolarPercent());
    ADD_FLOAT(kFilterDecay, filterDecay, .displayName = "Flt decay", .defaultValue = d.filterDecay,
              .minValue = 0.005f, .maxValue = 3.0f, .editCurve = Curve::kExponential,
              .valueFormatter = createTimeFormatter());

    // ---- destroy
    ADD_ENUM(kDriveType, driveType, kDriveNames, d.driveType, "Drive type", (void)0);
    ADD_FLOAT(kDrive, drive, .displayName = "Drive", .defaultValue = d.drive, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kTone, tone, .displayName = "Tone", .defaultValue = d.tone, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBitmash, bitmash, .displayName = "Bitmash", .defaultValue = d.bitmash, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kShred, shred, .displayName = "Shred", .defaultValue = d.shred, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 10, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kShredSize, shredSize, .displayName = "Shred size", .defaultValue = d.shredSize, .minValue = 0.002f,
              .maxValue = 0.045f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());

    // ---- amp
    ADD_FLOAT(kAttack, attack, .displayName = "Attack", .defaultValue = d.attack, .minValue = 0.0005f,
              .maxValue = 2.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvAttack,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kAmpDecay, ampDecay, .displayName = "Amp decay", .defaultValue = d.ampDecay, .minValue = 0.02f,
              .maxValue = mandx::Params::kAmpDecayHold, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kAmpEnvDecay, .valueFormatter = ampDecayFormatter());
    ADD_FLOAT(kRelease, release, .displayName = "Release", .defaultValue = d.release, .minValue = 0.005f,
              .maxValue = 5.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvRelease,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kVelocity, velocity, .displayName = "Velocity", .defaultValue = d.velocity, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kVelocityVolume, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kVolume, volume, .displayName = "Volume", .defaultValue = d.volume, .minValue = 0, .maxValue = 1.5f,
              .macroOperation = Patch::Metadata::Param::MacroOperation::kMult,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPan, pan, .displayName = "Pan", .defaultValue = 0.0f, .minValue = -1, .maxValue = 1,
              .valueFormatter = panFormatter());

    // ---- modulation
    ADD_ENUM(kStepRate, stepRate, kLfoSyncNames, d.stepRate, "Step rate", (void)0);
    helper.addParam(MP(kStepCount),
                    Param{ .displayName = "Steps", .defaultValue = (Patch::paramvalue_short_t)(d.stepCount - 2),
                           .minValue = 0, .maxValue = 6, .isEnum = true,
                           .valueFormatter = enumFormatter(kStepCountNames) },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.stepCount = (uint8_t)(toIndex(*x, 7) + 2); });
    ADD_ENUM(kStepDest, stepDest, kModDestNames, d.stepDest, "Step dest", (void)0);
    ADD_FLOAT(kStepAmount, stepAmount, .displayName = "Step amount", .defaultValue = d.stepAmount, .minValue = -1,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 11, .valueFormatter = bipolarPercent());
    ADD_ENUM(kFollowDest, followDest, kModDestNames, d.followDest, "Follow dest", (void)0);
    ADD_FLOAT(kFollowAmount, followAmount, .displayName = "Follow", .defaultValue = d.followAmount, .minValue = -1,
              .maxValue = 1, .valueFormatter = bipolarPercent());
    ADD_ENUM(kLfoShape, lfo.shape, kLfoShapeNames, d.lfo.shape, "LFO shape", (void)0);
    ADD_FLOAT(kLfoRate, lfo.rateHz, .displayName = "LFO rate", .defaultValue = d.lfo.rateHz, .minValue = 0.02f,
              .maxValue = 40.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kLfo1Frequency,
              .valueFormatter = createFrequencyFormatter());
    ADD_ENUM(kLfoSync, lfo.sync, kLfoSyncNames, 0, "LFO sync", (void)0);
    ADD_ENUM(kLfoTrig, lfo.trig, kLfoTrigNames, 0, "LFO trig", (void)0);
    ADD_ENUM(kLfoDest, lfoDest, kModDestNames, mandx::kModOff, "LFO dest", (void)0);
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
    auto el = [](ManxParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };
    using P = ManxParamId;

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the hazard look
          { .name = "Hazard", .shortName = "GibGob",
            .elements = { el(P::kSync), el(P::kSweep), el(P::kShape), el(P::kPipe), el(P::kStiffness),
                          el(P::kRattle), el(P::kCutoff), el(P::kScream), el(P::kDrive), el(P::kBitmash),
                          el(P::kShred), el(P::kVolume) } },
          { .name = "Source", .shortName = "Osc",
            .subsections = {
              { .name = "Sync", .elements = { el(P::kSync), el(P::kSweep), el(P::kSnap), el(P::kPitchSnap) } },
              { .name = "Wave", .elements = { el(P::kShape), el(P::kXmod), el(P::kNoise), el(P::kTune), el(P::kFine) } },
            } },
          { .name = "Pipe", .shortName = "Filter",
            .subsections = {
              { .name = "Pipe", .elements = { el(P::kPipe), el(P::kPipeRatio), el(P::kStiffness), el(P::kPipeDecay),
                                              el(P::kDamp), el(P::kRattle), el(P::kStrike) } },
              { .name = "Scream", .elements = { el(P::kFilterMode), el(P::kCutoff), el(P::kReso), el(P::kScream),
                                                el(P::kFilterEnv), el(P::kFilterDecay) } },
            } },
          { .name = "Amp", .shortName = "Amp",
            .subsections = {
              { .name = "Amp", .elements = { el(P::kAttack), el(P::kAmpDecay), el(P::kRelease), el(P::kVelocity),
                                             el(P::kVolume), el(P::kPan) } },
            } },
          { .name = "LFO", .shortName = "LFO",
            .subsections = {
              { .name = "LFO", .elements = { el(P::kLfoShape), el(P::kLfoRate), el(P::kLfoSync), el(P::kLfoTrig),
                                             el(P::kLfoDest), el(P::kLfoAmount) } },
            } },
          { .name = "Mod", .shortName = "Env",
            .subsections = {
              { .name = "Step", .elements = { el(P::kStepAmount), el(P::kStepDest), el(P::kStepRate),
                                              el(P::kStepCount) } },
              { .name = "Follow", .elements = { el(P::kFollowAmount), el(P::kFollowDest) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Destroy", .elements = { el(P::kDriveType), el(P::kDrive), el(P::kTone), el(P::kBitmash),
                                                 el(P::kShred), el(P::kShredSize) } },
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Sync", .modifiers = { { MP(kSync), 1.0f } }, .bipolar = true };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Sweep", .modifiers = { { MP(kSweep), 1.0f } }, .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Stiffness", .modifiers = { { MP(kStiffness), 1.0f } },
                                            .bipolar = false };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Rattle", .modifiers = { { MP(kRattle), 1.0f } },
                                            .bipolar = false };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Scream", .modifiers = { { MP(kScream), 1.0f } },
                                            .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Drive", .modifiers = { { MP(kDrive), 1.0f } },
                                            .bipolar = false };
    };

    metadata.instrumentTypeId = 67;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::MandrillXVoice)
