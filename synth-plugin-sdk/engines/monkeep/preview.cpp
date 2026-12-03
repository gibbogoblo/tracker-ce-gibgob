// MONKEE P previews: WAV files of the DSP the Mini runs (voices, tape, ensemble, delay, reverb).
//   g++ -O2 -std=c++20 -I.. preview.cpp -o p && ./p <dir>
#include "monkeep/monkeep_dsp.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace monk;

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

static void render(const std::string& path, const Params& p, const std::vector<Event>& ev, float seconds, float bpm)
{
    const int total = (int)(seconds * 44100);
    std::vector<float> L(total, 0.0f), R(total, 0.0f);
    static constexpr int kVoices = 8;
    Voice v[kVoices];
    int owner[kVoices];
    float offAt[kVoices];
    for (int k = 0; k < kVoices; ++k)
    {
        v[k].init(k + 11);
        owner[k] = -1;
        offAt[k] = 1e9f;
    }
    std::vector<uint8_t> modMem(ModFx::kMemoryBytes), revMem(morph::Fx::kReverbBytes), dlyMem(morph::Fx::kDelayBytes);
    ModFx mod;
    mod.attach(modMem.data());
    morph::Fx fx;
    fx.attachReverb(revMem.data());
    fx.attachDelay(dlyMem.data());
    morph::Params fp;
    p.fillFx(fp);
    float fxMod[4] = {};
    size_t next = 0;
    int rr = 0;
    for (int s = 0; s < total; s += 128)
    {
        const float t = s / 44100.0f;
        while (next < ev.size() && ev[next].at <= t)
        {
            // a free voice, else the oldest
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
        const int n = std::min(128, total - s);
        for (auto& x : v)
            x.render(p, 0.0f, bpm, &L[s], &R[s], n);
        mod.process(p, &L[s], &R[s], n);
        fx.process(fp, bpm, fxMod, &L[s], &R[s], n);
    }
    writeWav(path, L, R);
}

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    const float bpm = 78.0f, beat = 60.0f / bpm;
    // Fmaj9 - Em7 - Dm9 - Cmaj7(9), a slow roll on each, then a little melody over the last
    const int chords[4][5] = { { 41, 52, 57, 60, 67 }, { 40, 50, 55, 59, 62 }, { 38, 48, 53, 57, 64 },
                               { 36, 47, 52, 55, 62 } };
    std::vector<Event> ev;
    for (int c = 0; c < 4; ++c)
        for (int k = 0; k < 5; ++k)
            ev.push_back({ c * 4 * beat + k * 0.035f, 4 * beat - 0.1f, chords[c][k], 0.55f + 0.08f * (k % 3) });
    const int mel[6] = { 74, 76, 79, 76, 74, 71 };
    for (int k = 0; k < 6; ++k)
        ev.push_back({ (12 + k * 0.5f) * beat + 0.01f, 0.45f * beat, mel[k], 0.7f });
    std::sort(ev.begin(), ev.end(), [](const Event& a, const Event& b) { return a.at < b.at; });

    Params init;
    render(dir + "/monkee_p_init.wav", init, ev, 16 * beat + 4.0f, bpm);

    Params dream;
    dream.bloom = 0.55f;
    dream.bloomTime = 1.6f;
    dream.tape = 0.45f;
    dream.ensemble = 0.6f;
    dream.reverbType = morph::kReverbShimmer;
    dream.reverbMix = 0.38f;
    dream.reverbDecay = 0.8f;
    dream.delayType = morph::kDelayTape;
    dream.delayTime = 7;
    dream.delayMix = 0.18f;
    render(dir + "/monkee_p_dream.wav", dream, ev, 16 * beat + 5.0f, bpm);
    return 0;
}
