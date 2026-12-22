// From the repository root:
// g++ -std=c++20 -O2 -Isynth-plugin-sdk/engines gibgob-tests/audio_regression.cpp -o /tmp/audio_test && /tmp/audio_test
#include "../core/libs/Audio/synth_part_clip.h"
#include "chillamang/chill_dsp.h"
#include "gibborgan/organ_dsp.h"
#include "gorillagrain/grain_dsp.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

template<class Voice, class Params>
void checkPan()
{
    double centre = 0;
    for (float pan : {0.f, -1.f, 1.f, -0.5f, 0.5f})
    {
        Voice v;
        v.init(17);
        Params p;
        p.pan = pan;
        v.noteOn(p, 60, 0.8f);
        double a = 0, b = 0;
        for (int k = 0; k < 64; ++k)
        {
            float l[128]{}, r[128]{};
            v.render(p, 0, l, r, 128);
            for (int i = 0; i < 128; ++i)
            {
                a += l[i] * l[i];
                b += r[i] * r[i];
            }
        }
        if (pan == 0)
        {
            centre = a + b;
            assert(centre > 0 && std::abs(a - b) < centre * 1e-4);
        }
        assert(std::abs(a + b - centre) < centre * 0.001);
        assert(pan != -1 || b == 0);
        assert(pan != 1 || a == 0);
    }
}

static void checkDelay()
{
    std::vector<int16_t> memory(morph::Fx::kDelayBytes / 2, 12345);
    morph::Fx fx;
    fx.attachDelay(memory.data());
    morph::Params p;
    p.reverbType = morph::kReverbOff;
    p.delayTime = 8; // quarter note at 120 BPM
    p.delayFeedback = 0;
    p.delayMix = 1;
    float mod[4]{};
    for (int pass = 0; pass < 3; ++pass)
    {
        p.delayType = morph::kDelayDigital;
        for (int block = 0; block < 530; ++block)
        {
            float l[128]{}, r[128]{};
            if (block == 0 && pass != 1)
                l[0] = 0.5f;
            if (pass == 0 && block == 529)
                r[80] = 0.5f; // queued echo must not survive bypass
            fx.process(p, 120, mod, l, r, 128);
            for (int i = 0; i < 128; ++i)
            {
                const int t = block * 128 + i;
                assert(pass == 0 || r[i] == 0);
                if (pass == 1 || (t > 0 && t < 22050))
                    assert(l[i] == 0);
                if (pass != 1 && t == 22050)
                    assert(l[i] > 0.4f);
            }
        }
        p.delayType = morph::kDelayOff;
        fx.process(p, 120, mod, nullptr, nullptr, 0);
    }
}

static void checkShortLoop()
{
    for (int frames = 2; frames <= 9; ++frames)
        for (float reverse : {0.f, 1.f})
        {
            std::vector<int16_t> wave(frames, 12000);
            grain::Source src{wave.data(), (uint32_t)frames, 1, 4.f, 60.f};
            grain::Params p;
            p.reverse = reverse;
            p.spray = 1;
            p.density = 100;
            p.scan = -2;
            grain::Voice v;
            v.init(17);
            v.noteOn(p, src, 96, 1);
            for (int k = 0; k < 64; ++k)
            {
                float l[128], r[128];
                v.render(p, 120, 0, l, r, 128);
                assert(v.repairs == 0);
                assert(v.playhead() >= 0 && v.playhead() < 1);
            }
        }
}

static void checkMixer()
{
    auto reference = [](float x) {
        x = std::clamp(x, -1.5f, 1.5f);
        return (int16_t)(std::clamp(x - x*x*x*(1.f/6.72f), -1.f, 1.f) * INT16_MAX);
    };
    float l[128], r[128];
    int16_t send[128], a[128], b[128];
    for (int i = 0; i < 128; ++i)
    {
        l[i] = (i - 64) / 22.f;
        r[i] = std::cos(i * 0.17f);
    }
    for (float gain : {0.f, 0.25f, 1.f, 2.f})
    {
        part_clip::stereoPart<128>(l, r, gain, send, a, b);
        for (int i = 0; i < 128; ++i)
        {
            assert(send[i] == reference((l[i] + r[i]) * 0.5f));
            assert(a[i] == reference(l[i] * gain));
            assert(b[i] == reference(r[i] * gain));
        }
    }
}

int main()
{
    checkMixer();
    checkPan<chill::Voice, chill::Params>();
    checkPan<organ::Voice, organ::Params>();
    checkDelay();
    checkShortLoop();
    puts("Audio regression tests passed");
}
