// MANDRILL W - GibGob OS synth plugin (.psyn): wild wavetables. Eight banks of generated, band-limited
// (mipmapped) wavetables, read with a smooth position, phase warps (Bend, Squeeze, Sync, Feedback),
// a second table oscillator (mix, ring, PM), Swarm (a detuned stereo pair), a gritty stereo filter
// and Destroy (drive, crush); a Scan envelope, a random step sequence, a Lorenz drift and an LFO move
// it. The DSP core is in mandrillw/mandrillw_dsp.h. The GibGob section is named "Prism": the prism
// look in the GibGob editor.
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "mandrillw/mandrillw_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class ManwParamId : int
{
    // A
    kBank = 0,
    kPosition,
    kWarpMode,
    kWarp,
    kScanEnv,
    kScanDecay,
    kSwarm,
    kTune,
    kFine,
    // B
    kBMode,
    kBAmount,
    kBPitch,
    kBFine,
    kBPosition,
    // filter
    kFilterMode,
    kCutoff,
    kReso,
    kGrit,
    kKeytrack,
    kFilterEnv,
    kFilterDecay,
    // destroy
    kDriveType,
    kDrive,
    kCrush,
    kTone,
    // amp
    kAttack,
    kDecay,
    kSustain,
    kRelease,
    kVelocity,
    kVolume,
    kPan,
    // modulation
    kStepRate,
    kStepCount,
    kStepDest,
    kStepAmount,
    kDriftRate,
    kDriftDest,
    kDriftAmount,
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

constexpr const char* kBankNames[mandw::kBanks] = { "Classic", "Sync", "Vox", "Glass", "Metal", "Fractal", "Bit",
                                                    "Chaos" };
constexpr const char* kWarpNames[mandw::kWarpModeCount] = { "Bend", "Squeeze", "Sync", "Feedback" };
constexpr const char* kBModeNames[mandw::kBModeCount] = { "Mix", "Ring", "PM" };
constexpr const char* kFilterNames[mandw::kFilterModeCount] = { "Low pass", "Band pass", "High pass", "Notch" };
constexpr const char* kDriveNames[mandw::kDriveTypeCount] = { "Soft", "Fold", "Rectify" };
constexpr const char* kModDestNames[mandw::kModDestCount] = {
    "Off", "Pitch", "Position", "Warp", "Swarm", "B pitch", "B amount", "B position", "Cutoff", "Resonance", "Drive",
    "Crush", "Pan", "Volume",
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

auto semisFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return fmt::format("{:+d} st", static_cast<int>(std::lround(value))); };
}

// the drift's speed: loops a second, roughly
auto rateFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value) { return fmt::format("{:.2f}", value); };
}

} // namespace

class MandrillWVoice : public sdk::CustomSynthVoice<MandrillWVoice, ManwParamId>
{
  public:
    // the host creates the voices with their number; voice 0 runs the delay / reverb
    // the wavetables are made by the first voice (outside the audio: when the synth loads) and shared
    explicit MandrillWVoice(int index) : voiceIndex(index)
    {
        tablesOk = mandw::Tables::acquire();
        dsp.init(0x85EBCA6Bu * (uint32_t)(index + 1));
    }

    ~MandrillWVoice()
    {
        delete[] reverbMemory;
        delete[] delayMemory;
        mandw::Tables::release();
    }

    // the effects' memory: taken here, outside the audio, when the patch loads or an effect is switched on
    void effectsChanged()
    {
        if (voiceIndex != 0)
            return;
        if (params.wantsSpaceFx() && fxMissing())
            takeFxMemory();
    }

    bool isActive() final { return tablesOk && (gate || dsp.active()); }

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/, note_t note, float velocity, bool /*isLegatoStep*/) final
    {
        if (!tablesOk)
            return;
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

    mandw::Params params;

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
    mandw::Voice dsp;
    bool tablesOk = false;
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

#define MP(id) (*ManwParamId::id)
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

void MandrillWVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<ManwParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<ManwParamId>::value + 1);
    ParamHelper<MandrillWVoice> helper(metadata, paramHandlers);
    const mandw::Params d; // the defaults

    // ---- A
    ADD_ENUM(kBank, bank, kBankNames, d.bank, "Bank", (void)0);
    ADD_FLOAT(kPosition, position, .displayName = "Position", .defaultValue = d.position, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0, .valueFormatter = createPercentFormatter());
    ADD_ENUM(kWarpMode, warpMode, kWarpNames, d.warpMode, "Warp mode", (void)0);
    ADD_FLOAT(kWarp, warp, .displayName = "Warp", .defaultValue = d.warp, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kScanEnv, scanEnv, .displayName = "Scan env", .defaultValue = d.scanEnv, .minValue = -1, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = bipolarPercent());
    ADD_FLOAT(kScanDecay, scanDecay, .displayName = "Scan decay", .defaultValue = d.scanDecay, .minValue = 0.005f,
              .maxValue = 8.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kSwarm, swarm, .displayName = "Swarm", .defaultValue = d.swarm, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = createPercentFormatter());
    helper.addParam(MP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());

    // ---- B
    ADD_ENUM(kBMode, bMode, kBModeNames, d.bMode, "B mode", (void)0);
    ADD_FLOAT(kBAmount, bAmount, .displayName = "B amount", .defaultValue = d.bAmount, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 4, .valueFormatter = createPercentFormatter());
    helper.addParam(MP(kBPitch),
                    Param{ .displayName = "B pitch", .defaultValue = d.bPitch, .minValue = -24, .maxValue = 24,
                           .valueFormatter = semisFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.bPitch = std::round(*x); });
    ADD_FLOAT(kBFine, bFine, .displayName = "B fine", .defaultValue = d.bFine, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());
    ADD_FLOAT(kBPosition, bPosition, .displayName = "B position", .defaultValue = d.bPosition, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());

    // ---- filter
    ADD_ENUM(kFilterMode, filterMode, kFilterNames, d.filterMode, "Filter", (void)0);
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 40.0f,
              .maxValue = 18000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kGrit, grit, .displayName = "Grit", .defaultValue = d.grit, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 5, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kKeytrack, keytrack, .displayName = "Key track", .defaultValue = d.keytrack, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFilterEnv, filterEnv, .displayName = "Flt env", .defaultValue = d.filterEnv, .minValue = -1,
              .maxValue = 1, .valueFormatter = bipolarPercent());
    ADD_FLOAT(kFilterDecay, filterDecay, .displayName = "Flt decay", .defaultValue = d.filterDecay,
              .minValue = 0.005f, .maxValue = 8.0f, .editCurve = Curve::kExponential,
              .valueFormatter = createTimeFormatter());

    // ---- destroy
    ADD_ENUM(kDriveType, driveType, kDriveNames, d.driveType, "Drive type", (void)0);
    ADD_FLOAT(kDrive, drive, .displayName = "Drive", .defaultValue = d.drive, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 6, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kCrush, crush, .displayName = "Crush", .defaultValue = d.crush, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kTone, tone, .displayName = "Tone", .defaultValue = d.tone, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());

    // ---- amp
    ADD_FLOAT(kAttack, attack, .displayName = "Attack", .defaultValue = d.attack, .minValue = 0.0005f,
              .maxValue = 3.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvAttack,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kDecay, decay, .displayName = "Decay", .defaultValue = d.decay, .minValue = 0.005f, .maxValue = 10.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvDecay,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kSustain, sustain, .displayName = "Sustain", .defaultValue = d.sustain, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kAmpEnvSustain, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kRelease, release, .displayName = "Release", .defaultValue = d.release, .minValue = 0.005f,
              .maxValue = 10.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvRelease,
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
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = bipolarPercent());
    ADD_FLOAT(kDriftRate, driftRate, .displayName = "Drift rate", .defaultValue = d.driftRate, .minValue = 0.02f,
              .maxValue = 20.0f, .editCurve = Curve::kExponential, .valueFormatter = rateFormatter());
    ADD_ENUM(kDriftDest, driftDest, kModDestNames, d.driftDest, "Drift dest", (void)0);
    ADD_FLOAT(kDriftAmount, driftAmount, .displayName = "Drift", .defaultValue = d.driftAmount, .minValue = -1,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = bipolarPercent());
    ADD_ENUM(kLfoShape, lfo.shape, kLfoShapeNames, d.lfo.shape, "LFO shape", (void)0);
    ADD_FLOAT(kLfoRate, lfo.rateHz, .displayName = "LFO rate", .defaultValue = d.lfo.rateHz, .minValue = 0.02f,
              .maxValue = 40.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kLfo1Frequency,
              .valueFormatter = createFrequencyFormatter());
    ADD_ENUM(kLfoSync, lfo.sync, kLfoSyncNames, d.lfo.sync, "LFO sync", (void)0);
    ADD_ENUM(kLfoTrig, lfo.trig, kLfoTrigNames, d.lfo.trig, "LFO trig", (void)0);
    ADD_ENUM(kLfoDest, lfoDest, kModDestNames, mandw::kModOff, "LFO dest", (void)0);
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
    auto el = [](ManwParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };
    using P = ManwParamId;

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the prism look
          { .name = "Prism", .shortName = "GibGob",
            .elements = { el(P::kBank), el(P::kPosition), el(P::kWarpMode), el(P::kWarp), el(P::kScanEnv),
                          el(P::kSwarm), el(P::kBAmount), el(P::kCutoff), el(P::kGrit), el(P::kDrive), el(P::kCrush),
                          el(P::kVolume) } },
          { .name = "Oscillators", .shortName = "Osc",
            .subsections = {
              { .name = "Table A", .elements = { el(P::kBank), el(P::kPosition), el(P::kWarpMode), el(P::kWarp),
                                                 el(P::kScanEnv), el(P::kScanDecay), el(P::kSwarm), el(P::kTune),
                                                 el(P::kFine) } },
              { .name = "Table B", .elements = { el(P::kBMode), el(P::kBAmount), el(P::kBPitch), el(P::kBFine),
                                                 el(P::kBPosition) } },
            } },
          { .name = "Filter", .shortName = "Filter",
            .subsections = {
              { .name = "Filter", .elements = { el(P::kFilterMode), el(P::kCutoff), el(P::kReso), el(P::kGrit),
                                                el(P::kKeytrack), el(P::kFilterEnv), el(P::kFilterDecay) } },
            } },
          { .name = "Amp", .shortName = "Amp",
            .subsections = {
              { .name = "Amp", .elements = { el(P::kAttack), el(P::kDecay), el(P::kSustain), el(P::kRelease),
                                             el(P::kVelocity), el(P::kVolume), el(P::kPan) } },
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
              { .name = "Drift", .elements = { el(P::kDriftAmount), el(P::kDriftDest), el(P::kDriftRate) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Destroy", .elements = { el(P::kDriveType), el(P::kDrive), el(P::kCrush), el(P::kTone) } },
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Position", .modifiers = { { MP(kPosition), 1.0f } },
                                            .bipolar = false };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Warp", .modifiers = { { MP(kWarp), 1.0f } }, .bipolar = false };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Swarm", .modifiers = { { MP(kSwarm), 1.0f } },
                                            .bipolar = false };
        macros[3] = Patch::Metadata::Macro{ .displayName = "B amount", .modifiers = { { MP(kBAmount), 1.0f } },
                                            .bipolar = false };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Cutoff", .modifiers = { { MP(kCutoff), 1.0f } },
                                            .bipolar = true };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Crush", .modifiers = { { MP(kCrush), 1.0f } },
                                            .bipolar = false };
    };

    metadata.instrumentTypeId = 68;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::MandrillWVoice)
