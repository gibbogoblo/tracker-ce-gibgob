// MANDRILL F previews: WAV files of the DSP the Mini runs.
//   g++ -O2 -std=c++20 -I.. preview.cpp -o p && ./p <dir>
#include "mandrillf/mandrillf_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace manf;

static void writeWav(const std::string& path, const std::vector<float>& l, const std::vector<float>& r)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return;
    const uint32_t n = (uint32_t)l.size(), bytes = n * 4;
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16(2);
    u32(44100);
    u32(44100 * 4);
    u16(4);
    u16(16);
    fwrite("data", 1, 4, f);
    u32(bytes);
    for (uint32_t i = 0; i < n; ++i)
    {
        const int16_t a = (int16_t)lrintf(std::fmax(-1.0f, std::fmin(1.0f, l[i])) * 32767.0f);
        const int16_t b = (int16_t)lrintf(std::fmax(-1.0f, std::fmin(1.0f, r[i])) * 32767.0f);
        fwrite(&a, 2, 1, f);
        fwrite(&b, 2, 1, f);
    }
    fclose(f);
    printf("wrote %s\n", path.c_str());
}

struct Event
{
    float at, len;
    int note;
    float vel;
};

static void render(const std::string& path, const Params& p, std::vector<Event> ev, float seconds, float bpm)
{
    std::sort(ev.begin(), ev.end(), [](const Event& a, const Event& b) { return a.at < b.at; });
    const int total = (int)(seconds * 44100);
    std::vector<float> L(total, 0.0f), R(total, 0.0f);
    static constexpr int kVoices = 6;
    Voice v[kVoices];
    int owner[kVoices];
    float offAt[kVoices];
    for (int k = 0; k < kVoices; ++k)
    {
        v[k].init(k + 5);
        owner[k] = -1;
        offAt[k] = 1e9f;
    }
    std::vector<uint8_t> modMem(monk::ModFx::kMemoryBytes), revMem(morph::Fx::kReverbBytes),
      dlyMem(morph::Fx::kDelayBytes);
    monk::ModFx mod;
    mod.attach(modMem.data());
    morph::Fx fx;
    fx.attachReverb(revMem.data());
    fx.attachDelay(dlyMem.data());
    morph::Params fp;
    p.fillFx(fp);
    monk::Params mp;
    p.fillMod(mp);
    float fxMod[4] = {};
    size_t next = 0;
    int rr = 0;
    for (int s = 0; s < total; s += 64)
    {
        const float t = s / 44100.0f;
        while (next < ev.size() && ev[next].at <= t)
        {
            int k = -1;
            for (int j = 0; j < kVoices && k < 0; ++j)
                if (!v[j].active())
                    k = j;
            if (k < 0)
                k = rr++ % kVoices;
            v[k].noteOn(p, (float)ev[next].note, ev[next].vel);
            owner[k] = (int)next;
            offAt[k] = ev[next].at + ev[next].len;
            ++next;
        }
        for (int k = 0; k < kVoices; ++k)
            if (owner[k] >= 0 && t >= offAt[k])
            {
                v[k].noteOff(p);
                owner[k] = -1;
            }
        const int n = std::min(64, total - s);
        for (auto& x : v)
            x.render(p, 0.0f, bpm, &L[s], &R[s], n);
        mod.process(mp, &L[s], &R[s], n);
        fx.process(fp, bpm, fxMod, &L[s], &R[s], n);
    }
    writeWav(path, L, R);
}

static Params quiet()
{
    Params p;
    p.chorus = 0.0f;
    p.reverbMix = 0.0f;
    return p;
}

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    const float bpm = 140.0f, beat = 60.0f / bpm, six = beat / 4.0f;

    // 1. growl bass: Stack, op 4 feeding back, fold and drive, the LFO on the Index (1/8 wobble)
    {
        Params p = quiet();
        p.algorithm = kAlgStack;
        p.op[0] = OpParams{ kRatioOne, 1.0f, kDecayHold, kShapeSine };
        p.op[1] = OpParams{ 3, 0.7f, kDecayHold, kShapeSine };
        p.op[2] = OpParams{ 7, 0.5f, kDecayHold, kShapeHalf };
        p.op[3] = OpParams{ 1, 0.6f, kDecayHold, kShapeSine };
        p.index = 0.45f;
        p.feedback = 0.45f;
        p.fold = 0.35f;
        p.drive = 0.5f;
        p.cutoff = 1400.0f;
        p.reso = 0.3f;
        p.filterEnv = 0.4f;
        p.filterDecay = 0.2f;
        p.decay = 0.3f;
        p.sustain = 0.8f;
        p.release = 0.08f;
        p.lfo[0] = LfoParams{ morph::kLfoSine, 0.0f, 7, morph::kLfoTrigRetrig, kDestIndex, 0.6f };
        p.volume = 0.45f;
        std::vector<Event> ev;
        const int notes[8] = { 31, 31, 34, 31, 29, 31, 36, 34 };
        const int at[8] = { 0, 3, 6, 8, 10, 12, 14, 15 };
        for (int bar = 0; bar < 2; ++bar)
            for (int k = 0; k < 8; ++k)
                ev.push_back({ (bar * 16 + at[k]) * six, (k == 2 || k == 6 ? 2.0f : 1.4f) * six, notes[k], 0.8f + 0.2f * (k % 2) });
        render(dir + "/mandrillf_growl_bass.wav", p, ev, 32 * six + 1.0f, bpm);
    }
    // 2. metal bells: Bells, op 4 at an inharmonic ratio striking three carriers; delay and plate
    {
        Params p;
        p.algorithm = kAlgBells;
        p.op[0] = OpParams{ kRatioOne, 0.8f, 1.6f, kShapeSine };
        p.op[1] = OpParams{ 10, 0.45f, 1.1f, kShapeSine };  // x2.72~
        p.op[2] = OpParams{ 12, 0.4f, 0.8f, kShapeSine };   // x3.14~
        p.op[3] = OpParams{ 19, 0.7f, 0.35f, kShapeSine };  // x6.28~
        p.index = 0.55f;
        p.filterMode = kFilterOff;
        p.attack = 0.001f;
        p.decay = 2.0f;
        p.sustain = 0.0f;
        p.release = 1.2f;
        p.delayType = morph::kDelayPingPong;
        p.delayTime = 5;
        p.delayMix = 0.25f;
        p.reverbMix = 0.3f;
        std::vector<Event> ev;
        const int mel[8] = { 72, 79, 75, 82, 77, 72, 84, 79 };
        for (int k = 0; k < 8; ++k)
            ev.push_back({ k * beat, beat * 0.5f, mel[k], 0.6f + 0.05f * k });
        render(dir + "/mandrillf_metal_bells.wav", p, ev, 8 * beat + 3.0f, bpm);
    }
    // 3. FM drums: Spike, the Punch dropping 36 semitones, noise op for the snap
    {
        Params p = quiet();
        p.algorithm = kAlgSpike;
        p.op[0] = OpParams{ kRatioOne, 1.0f, kDecayHold, kShapeSine };
        p.op[1] = OpParams{ 4, 0.6f, 0.06f, kShapeSine };
        p.op[2] = OpParams{ 31, 0.5f, 0.04f, kShapeNoise };
        p.op[3] = OpParams{ 0, 0.0f, 0.1f, kShapeSine };
        p.index = 0.6f;
        p.punch = 36.0f;
        p.punchTime = 0.045f;
        p.drive = 0.55f;
        p.filterMode = kFilterOff;
        p.attack = 0.001f;
        p.decay = 0.28f;
        p.sustain = 0.0f;
        p.release = 0.1f;
        std::vector<Event> ev;
        const int hits[10] = { 0, 3, 6, 8, 10, 16, 19, 22, 26, 30 };
        for (int k = 0; k < 10; ++k)
            ev.push_back({ hits[k] * six, six, (k % 5 == 3) ? 43 : 33, k % 5 == 0 ? 1.0f : 0.75f });
        render(dir + "/mandrillf_fm_drums.wav", p, ev, 32 * six + 1.0f, bpm);
    }
    // 4. scream lead: Loop (op 1 feeds back into op 4), fold, glide, vibrato
    {
        Params p = quiet();
        p.algorithm = kAlgLoop;
        p.op[0] = OpParams{ kRatioOne, 1.0f, kDecayHold, kShapeSine };
        p.op[1] = OpParams{ 7, 0.6f, kDecayHold, kShapeSine };
        p.op[2] = OpParams{ 3, 0.4f, kDecayHold, kShapeSquare };
        p.op[3] = OpParams{ 5, 0.5f, kDecayHold, kShapeSine };
        p.index = 0.5f;
        p.feedback = 0.55f;
        p.fold = 0.45f;
        p.drive = 0.3f;
        p.glide = 0.08f;
        p.cutoff = 4500.0f;
        p.reso = 0.25f;
        p.lfo[0] = LfoParams{ morph::kLfoSine, 5.5f, 0, morph::kLfoTrigFree, kDestPitch, 0.06f };
        p.delayType = morph::kDelayDigital;
        p.delayTime = 7;
        p.delayMix = 0.2f;
        p.reverbMix = 0.15f;
        std::vector<Event> ev;
        const int mel[8] = { 69, 72, 74, 76, 74, 72, 79, 76 };
        const float len[8] = { 2, 2, 4, 2, 2, 2, 6, 6 };
        float at = 0;
        for (int k = 0; k < 8; ++k)
        {
            ev.push_back({ at * six, len[k] * six * 0.95f, mel[k], 0.85f });
            at += len[k];
        }
        render(dir + "/mandrillf_scream_lead.wav", p, ev, at * six + 2.0f, bpm);
    }
    // 5. index sweep pad: Branch, slow LFOs on the Index and the detune, chorus and dark reverb
    {
        Params p;
        p.algorithm = kAlgBranch;
        p.op[0] = OpParams{ kRatioOne, 0.8f, kDecayHold, kShapeSine };
        p.op[1] = OpParams{ 7, 0.5f, kDecayHold, kShapeHalf };
        p.op[2] = OpParams{ 3, 0.6f, kDecayHold, kShapeSine };
        p.op[3] = OpParams{ 8, 0.7f, kDecayHold, kShapeSine }; // x2.24~
        p.index = 0.3f;
        p.detune = 0.5f;
        p.attack = 0.9f;
        p.release = 2.0f;
        p.cutoff = 3000.0f;
        p.filterEnv = 0.0f;
        p.lfo[0] = LfoParams{ morph::kLfoTriangle, 0.15f, 0, morph::kLfoTrigFree, kDestIndex, 0.5f };
        p.lfo[1] = LfoParams{ morph::kLfoSine, 0.23f, 0, morph::kLfoTrigFree, kDestPan, 0.4f };
        p.chorus = 0.5f;
        p.reverbType = morph::kReverbDark;
        p.reverbDecay = 0.8f;
        p.reverbMix = 0.35f;
        std::vector<Event> ev;
        const int chord[2][4] = { { 50, 57, 60, 65 }, { 46, 53, 58, 62 } };
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < 4; ++k)
                ev.push_back({ c * 8 * beat, 7.5f * beat, chord[c][k], 0.7f });
        render(dir + "/mandrillf_sweep_pad.wav", p, ev, 16 * beat + 3.0f, bpm);
    }
    // 6. crushed stabs: Pairs, square and saw modulators, crush and band pass
    {
        Params p = quiet();
        p.algorithm = kAlgPairs;
        p.op[0] = OpParams{ kRatioOne, 1.0f, kDecayHold, kShapeSine };
        p.op[1] = OpParams{ 11, 0.7f, 0.15f, kShapeSaw };
        p.op[2] = OpParams{ 7, 0.6f, kDecayHold, kShapePulse };
        p.op[3] = OpParams{ 16, 0.6f, 0.1f, kShapeSquare };
        p.index = 0.6f;
        p.crush = 0.55f;
        p.drive = 0.35f;
        p.filterMode = kFilterLow;
        p.cutoff = 2400.0f;
        p.volume = 1.2f;
        p.reso = 0.4f;
        p.filterEnv = 0.5f;
        p.filterDecay = 0.15f;
        p.attack = 0.001f;
        p.decay = 0.2f;
        p.sustain = 0.0f;
        p.release = 0.1f;
        p.delayType = morph::kDelayTape;
        p.delayTime = 7;
        p.delayFeedback = 0.5f;
        p.delayMix = 0.3f;
        std::vector<Event> ev;
        const int at[6] = { 0, 3, 6, 10, 12, 14 };
        const int notes[4] = { 57, 60, 55, 53 };
        for (int bar = 0; bar < 4; ++bar)
            for (int k = 0; k < 6; ++k)
                ev.push_back({ (bar * 16 + at[k]) * six, six, notes[bar] + (k == 3 ? 12 : 0), 0.8f });
        render(dir + "/mandrillf_crushed_stabs.wav", p, ev, 64 * six + 2.0f, bpm);
    }
    return 0;
}
