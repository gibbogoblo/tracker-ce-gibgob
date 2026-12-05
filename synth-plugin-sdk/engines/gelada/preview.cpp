// GELADA previews: WAV files of the DSP the Mini runs (one note = one chord).
//   g++ -O2 -std=c++20 -I.. preview.cpp -o p && ./p <dir>
#include "gelada/gelada_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace gelada;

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

// one step: a note, how long, and its chord (a lock: intervals above the note), or the Type
struct Event
{
    float at, len;
    int note;
    float vel;
    std::vector<int> lock; // empty: the patch's Type
    int type = -1;         // >= 0: the Type for this step (a p-lock of Type)
};

static void render(const std::string& path, Params p, std::vector<Event> ev, float seconds, float bpm)
{
    std::sort(ev.begin(), ev.end(), [](const Event& a, const Event& b) { return a.at < b.at; });
    const int total = (int)(seconds * 44100);
    std::vector<float> L(total, 0.0f), R(total, 0.0f);
    static constexpr int kVoices = 4;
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
    const uint8_t baseType = p.type;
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
            // the CCs before the note: the lock (as the Mini sends it)
            const Event& e = ev[next];
            for (size_t i = 1; i < e.lock.size(); ++i)
                lockCC(p.lock, (uint8_t)(kLockIntervalCC + i - 1), (uint8_t)e.lock[i]);
            lockCC(p.lock, kLockCountCC, (uint8_t)(e.lock.size() > 1 ? e.lock.size() : 0));
            p.type = e.type >= 0 ? (uint8_t)e.type : baseType;
            v[k].noteOn(p, (float)e.note, e.vel);
            owner[k] = (int)next;
            offAt[k] = e.at + e.len;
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

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    if (!Tables::acquire())
        return 1;
    const float bpm = 96.0f, beat = 60.0f / bpm;

    // 1. Canopy locks: Fmaj9 - Em7 - Dm9 - Cmaj7, one note each, the chord sent with it
    {
        Params p;
        p.wave = 0.375f;
        p.cutoff = 2600.0f;
        p.filterEnv = 0.3f;
        p.chorus = 0.45f;
        p.reverbMix = 0.28f;
        std::vector<Event> ev;
        const int roots[4] = { 41, 40, 38, 36 };
        const std::vector<int> shapes[4] = { { 0, 4, 7, 11, 14 }, { 0, 3, 7, 10 }, { 0, 3, 7, 10, 14 }, { 0, 4, 7, 11 } };
        for (int bar = 0; bar < 2; ++bar)
            for (int c = 0; c < 4; ++c)
                ev.push_back({ (bar * 16 + c * 4) * beat, 3.8f * beat, roots[c] + 12, 0.8f, shapes[c] });
        render(dir + "/gelada_canopy_locks.wav", p, ev, 32 * beat + 3.0f, bpm);
    }
    // 2. stabs: house organ chords, one note, the Type changing per step (minor 7 / 9 / m11)
    {
        Params p;
        p.wave = 2.0f / 7.0f; // organ
        p.attack = 0.002f;
        p.decay = 0.22f;
        p.sustain = 0.0f;
        p.release = 0.12f;
        p.cutoff = 1800.0f;
        p.reso = 0.35f;
        p.filterEnv = 0.45f;
        p.filterDecay = 0.18f;
        p.delayType = morph::kDelayDigital;
        p.delayTime = 7;
        p.delayMix = 0.22f;
        p.reverbMix = 0.15f;
        p.lfo[0].amount = 0;
        std::vector<Event> ev;
        const int pattern[8] = { 0, 3, 6, 8, 10, 11, 14, 15 };
        const int types[4] = { kUnisonTypes + 4, kUnisonTypes + 13, kUnisonTypes + 18, kUnisonTypes + 4 }; // m7, m9, m11, m7
        const int roots[4] = { 57, 57, 53, 55 };
        for (int bar = 0; bar < 4; ++bar)
            for (int k = 0; k < 8; ++k)
                ev.push_back({ (bar * 16 + pattern[k]) * beat / 4.0f, beat / 4.0f * 0.8f, roots[bar], 0.7f + 0.1f * (k & 1), {}, types[bar] });
        render(dir + "/gelada_house_stabs.wav", p, ev, 16 * beat + 2.0f, bpm);
    }
    // 3. a slow LFO on Balance: the voicings walk (pseudo arpeggio), long held chords
    {
        Params p;
        p.wave = 0.85f; // vox .. glass
        p.waveSpread = 0.4f;
        p.attack = 0.6f;
        p.release = 1.2f;
        p.cutoff = 4200.0f;
        p.filterEnv = 0.0f;
        p.lfo[0] = LfoParams{ morph::kLfoTriangle, 0.0f, 9, morph::kLfoTrigRetrig, kDestBalance, 0.9f }; // 1/16
        p.lfo[1] = LfoParams{ morph::kLfoSine, 0.2f, 0, morph::kLfoTrigFree, kDestWave, 0.25f };
        p.balance = 0.5f;
        p.chorus = 0.5f;
        p.reverbType = morph::kReverbShimmer;
        p.reverbMix = 0.35f;
        p.reverbDecay = 0.8f;
        std::vector<Event> ev;
        ev.push_back({ 0.0f, 8 * beat, 48, 0.8f, { 0, 3, 7, 10 } });
        ev.push_back({ 8 * beat, 8 * beat, 44, 0.8f, { 0, 4, 7, 11 } });
        render(dir + "/gelada_balance_arp.wav", p, ev, 16 * beat + 4.0f, bpm);
    }
    // 4. unison x4 supersaw lead line, then Raw (the gritty, aliasing reading)
    for (int raw = 0; raw < 2; ++raw)
    {
        Params p;
        p.type = 2;
        p.detune = 0.55f;
        p.wave = 3.0f / 7.0f;
        p.stereo = 1.0f;
        p.raw = (uint8_t)raw;
        p.glide = 0.06f;
        p.cutoff = 5000.0f;
        p.reso = 0.2f;
        p.lfo[0].amount = 0;
        p.delayType = morph::kDelayPingPong;
        p.delayMix = 0.2f;
        std::vector<Event> ev;
        const int mel[8] = { 69, 72, 76, 74, 72, 76, 79, 81 };
        for (int k = 0; k < 8; ++k)
            ev.push_back({ k * beat / 2.0f, beat / 2.0f * 0.9f, mel[k], 0.8f });
        render(dir + (raw ? "/gelada_unison_raw.wav" : "/gelada_unison.wav"), p, ev, 4 * beat + 2.0f, bpm);
    }
    // 5. a tour of the Types on one note (C3), two beats each
    {
        Params p;
        p.wave = 0.25f;
        p.cutoff = 3500.0f;
        p.lfo[0].amount = 0;
        std::vector<Event> ev;
        for (int t = kUnisonTypes; t < kTypeCount; ++t)
            ev.push_back({ (t - kUnisonTypes) * beat, beat * 0.85f, 48, 0.75f, {}, t });
        render(dir + "/gelada_types.wav", p, ev, (kTypeCount - kUnisonTypes) * beat + 1.5f, bpm);
    }
    return 0;
}
