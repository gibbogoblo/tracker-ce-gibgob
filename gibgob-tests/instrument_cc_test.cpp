// The synth host's MIDI routing for chord synths (Harmonkey): the chord lock CCs (14 = notes,
// 15..19 = intervals) must reach the voices, as the Mini sends them before a note. Before 0.71
// InstrumentImpl kept every CC that no parameter took, so the lock never arrived and Harmonkey
// played its Type chord whatever the Chord Canopy asked. Built against the real InstrumentImpl.
#include "instrument/InstrumentImpl.h"
#include "instrument/InstrumentTypeRegistry.h"

#include <cstdio>
#include <vector>

using namespace polysynth;

static std::vector<std::pair<int, int>> g_cc[2]; // per voice: (cc, value) received
static int g_notes = 0;

// a patch with one parameter (Type, on CC 20): enough for the host's MIDI routing
class TestPatch final : public Patch
{
  public:
    Metadata meta;
    Sequencer seq{};
    optional_paramvalue_t value[4]{};
    optional_paramvalue_t getParamValue(int id) const override { return value[id & 3]; }
    tiny_optional<float> getParamValueEditMapped(int id) const override
    {
        return value[id & 3] ? tiny_optional<float>(*value[id & 3] / 10.0f) : tiny_optional<float>();
    }
    void setParamValueEditMapped(int id, tiny_optional<float> v, ParamChangeSource) override
    {
        if (v)
            value[id & 3] = *v * 10.0f;
    }
    optional_paramvalue_t getParamFinalValue(int id) const override { return value[id & 3]; }
    void setParamValue(int id, optional_paramvalue_t v, ParamChangeSource) override { value[id & 3] = v; }
    void subscribeParamUpdates(std::weak_ptr<ParamChangeListener>) override {}
    void unsubscribeParamUpdates(const ParamChangeListener&) override {}
    void startBatchUpdate() override {}
    void finishBatchUpdate() override {}
    optional_paramvalue_t getMacroValue(int) const override { return {}; }
    void setMacroValue(int, optional_paramvalue_t, tiny_optional<int>) override {}
    void setMacroModifier(int, int, tiny_optional<int>) override {}
    void setMacroModifierAmount(int, int, float) override {}
    tiny_optional<float> getMacroModifierAmount(int, int) override { return {}; }
    void clearMacroModifiers() override {}
    void changeMacroModifierAmount(int, int, paramvalue_t) override {}
    void setMacroBipolar(int, bool) override {}
    void setMacroDisplayName(int, std::string) override {}
    const Sample* getSample(int) const override { return nullptr; }
    LoadStatus loadSample(int, const std::string&) override { return {}; }
    const Metadata& getMetadata() const override { return meta; }
    const Sequencer& getSequencer() const override { return seq; }
    void setSequence(const Sequencer::Sequence&, int) override {}
    void setSequencerConfig(const Sequencer::Config&) override {}
};

class RecVoice : public InstrumentVoice
{
  public:
    explicit RecVoice(int i) : idx(i) {}
    void onMidiEvent(const InstrumentVoiceContext&, const MidiEvent& e) override
    {
        if (e.type == MidiEvent::Type::kControlChange)
            g_cc[idx & 1].push_back({ e.data.controlChange.id, e.data.controlChange.value });
        if (e.type == MidiEvent::Type::kNoteOn)
            g_notes++;
    }
    void onParamChange(int, Patch::optional_paramvalue_t) override {}
    bool isActive() override { return false; }
    bool handlesNote(note_t) override { return false; }
    bool handlesAnyNote() override { return false; }
    tiny_optional<note_t> getLastNote() override { return {}; }
    tiny_optional<float> getCurrentNoteVelocity() override { return {}; }
    int idx;
};

int main()
{
    int fails = 0;
    auto registry = std::make_shared<InstrumentTypeRegistry>();
    auto type = std::make_unique<InstrumentType>();
    type->name = "chordtest";
    type->createMetadata = [](Patch&, Patch::Metadata& m)
    {
        m.instrumentTypeId = 70;
        Patch::Metadata::Param type{ .displayName = "Type", .defaultValue = 0, .minValue = 0, .maxValue = 10,
                                     .isEnum = true, .midiCC = 20 };
        m.params.push_back(type);
    };
    type->createVoice = [](int i) { return std::unique_ptr<InstrumentVoice>(new RecVoice(i)); };
    registry->addInstrumentType(70, std::move(type));
    auto inst = InstrumentImpl::create(70, registry);
    auto patch = std::make_shared<TestPatch>();
    registry->getInstrumentType(70)->createMetadata(*patch, patch->meta);
    inst->assignPatch(patch);
    inst->setVoiceCount(2);

    auto cc = [&](int id, int v)
    {
        MidiEvent e{ .type = MidiEvent::Type::kControlChange, .channel = 0,
                     .data = MidiEvent::Data{ .controlChange = { .id = (uint8_t)id, .value = (uint8_t)v } } };
        inst->onMidiEvent(e, MidiSource::Type::kExternalPort, 0);
    };
    // the lock for a minor triad, then the note
    cc(15, 3);
    cc(16, 7);
    cc(14, 3);
    for (int v = 0; v < 2; v++)
    {
        const bool got = g_cc[v].size() == 3 && g_cc[v][0] == std::make_pair(15, 3) &&
                         g_cc[v][1] == std::make_pair(16, 7) && g_cc[v][2] == std::make_pair(14, 3);
        printf("voice %d got %d lock CCs%s\n", v, (int)g_cc[v].size(), got ? "" : "  <- FAIL");
        if (!got)
            fails++;
    }
    // a CC a parameter takes still sets the parameter, and is not handed on
    g_cc[0].clear();
    g_cc[1].clear();
    cc(20, 127);
    const auto t = patch->getParamValue(0);
    if (!t || *t < 9.5f || !g_cc[0].empty())
    {
        printf("FAIL: a mapped CC (Type, CC 20) %s\n", g_cc[0].empty() ? "did not set its parameter" : "leaked to the voices");
        fails++;
    }
    // other unmapped CCs stay with the host as before
    cc(7, 100);
    cc(21, 5);
    if (!g_cc[0].empty())
    {
        printf("FAIL: an unrelated CC reached the voices\n");
        fails++;
    }
    printf(fails ? "INSTRUMENT CC TEST FAILED\n" : "INSTRUMENT CC TEST PASSED\n");
    return fails ? 1 : 0;
}
