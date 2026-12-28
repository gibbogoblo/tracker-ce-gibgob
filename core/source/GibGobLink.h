#pragma once
#include "interruptsControl.h"
extern "C" uint32_t linkTake();
extern "C" void linkReply(const uint8_t*);

static void serviceLink(Synth& synth)
{
    const uint32_t word = linkTake();
    if (!word) return;
    const int op = (word & 15) - 1;
    const int index = (word >> 4) & 127;
    const int value = (word >> 11) & 127;
    const unsigned token = word >> 18;
    uint8_t out[36] = {240, 125, 'G', 'G', 1, (uint8_t)op};
    out[35] = 247;
    auto put = [&](int pos, unsigned n) {
        out[pos] = n & 127;
        out[pos+1] = (n >> 7) & 127;
    };
    static const void* selected;
    static unsigned key;
    static int selectedId;
    if (op <= 2)
    {
        if (op == 1 && sequencer.isStop()) sequencer.playPattern();
        if (op == 2 && !sequencer.isStop()) sequencer.stop();
        DISABLE_AUDIO_INTERRUPTS();
        auto h = audioprof::liveHistory();
        ENABLE_AUDIO_INTERRUPTS();
        put(6, h.peak);
        put(8, h.late);
        for (int i = 0; i < 3; ++i) put(10 + 2*i, h.skipped[i]);
        put(16, h.blocks);
        out[18] = !sequencer.isStop();
        out[19] = audioprof::enabled();
        out[20] = 72;
        out[21] = 6; // retain Link 2 compatibility
        out[23] = 11;
        out[22] = mtConfig.common.usbAudioMode;
    }
    else
    {
        int part = (op-3)%3;
        out[6] = index;
        if (synth.hasPatch(part))
        {
            auto& patch = synth.getPatch(part);
            auto& params = patch.getMetadata().params;
            if (index < (int)params.size() &&
                (op < 6 || (selected == &patch && token == key && key &&
                            selectedId == part*128 + index)))
            {
                if (op >= 6)
                {
                    DISABLE_AUDIO_INTERRUPTS();
                    patch.setParamValueEditMapped(index, value / 127.f,
                        polysynth::Patch::ParamChangeSource::kKnob);
                    ENABLE_AUDIO_INTERRUPTS();
                    synth.setPatchDirty(part);
                }
                auto v = patch.getParamValueEditMapped(index);
                if (v && *v >= 0.f && *v <= 1.f)
                {
                    selected = &patch;
                    selectedId = part*128 + index;
                    key = key % 16383 + 1;
                    out[7] = (uint8_t)(*v * 127 + 0.5f);
                    put(8, key);
                    auto name = synth.getParamFullName(part, index);
                    for (int i = 0; i < 25 && i < (int)name.size(); ++i)
                        out[10+i] = name[i] >= 32 && name[i] < 127 ? name[i] : ' ';
                }
            }
        }
        if (!out[8] && !out[9]) selected = nullptr;
    }
    linkReply(out);
}
