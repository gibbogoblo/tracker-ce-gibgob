// GIBBORGAN - GibGob OS synth plugin (.psyn): the organ for classic 90s house chords.
// Thin glue between the Polyend synth SDK and the DSP core in gibborgan/organ_dsp.h (also used
// for the WAV previews and the tests). The GibGob section is named "Church": the holy church rave
// look in the GibGob editor.
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "gibborgan/organ_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class OrganParamId : int
{
    // Drawbars
    kBar16 = 0,
    kBar8,
    kBar513,
    kBar4,
    kBar223,
    kBar2,
    kBar1,
    kShape,
    kDetune,
    kTune,
    kFine,
    // Percussion / click
    kPerc,
    kPercDecay,
    kPercHarm,
    kClick,
    // Filter
    kCutoff,
    kReso,
    kKeyTrack,
    kVelBright,
    kDrive,
    kFAttack,
    kFDecay,
    kFSustain,
    kFRelease,
    kFEnvAmt,
    // Amp
    kAttack,
    kDecay,
    kSustain,
    kRelease,
    kVelToAmp,
    kVolume,
    kPan,
    // Rotary / vibrato
    kRotary,
    kRotorSpeed,
    kSlowRate,
    kFastRate,
    kRamp,
    kVibDepth,
    kVibRate,
    // Chorus
    kChorusMix,
    kChorusRate,
    kChorusDepth,
    // Delay / reverb
    kDelayType,
    kDelayTime,
    kDelayFeedback,
    kDelayMix,
    kReverbType,
    kReverbDecay,
    kReverbTone,
    kReverbMix,
    // LFOs (0.53)
    kLfo1Shape,
    kLfo1Rate,
    kLfo1Sync,
    kLfo1Retrig,
    kLfo1Dest,
    kLfo1Amount,
    kLfo2Shape,
    kLfo2Rate,
    kLfo2Sync,
    kLfo2Retrig,
    kLfo2Dest,
    kLfo2Amount,
};

namespace
{

constexpr const char* kPercHarmNames[organ::kPercHarmCount] = { "2nd", "3rd" };
constexpr const char* kRotorNames[organ::kRotorSpeedCount] = { "Slow", "Fast", "Stop" };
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
constexpr const char* kLfoDestNames[organ::kLfoDestCount] = {
    "Off", "Pitch", "Cutoff", "Resonance", "Drive", "Buzz", "Detune", "Percussion", "Vibrato", "Volume", "Pan",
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

// a drawbar: 0 .. 8, as on the organ
auto barFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return fmt::format("{:d}", static_cast<int>(std::lround(value * 8.0f))); };
}

// the filter envelope: -100 .. +100 %
auto bipolarPercent()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return fmt::format("{:+d} %", static_cast<int>(std::lround(value * 100.0f))); };
}

} // namespace

class GibborganVoice : public sdk::CustomSynthVoice<GibborganVoice, OrganParamId>
{
  public:
    // the host creates the voices with their number; voice 0 runs the
    // instrument's effects (see renderPostProcessAudio)
    explicit GibborganVoice(int index) : voiceIndex(index)
    {
        static uint32_t s_seed = 1;
        dsp.init(s_seed++);
    }

    ~GibborganVoice()
    {
        delete[] modMemory;
        delete[] reverbMemory;
        delete[] delayMemory;
    }

    // the effects' memory (rotary + chorus 20 KB, reverb 150 KB, delay 256 KB): taken here,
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
        dsp.renderModulated(params, bendForBlock(n), ctx.tempo, left.data(), right.data(), n);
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

    // the rotary speaker and chorus, then delay / reverb, once on the instrument's
    // mix (the host calls this on the first voice)
    void renderPostProcessAudio(const InstrumentVoiceContext& ctx, AudioBufferStereoRef outputBuffer) final
    {
        auto left = outputBuffer[0];
        auto right = outputBuffer[1];
        const int n = static_cast<int>(std::min(left.size(), right.size()));
        // the last resort when another voice runs the effects (normally voice 0 took the memory already)
        if (params.wantsModFx() && !mod.ready() && !modAllocFailed)
            takeModMemory();
        mod.process(params, left.data(), right.data(), n); // (only with its memory)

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

    organ::Params params;

  private:
    void takeModMemory()
    {
        modMemory = new (std::nothrow) uint8_t[organ::ModFx::kMemoryBytes];
        if (modMemory == nullptr)
            modAllocFailed = true;
        else
            mod.attach(modMemory);
    }
    // each effect takes its own memory, only once it is switched on (the
    // synths share one pool: a reverb alone needs less than half)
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
    // a switched-on effect still without memory (and not failed yet)
    bool fxMissing() const
    {
        return (params.reverbType != morph::kReverbOff && !fx.reverbReady() && !reverbAllocFailed) ||
               (params.delayType != morph::kDelayOff && !fx.delayReady() && !delayAllocFailed);
    }

    int voiceIndex = 0;
    organ::Voice dsp;
    organ::ModFx mod;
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

#define CP(id) (*OrganParamId::id)
#define ADD_FLOAT(id, field, ...)                                                                  \
    helper.addParam(CP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.field = *x; })
// a knob that switches an effect on: the effect's memory is taken now (outside the audio)
#define ADD_FX_FLOAT(id, field, ...)                                                               \
    helper.addParam(CP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x)                                    \
                    {                                                                              \
                        v.params.field = *x;                                                       \
                        v.effectsChanged();                                                        \
                    })
#define ADD_BAR(id, k, name, cc)                                                                   \
    helper.addParam(CP(id),                                                                        \
                    Param{ .displayName = name, .defaultValue = d.bar[k], .minValue = 0, .maxValue = 1, \
                           .midiCC = cc, .valueFormatter = barFormatter() },                       \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.bar[k] = *x; })
#define ADD_ENUM(id, field, names, def, name, after)                                               \
    helper.addParam(CP(id),                                                                        \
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

void GibborganVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<OrganParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<OrganParamId>::value + 1);
    ParamHelper<GibborganVoice> helper(metadata, paramHandlers);
    const organ::Params d; // the defaults

    // ---- drawbars
    ADD_BAR(kBar16, 0, "16'", *MidiCCs::kOscParam0);
    ADD_BAR(kBar8, 1, "8'", *MidiCCs::kOscParam0 + 1);
    ADD_BAR(kBar513, 2, "5 1/3'", *MidiCCs::kOscParam0 + 2);
    ADD_BAR(kBar4, 3, "4'", *MidiCCs::kOscParam0 + 3);
    ADD_BAR(kBar223, 4, "2 2/3'", *MidiCCs::kOscParam0 + 4);
    ADD_BAR(kBar2, 5, "2'", *MidiCCs::kOscParam0 + 5);
    ADD_BAR(kBar1, 6, "1'", *MidiCCs::kOscParam0 + 6);
    ADD_FLOAT(kShape, shape, .displayName = "Shape", .defaultValue = d.shape, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDetune, detune, .displayName = "Detune", .defaultValue = d.detune, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = createPercentFormatter());
    helper.addParam(CP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());

    // ---- percussion / click
    ADD_FLOAT(kPerc, perc, .displayName = "Percussion", .defaultValue = d.perc, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kPercDecay, percDecay, .displayName = "Perc time", .defaultValue = d.percDecay, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_ENUM(kPercHarm, percHarm, kPercHarmNames, d.percHarm, "Perc harmonic", (void)0);
    ADD_FLOAT(kClick, click, .displayName = "Key click", .defaultValue = d.click, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 10, .valueFormatter = createPercentFormatter());

    // ---- filter
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 60.0f,
              .maxValue = 18000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kKeyTrack, keyTrack, .displayName = "Key track", .defaultValue = d.keyTrack, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kVelBright, velBright, .displayName = "Vel bright", .defaultValue = d.velBright, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDrive, drive, .displayName = "Drive", .defaultValue = d.drive, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 11, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFAttack, fAttack, .displayName = "Flt attack", .defaultValue = d.fAttack, .minValue = 0.001f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kFDecay, fDecay, .displayName = "Flt decay", .defaultValue = d.fDecay, .minValue = 0.01f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kFSustain, fSustain, .displayName = "Flt sustain", .defaultValue = d.fSustain, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kFRelease, fRelease, .displayName = "Flt release", .defaultValue = d.fRelease, .minValue = 0.01f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kFEnvAmt, fEnvAmt, .displayName = "Flt env", .defaultValue = d.fEnvAmt, .minValue = -1, .maxValue = 1,
              .valueFormatter = bipolarPercent());

    // ---- amp: the house stab
    ADD_FLOAT(kAttack, attack, .displayName = "Attack", .defaultValue = d.attack, .minValue = 0.001f,
              .maxValue = 4.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvAttack,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kDecay, decay, .displayName = "Decay", .defaultValue = d.decay, .minValue = 0.01f, .maxValue = 6.0f,
              .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kAmpEnvDecay,
              .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kSustain, sustain, .displayName = "Sustain", .defaultValue = d.sustain, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kAmpEnvSustain, .valueFormatter = createPercentFormatter());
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

    // ---- rotary speaker / vibrato
    ADD_FX_FLOAT(kRotary, rotary, .displayName = "Rotary", .defaultValue = d.rotary, .minValue = 0, .maxValue = 1,
                 .midiCC = *MidiCCs::kOscParam0 + 12, .valueFormatter = createPercentFormatter());
    ADD_ENUM(kRotorSpeed, rotorSpeed, kRotorNames, d.rotorSpeed, "Speed", (void)0);
    ADD_FLOAT(kSlowRate, slowRate, .displayName = "Slow rate", .defaultValue = d.slowRate, .minValue = 0.2f,
              .maxValue = 3.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kLfo1Frequency,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kFastRate, fastRate, .displayName = "Fast rate", .defaultValue = d.fastRate, .minValue = 3.0f,
              .maxValue = 10.0f, .editCurve = Curve::kExponential, .midiCC = *MidiCCs::kLfo2Frequency,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kRamp, ramp, .displayName = "Ramp", .defaultValue = d.ramp, .minValue = 0.05f, .maxValue = 6.0f,
              .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    ADD_FLOAT(kVibDepth, vibDepth, .displayName = "Vibrato", .defaultValue = d.vibDepth, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kVibRate, vibRate, .displayName = "Vib rate", .defaultValue = d.vibRate, .minValue = 0.1f,
              .maxValue = 10.0f, .editCurve = Curve::kExponential, .valueFormatter = createFrequencyFormatter());

    // ---- chorus
    ADD_FX_FLOAT(kChorusMix, chorusMix, .displayName = "Chorus", .defaultValue = d.chorusMix, .minValue = 0,
                 .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 13, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kChorusRate, chorusRate, .displayName = "Chorus rate", .defaultValue = d.chorusRate,
              .minValue = 0.05f, .maxValue = 5.0f, .editCurve = Curve::kExponential,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kChorusDepth, chorusDepth, .displayName = "Chorus depth", .defaultValue = d.chorusDepth,
              .minValue = 0, .maxValue = 1, .valueFormatter = createPercentFormatter());

    // ---- delay / reverb (a plate on by default: the church)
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

    // ---- LFOs (one destination each)
#define ADD_LFO(n, i)                                                                              \
    ADD_ENUM(kLfo##n##Shape, lfo[i].shape, kLfoShapeNames, d.lfo[i].shape, "LFO" #n " shape", (void)0); \
    ADD_FLOAT(kLfo##n##Rate, lfo[i].rateHz, .displayName = "LFO" #n " rate", .defaultValue = d.lfo[i].rateHz, \
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,              \
              .valueFormatter = createFrequencyFormatter());                                       \
    ADD_ENUM(kLfo##n##Sync, lfo[i].sync, kLfoSyncNames, 0, "LFO" #n " sync", (void)0);              \
    helper.addParam(CP(kLfo##n##Retrig),                                                           \
                    Param{ .displayName = "LFO" #n " trig", .defaultValue = 0, .minValue = 0,       \
                           .maxValue = 2, .isEnum = true, .valueFormatter = enumFormatter(kLfoTrigNames) }, \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.lfo[i].trig = (uint8_t)toIndex(*x, 3); }); \
    ADD_ENUM(kLfo##n##Dest, lfo[i].dest, kLfoDestNames, organ::kLfoToOff, "LFO" #n " dest", (void)0); \
    ADD_FLOAT(kLfo##n##Amount, lfo[i].amount, .displayName = "LFO" #n " amount",                    \
              .defaultValue = d.lfo[i].amount, .minValue = -1, .maxValue = 1,                      \
              .valueFormatter = bipolarPercent())
    ADD_LFO(1, 0);
    ADD_LFO(2, 1);
#undef ADD_LFO

    // ---- layouts: layout33 drives the GibGob OS editor, the flat one the stock editor
    using E = EditorElement;
    auto el = [](OrganParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };
    using P = OrganParamId;

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the holy church rave look
          { .name = "Church", .shortName = "GibGob",
            .elements = { el(P::kBar8), el(P::kBar4), el(P::kShape), el(P::kPerc), el(P::kClick), el(P::kCutoff),
                          el(P::kReso), el(P::kDecay), el(P::kSustain), el(P::kRotary), el(P::kChorusMix),
                          el(P::kReverbMix) } },
          { .name = "Drawbars", .shortName = "Osc",
            .subsections = {
              { .name = "Drawbars", .elements = { el(P::kBar16), el(P::kBar8), el(P::kBar513), el(P::kBar4),
                                                  el(P::kBar223), el(P::kBar2), el(P::kBar1) } },
              { .name = "Voice", .elements = { el(P::kShape), el(P::kDetune), el(P::kTune), el(P::kFine) } },
            } },
          { .name = "Filter", .shortName = "Filter",
            .subsections = {
              { .elements = { el(P::kCutoff), el(P::kReso), el(P::kKeyTrack), el(P::kVelBright), el(P::kDrive) } },
            } },
          { .name = "Amp", .shortName = "Amp",
            .subsections = {
              { .name = "Stab", .elements = { el(P::kAttack), el(P::kDecay), el(P::kSustain), el(P::kRelease),
                                              el(P::kVelToAmp), el(P::kVolume), el(P::kPan) } },
              { .name = "Percussion", .elements = { el(P::kPerc), el(P::kPercDecay), el(P::kPercHarm),
                                                    el(P::kClick) } },
            } },
          { .name = "LFOs", .shortName = "LFO",
            .subsections = {
              { .name = "LFO 1", .elements = { el(P::kLfo1Shape), el(P::kLfo1Rate), el(P::kLfo1Sync),
                                               el(P::kLfo1Retrig), el(P::kLfo1Dest), el(P::kLfo1Amount) } },
              { .name = "LFO 2", .elements = { el(P::kLfo2Shape), el(P::kLfo2Rate), el(P::kLfo2Sync),
                                               el(P::kLfo2Retrig), el(P::kLfo2Dest), el(P::kLfo2Amount) } },
            } },
          { .name = "Filter env", .shortName = "Env",
            .subsections = {
              { .name = "Filter env", .elements = { el(P::kFAttack), el(P::kFDecay), el(P::kFSustain),
                                                    el(P::kFRelease), el(P::kFEnvAmt) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Rotary", .elements = { el(P::kRotary), el(P::kRotorSpeed), el(P::kSlowRate),
                                                el(P::kFastRate), el(P::kRamp), el(P::kVibDepth), el(P::kVibRate) } },
              { .name = "Chorus", .elements = { el(P::kChorusMix), el(P::kChorusRate), el(P::kChorusDepth) } },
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Cutoff", .modifiers = { { CP(kCutoff), 1.0f } },
                                            .bipolar = true };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Shape", .modifiers = { { CP(kShape), 1.0f } },
                                            .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Decay", .modifiers = { { CP(kDecay), 1.0f } },
                                            .bipolar = true };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Rotary", .modifiers = { { CP(kRotary), 1.0f } },
                                            .bipolar = false };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Percussion", .modifiers = { { CP(kPerc), 1.0f } },
                                            .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Reverb mix", .modifiers = { { CP(kReverbMix), 1.0f } },
                                            .bipolar = false };
    };

    metadata.instrumentTypeId = 64;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::GibborganVoice)
