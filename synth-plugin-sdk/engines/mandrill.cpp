// MANDRILL - GibGob OS synth plugin (.psyn): weird metal. An FM strike (with a rubbery pitch drop
// and bounces) rings a body of six struck resonances (bar, plate, bell, gong, alien, morphed),
// then a folder, crusher, ring modulator and filter; Chaos, Mutate and an LFO to bend it all. The
// DSP core is in mandrill/mandrill_dsp.h (also used by the tests and the previews). The GibGob
// section is named "Chrome": the liquid chrome look in the GibGob editor.
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "mandrill/mandrill_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class MandParamId : int
{
    // strike
    kRatio = 0,
    kFmAmount,
    kFmDecay,
    kFeedback,
    kClick,
    kTune,
    kFine,
    kDrop,
    kDropTime,
    kBounce,
    kBounceTime,
    // body
    kMaterial,
    kStretch,
    kDecay,
    kDamp,
    kTone,
    kSpin,
    kBody,
    // mangle / filter
    kFold,
    kCrush,
    kRing,
    kRingRatio,
    kFilterMode,
    kCutoff,
    kReso,
    // amp
    kAttack,
    kAmpDecay,
    kRelease,
    kVelocity,
    kVolume,
    kPan,
    // weird modulation
    kChaosRate,
    kChaosAmount,
    kChaosDest,
    kMutate,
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

constexpr const char* kMaterialNames[mand::kMaterialCount] = { "Bar", "Plate", "Bell", "Gong", "Alien" };
constexpr const char* kFilterNames[mand::kFilterModeCount] = { "Off", "Low pass", "Band pass", "High pass" };
constexpr const char* kModDestNames[mand::kModDestCount] = {
    "Off", "Pitch", "FM amount", "FM ratio", "Material", "Stretch", "Fold", "Crush", "Cutoff", "Ring", "Pan",
};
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

// the material: its name, or the two it is between ("Bar>Plate")
auto materialFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const float m = std::clamp(value, 0.0f, (float)(mand::kMaterialCount - 1));
        const int a = (int)std::lround(m);
        if (std::fabs(m - (float)a) < 0.08f)
            return std::string(kMaterialNames[a]);
        const int lo = (int)m;
        return fmt::format("{}>{}", kMaterialNames[lo], kMaterialNames[std::min(lo + 1, mand::kMaterialCount - 1)]);
    };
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
        if (value >= mand::Params::kAmpDecayHold - 0.01f)
            return std::string("Hold");
        if (value < 1.0f)
            return fmt::format("{:d} ms", static_cast<int>(std::lround(value * 1000.0f)));
        return fmt::format("{:.2f} s", value);
    };
}

} // namespace

class MandrillVoice : public sdk::CustomSynthVoice<MandrillVoice, MandParamId>
{
  public:
    // the host creates the voices with their number; voice 0 runs the delay / reverb
    explicit MandrillVoice(int index) : voiceIndex(index) { dsp.init(0x9E3779B9u * (uint32_t)(index + 1)); }

    ~MandrillVoice()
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

    mand::Params params;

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
    mand::Voice dsp;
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

#define MP(id) (*MandParamId::id)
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

void MandrillVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<MandParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<MandParamId>::value + 1);
    ParamHelper<MandrillVoice> helper(metadata, paramHandlers);
    const mand::Params d; // the defaults

    // ---- strike
    ADD_FLOAT(kRatio, ratio, .displayName = "Ratio", .defaultValue = d.ratio, .minValue = 0.25f, .maxValue = 16.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kOscParam0, .valueFormatter = ratioFormatter());
    ADD_FLOAT(kFmAmount, fmAmount, .displayName = "FM amount", .defaultValue = d.fmAmount, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFmDecay, fmDecay, .displayName = "FM decay", .defaultValue = d.fmDecay, .minValue = 0.005f,
              .maxValue = 3.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kFeedback, feedback, .displayName = "Feedback", .defaultValue = d.feedback, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kClick, click, .displayName = "Click", .defaultValue = d.click, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    helper.addParam(MP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());
    ADD_FLOAT(kDrop, drop, .displayName = "Drop", .defaultValue = d.drop, .minValue = -24, .maxValue = 48,
              .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = semisFormatter());
    ADD_FLOAT(kDropTime, dropTime, .displayName = "Drop time", .defaultValue = d.dropTime, .minValue = 0.005f,
              .maxValue = 2.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kBounce, bounce, .displayName = "Bounce", .defaultValue = d.bounce, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBounceTime, bounceTime, .displayName = "Bounce time", .defaultValue = d.bounceTime,
              .minValue = 0.02f, .maxValue = 0.6f, .editCurve = Curve::kExponential,
              .valueFormatter = createTimeFormatter());

    // ---- body
    ADD_FLOAT(kMaterial, material, .displayName = "Material", .defaultValue = d.material, .minValue = 0,
              .maxValue = (float)(mand::kMaterialCount - 1), .midiCC = *MidiCCs::kOscParam0 + 4,
              .valueFormatter = materialFormatter());
    ADD_FLOAT(kStretch, stretch, .displayName = "Stretch", .defaultValue = d.stretch, .minValue = -1, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 5, .valueFormatter = bipolarPercent());
    ADD_FLOAT(kDecay, decay, .displayName = "Decay", .defaultValue = d.decay, .minValue = 0.02f, .maxValue = 8.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kOscParam0 + 6,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kDamp, damp, .displayName = "Damp", .defaultValue = d.damp, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kTone, tone, .displayName = "Tone", .defaultValue = d.tone, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kSpin, spin, .displayName = "Spin", .defaultValue = d.spin, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kBody, body, .displayName = "Body", .defaultValue = d.body, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = createPercentFormatter());

    // ---- mangle / filter
    ADD_FLOAT(kFold, fold, .displayName = "Fold", .defaultValue = d.fold, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kCrush, crush, .displayName = "Crush", .defaultValue = d.crush, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kRing, ring, .displayName = "Ring", .defaultValue = d.ring, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kRingRatio, ringRatio, .displayName = "Ring ratio", .defaultValue = d.ringRatio, .minValue = 0.25f,
              .maxValue = 8.0f, .editCurve = Curve::kExponential, .valueFormatter = ratioFormatter());
    ADD_ENUM(kFilterMode, filterMode, kFilterNames, d.filterMode, "Filter", (void)0);
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 40.0f,
              .maxValue = 16000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());

    // ---- amp
    ADD_FLOAT(kAttack, attack, .displayName = "Attack", .defaultValue = d.attack, .minValue = 0.0005f,
              .maxValue = 2.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvAttack,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kAmpDecay, ampDecay, .displayName = "Amp decay", .defaultValue = d.ampDecay, .minValue = 0.02f,
              .maxValue = mand::Params::kAmpDecayHold, .editCurve = Curve::kExponential,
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

    // ---- weird modulation
    ADD_FLOAT(kChaosRate, chaosRate, .displayName = "Chaos rate", .defaultValue = d.chaosRate, .minValue = 0.1f,
              .maxValue = 3000.0f, .editCurve = Curve::kExponentialSteep, .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kChaosAmount, chaosAmount, .displayName = "Chaos", .defaultValue = d.chaosAmount, .minValue = -1,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 10, .valueFormatter = bipolarPercent());
    ADD_ENUM(kChaosDest, chaosDest, kModDestNames, d.chaosDest, "Chaos dest", (void)0);
    ADD_FLOAT(kMutate, mutate, .displayName = "Mutate", .defaultValue = d.mutate, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 11, .valueFormatter = createPercentFormatter());
    ADD_ENUM(kLfoShape, lfo.shape, kLfoShapeNames, d.lfo.shape, "LFO shape", (void)0);
    ADD_FLOAT(kLfoRate, lfo.rateHz, .displayName = "LFO rate", .defaultValue = d.lfo.rateHz, .minValue = 0.02f,
              .maxValue = 40.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kLfo1Frequency,
              .valueFormatter = createFrequencyFormatter());
    ADD_ENUM(kLfoSync, lfo.sync, kLfoSyncNames, 0, "LFO sync", (void)0);
    ADD_ENUM(kLfoTrig, lfo.trig, kLfoTrigNames, 0, "LFO trig", (void)0);
    ADD_ENUM(kLfoDest, lfoDest, kModDestNames, mand::kModOff, "LFO dest", (void)0);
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
    auto el = [](MandParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };
    using P = MandParamId;

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the liquid chrome look
          { .name = "Chrome", .shortName = "GibGob",
            .elements = { el(P::kMaterial), el(P::kRatio), el(P::kFmAmount), el(P::kDrop), el(P::kDecay),
                          el(P::kBody), el(P::kStretch), el(P::kFold), el(P::kBounce), el(P::kMutate),
                          el(P::kChaosAmount), el(P::kVolume) } },
          { .name = "Strike", .shortName = "Osc",
            .subsections = {
              { .name = "FM", .elements = { el(P::kRatio), el(P::kFmAmount), el(P::kFmDecay), el(P::kFeedback),
                                            el(P::kClick) } },
              { .name = "Pitch", .elements = { el(P::kTune), el(P::kFine), el(P::kDrop), el(P::kDropTime) } },
              { .name = "Bounce", .elements = { el(P::kBounce), el(P::kBounceTime) } },
            } },
          { .name = "Body", .shortName = "Filter",
            .subsections = {
              { .name = "Body", .elements = { el(P::kMaterial), el(P::kStretch), el(P::kDecay), el(P::kDamp),
                                              el(P::kTone), el(P::kSpin), el(P::kBody) } },
              { .name = "Filter", .elements = { el(P::kFilterMode), el(P::kCutoff), el(P::kReso) } },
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
          { .name = "Weird", .shortName = "Env",
            .subsections = {
              { .name = "Chaos", .elements = { el(P::kChaosAmount), el(P::kChaosRate), el(P::kChaosDest) } },
              { .name = "Mutate", .elements = { el(P::kMutate) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Mangle", .elements = { el(P::kFold), el(P::kCrush), el(P::kRing), el(P::kRingRatio) } },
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Material", .modifiers = { { MP(kMaterial), 1.0f } },
                                            .bipolar = false };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Ratio", .modifiers = { { MP(kRatio), 1.0f } },
                                            .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Drop", .modifiers = { { MP(kDrop), 1.0f } },
                                            .bipolar = true };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Decay", .modifiers = { { MP(kDecay), 1.0f } },
                                            .bipolar = true };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Fold", .modifiers = { { MP(kFold), 1.0f } },
                                            .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Chaos", .modifiers = { { MP(kChaosAmount), 1.0f } },
                                            .bipolar = true };
    };

    metadata.instrumentTypeId = 66;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::MandrillVoice)
