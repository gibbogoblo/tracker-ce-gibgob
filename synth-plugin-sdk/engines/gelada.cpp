// HARMONKEY (was GELADA; code GELA, type 70) - GibGob OS synth plugin (.psyn): a chord synth,
// one note = one chord.
// Thin glue between the Polyend synth SDK and the DSP core in gelada/gelada_dsp.h
// (also used by the tests and the WAV previews).
// A note's chord: the lock sent with it (MIDI CC 14 = how many notes, CC 15..19 = the intervals
// of notes 2..6, from GibGob's Chord Canopy after dark), else the Type. The "Canopy" parameter
// only marks this as a chord synth for GibGob OS (no longer on any page; old patches keep it).
// The GibGob section is named "Harmonkey": the highland look (grass, a red heart, a mountain sky).
// MIT License, part of GibGob OS.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "gelada/gelada_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace polysynth
{

// Parameter ids are stored in saved patches: only ever add at the end.
enum class GelaParamId : int
{
    // chord
    kType = 0,
    kBalance,
    kDetune,
    kTune,
    kFine,
    kGlide,
    kCanopy,
    // wave
    kWave,
    kWaveSpread,
    kWaveEnv,
    kRaw,
    kStereo,
    // filter
    kFilterMode,
    kCutoff,
    kReso,
    kDrive,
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
constexpr const char* kDestNames[gelada::kDestCount] = {
    "Off", "Pitch", "Wave", "Balance", "Cutoff", "Detune", "Tremolo", "Pan",
};
constexpr const char* kDelayTypeNames[morph::kDelayTypeCount] = { "Off", "Digital", "Tape", "Ping-pong" };
constexpr const char* kDelayTimeNames[morph::kDelayTimeCount] = {
    "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2",
};
constexpr const char* kReverbTypeNames[morph::kReverbTypeCount] = { "Off", "Plate", "Dark", "Shimmer" };
constexpr const char* kFilterModeNames[gelada::kFilterModeCount] = { "Low pass", "Band pass", "High pass" };
constexpr const char* kRawNames[2] = { "Clean", "Raw" };
// how GibGob's Chord Canopy plays this synth (read by the firmware, not by the voice)
constexpr const char* kCanopyNames[2] = { "One note", "All notes" };
constexpr const char* kWaveNames[gelada::kWaves] = { "Sine", "Triangle", "Organ", "Saw",
                                                     "Square", "Pulse", "Vox", "Glass" };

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

auto typeFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    { return std::string(gelada::chordShapes()[toIndex(value, gelada::kTypeCount)].name); };
}

// the voicing Balance gives (as the 4-note Types have it)
auto balanceFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const float b = std::clamp(static_cast<float>(value), 0.0f, 1.0f);
        if (b < 0.005f)
            return std::string("Root only");
        if (b < 0.245f)
            return fmt::format("Fade {:d} %", static_cast<int>(std::lround(b * 400.0f)));
        if (b <= 0.75f)
        {
            const float pos = (b - 0.25f) * 6.0f; // 3 inversions
            const int k = static_cast<int>(pos + 0.25f);
            if (std::fabs(pos - std::round(pos)) > 0.25f)
                return fmt::format("Inv {:d}>{:d}", static_cast<int>(pos), static_cast<int>(pos) + 1);
            return k == 0 ? std::string("Root pos") : fmt::format("Inv {:d}", k);
        }
        if (b < 0.86f)
            return std::string("Drop 2");
        return std::string("Spread");
    };
}

auto waveFormatter()
{
    return [](const Patch& /*patch*/, Patch::paramvalue_t value)
    {
        const float w = std::clamp(static_cast<float>(value), 0.0f, 1.0f) * (gelada::kWaves - 1);
        const int a = static_cast<int>(w);
        const float f = w - static_cast<float>(a);
        if (f < 0.1f || a >= gelada::kWaves - 1)
            return std::string(kWaveNames[a]);
        if (f > 0.9f)
            return std::string(kWaveNames[a + 1]);
        return fmt::format("{}>{}", kWaveNames[a], kWaveNames[a + 1]);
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

// the next note's chord: the CCs arrive just before it (shared by the voices, which all hear them)
gelada::Lock& pendingLock()
{
    static gelada::Lock lock;
    return lock;
}

} // namespace

class GeladaVoice : public sdk::CustomSynthVoice<GeladaVoice, GelaParamId>
{
  public:
    explicit GeladaVoice(int index) : voiceIndex(index)
    {
        static uint32_t s_seed = 1;
        dsp.init(s_seed++);
        tablesOk = gelada::Tables::acquire();
    }

    ~GeladaVoice()
    {
        if (tablesOk)
            gelada::Tables::release();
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

    void onMidiEvent(const InstrumentVoiceContext& ctx, const MidiEvent& event) override
    {
        if (event.type == MidiEvent::Type::kControlChange &&
            gelada::lockCC(pendingLock(), event.data.controlChange.id, event.data.controlChange.value))
            return;
        sdk::CustomSynthVoice<GeladaVoice, GelaParamId>::onMidiEvent(ctx, event);
    }

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/, note_t note, float velocity, bool /*isLegatoStep*/) final
    {
        params.lock = pendingLock();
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

    gelada::Params params;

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
    bool tablesOk = false;
    gelada::Voice dsp;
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

#define GP(id) (*GelaParamId::id)
#define ADD_FLOAT(id, field, ...)                                                                  \
    helper.addParam(GP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.field = *x; })
#define ADD_FX_FLOAT(id, field, ...)                                                               \
    helper.addParam(GP(id), Param{ __VA_ARGS__ },                                                  \
                    [](auto& v, Patch::optional_paramvalue_t x)                                    \
                    {                                                                              \
                        v.params.field = *x;                                                       \
                        v.effectsChanged();                                                        \
                    })
#define ADD_ENUM(id, field, names, def, name, after)                                               \
    helper.addParam(GP(id),                                                                        \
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

void GeladaVoice::createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
{
    using namespace polysynth::sdk;
    using Curve = Patch::Metadata::Param::Curve;

    metadata.params.resize(enumutil::EnumMax<GelaParamId>::value + 1);
    metadata.params.shrink_to_fit();
    if (paramHandlers.empty())
        paramHandlers.resize(enumutil::EnumMax<GelaParamId>::value + 1);
    ParamHelper<GeladaVoice> helper(metadata, paramHandlers);
    const gelada::Params d;

    // ---- chord
    helper.addParam(GP(kType),
                    Param{ .displayName = "Type",
                           .defaultValue = static_cast<Patch::paramvalue_short_t>(d.type),
                           .minValue = 0,
                           .maxValue = gelada::kTypeCount - 1,
                           .isEnum = true,
                           .midiCC = *MidiCCs::kOscParam0,
                           .valueFormatter = typeFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x)
                    { v.params.type = static_cast<uint8_t>(toIndex(*x, gelada::kTypeCount)); });
    ADD_FLOAT(kBalance, balance, .displayName = "Balance", .defaultValue = d.balance, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 1, .valueFormatter = balanceFormatter());
    ADD_FLOAT(kDetune, detune, .displayName = "Detune", .defaultValue = d.detune, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 2, .valueFormatter = createPercentFormatter());
    helper.addParam(GP(kTune),
                    Param{ .displayName = "Tune", .defaultValue = 0.0f, .minValue = -24, .maxValue = 24,
                           .valueFormatter = createSemitoneFormatter() },
                    [](auto& v, Patch::optional_paramvalue_t x) { v.params.tune = std::round(*x); });
    ADD_FLOAT(kFine, fine, .displayName = "Fine", .defaultValue = 0.0f, .minValue = -100, .maxValue = 100,
              .valueFormatter = createCentsFormatter());
    ADD_FLOAT(kGlide, glide, .displayName = "Glide", .defaultValue = d.glide, .minValue = 0, .maxValue = 1.0f,
              .editCurve = Curve::kExponential, .valueFormatter = createTimeFormatter());
    helper.addParam(GP(kCanopy),
                    Param{ .displayName = "Canopy", .defaultValue = 0, .minValue = 0, .maxValue = 1, .isEnum = true,
                           .valueFormatter = enumFormatter(kCanopyNames) },
                    [](auto& /*v*/, Patch::optional_paramvalue_t /*x*/) {});

    // ---- wave
    ADD_FLOAT(kWave, wave, .displayName = "Wave", .defaultValue = d.wave, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 3, .valueFormatter = waveFormatter());
    ADD_FLOAT(kWaveSpread, waveSpread, .displayName = "Wave spread", .defaultValue = d.waveSpread, .minValue = 0,
              .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 4, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kWaveEnv, waveEnv, .displayName = "Wave env", .defaultValue = d.waveEnv, .minValue = -1, .maxValue = 1,
              .valueFormatter = bipolarPercent());
    ADD_ENUM(kRaw, raw, kRawNames, d.raw, "Reading", (void)0);
    ADD_FLOAT(kStereo, stereo, .displayName = "Stereo", .defaultValue = d.stereo, .minValue = 0, .maxValue = 1,
              .valueFormatter = createPercentFormatter());

    // ---- filter
    ADD_ENUM(kFilterMode, filterMode, kFilterModeNames, d.filterMode, "Filter", (void)0);
    ADD_FLOAT(kCutoff, cutoff, .displayName = "Cutoff", .defaultValue = d.cutoff, .minValue = 40.0f,
              .maxValue = 18000.0f, .editCurve = Curve::kExponentialSteep, .midiCC = *MidiCCs::kFilterCutoff,
              .valueFormatter = createFrequencyFormatter());
    ADD_FLOAT(kReso, reso, .displayName = "Resonance", .defaultValue = d.reso, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kFilterResonance, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kDrive, drive, .displayName = "Drive", .defaultValue = d.drive, .minValue = 0, .maxValue = 1,
              .midiCC = *MidiCCs::kOscParam0 + 5, .valueFormatter = createPercentFormatter());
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

    // ---- LFOs (LFO 1: a slow drift through the table)
    ADD_ENUM(kLfo1Shape, lfo[0].shape, kLfoShapeNames, d.lfo[0].shape, "LFO1 shape", (void)0);
    ADD_FLOAT(kLfo1Rate, lfo[0].rateHz, .displayName = "LFO1 rate", .defaultValue = d.lfo[0].rateHz,
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kLfo1Frequency, .valueFormatter = rateFormatter());
    ADD_ENUM(kLfo1Sync, lfo[0].sync, kSyncNames, d.lfo[0].sync, "LFO1 sync", (void)0);
    ADD_ENUM(kLfo1Trig, lfo[0].trig, kTrigNames, d.lfo[0].trig, "LFO1 trig", (void)0);
    ADD_ENUM(kLfo1Dest, lfo[0].dest, kDestNames, d.lfo[0].dest, "LFO1 dest", (void)0);
    ADD_FLOAT(kLfo1Amount, lfo[0].amount, .displayName = "LFO1 amount", .defaultValue = d.lfo[0].amount,
              .minValue = -1, .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 6, .valueFormatter = bipolarPercent());
    ADD_ENUM(kLfo2Shape, lfo[1].shape, kLfoShapeNames, d.lfo[1].shape, "LFO2 shape", (void)0);
    ADD_FLOAT(kLfo2Rate, lfo[1].rateHz, .displayName = "LFO2 rate", .defaultValue = d.lfo[1].rateHz,
              .minValue = 0.02f, .maxValue = 40.0f, .editCurve = Curve::kExponential,
              .midiCC = *MidiCCs::kLfo2Frequency, .valueFormatter = rateFormatter());
    ADD_ENUM(kLfo2Sync, lfo[1].sync, kSyncNames, d.lfo[1].sync, "LFO2 sync", (void)0);
    ADD_ENUM(kLfo2Trig, lfo[1].trig, kTrigNames, d.lfo[1].trig, "LFO2 trig", (void)0);
    ADD_ENUM(kLfo2Dest, lfo[1].dest, kDestNames, d.lfo[1].dest, "LFO2 dest", (void)0);
    ADD_FLOAT(kLfo2Amount, lfo[1].amount, .displayName = "LFO2 amount", .defaultValue = d.lfo[1].amount,
              .minValue = -1, .maxValue = 1, .midiCC = *MidiCCs::kOscParam0 + 7, .valueFormatter = bipolarPercent());

    // ---- effects
    ADD_FX_FLOAT(kChorus, chorus, .displayName = "Chorus", .defaultValue = d.chorus, .minValue = 0, .maxValue = 1,
                 .midiCC = *MidiCCs::kOscParam0 + 8, .valueFormatter = createPercentFormatter());
    ADD_FLOAT(kChorusRate, chorusRate, .displayName = "Chorus rate", .defaultValue = d.chorusRate, .minValue = 0.05f,
              .maxValue = 6.0f, .editCurve = Curve::kExponential, .valueFormatter = rateFormatter());
    ADD_FLOAT(kChorusDepth, chorusDepth, .displayName = "Chorus depth", .defaultValue = d.chorusDepth, .minValue = 0,
              .maxValue = 1, .valueFormatter = createPercentFormatter());
    ADD_FX_FLOAT(kTape, tape, .displayName = "Tape", .defaultValue = d.tape, .minValue = 0, .maxValue = 1,
                 .midiCC = *MidiCCs::kOscParam0 + 9, .valueFormatter = createPercentFormatter());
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

    // ---- layouts: layout33 drives the GibGob OS editor, the flat one the stock editor
    using E = EditorElement;
    auto el = [](GelaParamId id) { return E{ .type = E::Type::kParam, .id = *id }; };

    metadata.layout33 = Patch::Metadata::EditorLayout{
        .sections = {
          // the GibGob editor's Main page; its name picks the highland look
          { .name = "Harmonkey", .shortName = "GibGob",
            .elements = { el(GelaParamId::kWave), el(GelaParamId::kWaveSpread), el(GelaParamId::kBalance),
                          el(GelaParamId::kDetune), el(GelaParamId::kCutoff), el(GelaParamId::kReso),
                          el(GelaParamId::kFilterEnv), el(GelaParamId::kDecay), el(GelaParamId::kRelease),
                          el(GelaParamId::kLfo1Amount), el(GelaParamId::kChorus), el(GelaParamId::kReverbMix) } },
          // the oscillators: one group with a Wave row, so the editor draws the morphed wave big
          { .name = "Oscillators", .shortName = "Osc",
            .subsections = {
              { .name = "Wave", .elements = { el(GelaParamId::kWave), el(GelaParamId::kWaveSpread),
                                              el(GelaParamId::kWaveEnv), el(GelaParamId::kRaw),
                                              el(GelaParamId::kDetune), el(GelaParamId::kStereo) } },
            } },
          // the voice: the chord a plain note plays (the Canopy after dark sets its own) and the pitch
          { .name = "Voice", .shortName = "Env",
            .subsections = {
              { .name = "Voice", .elements = { el(GelaParamId::kType), el(GelaParamId::kBalance) } },
              { .name = "Pitch", .elements = { el(GelaParamId::kTune), el(GelaParamId::kFine),
                                               el(GelaParamId::kGlide) } },
            } },
          { .name = "Filter", .shortName = "Filter",
            .subsections = {
              { .name = "Filter", .elements = { el(GelaParamId::kFilterMode), el(GelaParamId::kCutoff),
                                                el(GelaParamId::kReso), el(GelaParamId::kDrive),
                                                el(GelaParamId::kKeyTrack) } },
              { .name = "Envelope", .elements = { el(GelaParamId::kFilterEnv), el(GelaParamId::kFilterAttack),
                                                  el(GelaParamId::kFilterDecay) } },
            } },
          { .name = "Amp", .shortName = "Amp",
            .subsections = {
              { .name = "Envelope", .elements = { el(GelaParamId::kAttack), el(GelaParamId::kDecay),
                                                  el(GelaParamId::kSustain), el(GelaParamId::kRelease) } },
              { .name = "Out", .elements = { el(GelaParamId::kVelocity), el(GelaParamId::kVolume),
                                             el(GelaParamId::kPan) } },
            } },
          { .name = "LFOs", .shortName = "LFO",
            .subsections = {
              { .name = "LFO 1", .elements = { el(GelaParamId::kLfo1Shape), el(GelaParamId::kLfo1Rate),
                                               el(GelaParamId::kLfo1Sync), el(GelaParamId::kLfo1Trig),
                                               el(GelaParamId::kLfo1Dest), el(GelaParamId::kLfo1Amount) } },
              { .name = "LFO 2", .elements = { el(GelaParamId::kLfo2Shape), el(GelaParamId::kLfo2Rate),
                                               el(GelaParamId::kLfo2Sync), el(GelaParamId::kLfo2Trig),
                                               el(GelaParamId::kLfo2Dest), el(GelaParamId::kLfo2Amount) } },
            } },
          { .name = "Effects", .shortName = "FX",
            .subsections = {
              { .name = "Chorus", .elements = { el(GelaParamId::kChorus), el(GelaParamId::kChorusRate),
                                                el(GelaParamId::kChorusDepth), el(GelaParamId::kTape),
                                                el(GelaParamId::kWidth) } },
              { .name = "Delay", .elements = { el(GelaParamId::kDelayType), el(GelaParamId::kDelayTime),
                                               el(GelaParamId::kDelayFeedback), el(GelaParamId::kDelayMix) } },
              { .name = "Reverb", .elements = { el(GelaParamId::kReverbType), el(GelaParamId::kReverbDecay),
                                                el(GelaParamId::kReverbTone), el(GelaParamId::kReverbMix) } },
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
        macros[0] = Patch::Metadata::Macro{ .displayName = "Balance", .modifiers = { { GP(kBalance), 1.0f } }, .bipolar = true };
        macros[1] = Patch::Metadata::Macro{ .displayName = "Wave", .modifiers = { { GP(kWave), 1.0f } }, .bipolar = true };
        macros[2] = Patch::Metadata::Macro{ .displayName = "Cutoff", .modifiers = { { GP(kCutoff), 1.0f } }, .bipolar = true };
        macros[3] = Patch::Metadata::Macro{ .displayName = "Detune", .modifiers = { { GP(kDetune), 1.0f } }, .bipolar = false };
        macros[4] = Patch::Metadata::Macro{ .displayName = "Reverb mix",
                                            .modifiers = { { GP(kReverbMix), 1.0f } },
                                            .bipolar = false };
        macros[5] = Patch::Metadata::Macro{ .displayName = "Decay", .modifiers = { { GP(kDecay), 1.0f } }, .bipolar = true };
    };

    metadata.instrumentTypeId = 70;
    metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
}

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::GeladaVoice)
