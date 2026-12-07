// Runs the whole GELADA plugin (glue + DSP, the code that goes into
// GELA.psyn) on the computer through its C API, the way the Tracker's
// loader drives it: metadata, voices, every parameter's default, a note,
// audio blocks, the instrument effects. Reports where the sound stops.
//   g++ -std=c++20 ... plugin_harness.cpp   (see the Makefile: gela-plugin-test)
#include "../gelada.cpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
struct FakePatch
{
    std::vector<float> values;
    std::vector<bool> has;
    std::vector<int16_t> pcm;
    int channels = 1;
    uint32_t rate = 44100;
    int basePitch = 60;
    bool sample = true;
} g_patch;

struct Meta
{
    int paramCount = 0;
    std::vector<PsynParamDesc> params;
    std::vector<std::string> names;
    int slots = 0;
    std::vector<std::string> sections;
} g_meta;
size_t g_sizes[256]; // plain array: a vector would take memory through the plugin's own routines
int g_sizeCount = 0;

bool g_inAudio = false; // inside a render call: no memory may be taken there
int g_audioAllocs = 0;
size_t g_biggest = 0;
void* hAlloc(size_t size, size_t align)
{
    if (g_inAudio)
        g_audioAllocs++;
    // the shared wavetables (taken once, by the first voice) are not effects memory
    if (size > g_biggest && size != gelada::kTableSamples * sizeof(int16_t))
        g_biggest = size;
    if (g_sizeCount < 256)
        g_sizes[g_sizeCount++] = size;
    if (align < 8)
        align = 8;
    size = (size + align - 1) / align * align;
    void* p = aligned_alloc(align, size);
    // like the Tracker's plugin pool: memory is not cleared (here: NaN bytes)
    if (p && getenv("GARBAGE"))
        memset(p, 0xFF, size);
    return p;
}
void hFree(void* p) { free(p); }
bool hGet(const void*, int id, float* out)
{
    if (id < 0 || id >= (int)g_patch.values.size() || !g_patch.has[id])
        return false;
    *out = g_patch.values[id];
    return true;
}
void hSet(void*, int id, bool hv, float v, int)
{
    if (id >= 0 && id < (int)g_patch.values.size())
    {
        g_patch.values[id] = v;
        g_patch.has[id] = hv;
    }
}
bool hSample(const void*, int slot, PsynSampleData* out)
{
    if (slot != 0 || !g_patch.sample)
        return false;
    out->data = g_patch.pcm.data();
    out->size = (uint32_t)g_patch.pcm.size();
    out->channels = (uint8_t)g_patch.channels;
    out->ready = (uint8_t)(1u | ((g_patch.basePitch & 0x7F) << 1));
    out->wave_size = 0;
    out->sample_rate = g_patch.rate;
    return true;
}
void mInfo(void*, int, bool, bool, int) {}
void mCount(void*, int n)
{
    g_meta.paramCount = n;
    g_meta.params.resize(n);
    g_meta.names.resize(n);
}
void mParam(void*, int id, const PsynParamDesc* d)
{
    if (id >= 0 && id < g_meta.paramCount)
    {
        g_meta.params[id] = *d;
        g_meta.names[id] = d->display_name ? d->display_name : "";
    }
}
void mSlot(void*, const PsynSampleSlotDesc*) { g_meta.slots++; }
void mFlat(void*, const char*, const char*, const PsynLayoutElement*, int) {}
int m33(void*, const char* name, const char* shortName, const PsynLayoutElement*, int)
{
    g_meta.sections.push_back(std::string(name ? name : "") + "/" + (shortName ? shortName : ""));
    return (int)g_meta.sections.size() - 1;
}
void m33sub(void*, int, const char*, const PsynLayoutElement*, int) {}
void mMacro(void*, int, const PsynMacroDesc*) {}

std::vector<int16_t> loadWav(const char* path, int& ch, uint32_t& rate)
{
    std::vector<int16_t> out;
    FILE* f = fopen(path, "rb");
    if (!f)
        return out;
    char h[44];
    if (fread(h, 1, 44, f) == 44)
    {
        ch = *(int16_t*)(h + 22);
        rate = *(uint32_t*)(h + 24);
        out.resize(*(uint32_t*)(h + 40) / 2);
        if (fread(out.data(), 2, out.size(), f) != out.size())
            out.clear();
    }
    fclose(f);
    return out;
}
} // namespace

int main(int argc, char** argv)
{
    int fails = 0;
    static PsynHostApi host{};
    host.api_version = 1;
    host.sample_rate = 44100;
    host.block_size = polysynth::kAudioBufferSize;
    host.slot_alloc = hAlloc;
    host.slot_free = hFree;
    host.patch_get_param_value = hGet;
    host.patch_get_param_final_value = hGet;
    host.patch_set_param_value = hSet;
    host.patch_get_sample = hSample;
    host.meta_set_info = mInfo;
    host.meta_set_param_count = mCount;
    host.meta_set_param = mParam;
    host.meta_add_sample_slot = mSlot;
    host.meta_add_flat_section = mFlat;
    host.meta_add_33_section = m33;
    host.meta_add_33_subsection = m33sub;
    host.meta_set_default_macro = mMacro;

    // (the plugin's memory routines serve this program too: connect first)
    const PsynPluginApi* api = psyn_plugin_entry(&host);
    if (!api)
    {
        printf("FAIL: no plugin api\n");
        return 1;
    }
    (void)argc;
    (void)argv;
    g_patch.sample = false;
    int dummyPatch = 0;
    api->create_metadata(&dummyPatch, &dummyPatch);
    printf("params: %d, sample slots: %d, sections:", g_meta.paramCount, g_meta.slots);
    for (auto& sec : g_meta.sections)
        printf(" %s", sec.c_str());
    printf("\n");
    if (g_meta.sections.empty() || g_meta.sections[0] != "Harmonkey/GibGob")
    {
        printf("FAIL: the Main page is not the Harmonkey GibGob section\n");
        fails++;
    }
    if (g_meta.slots != 0)
    {
        printf("FAIL: a sample slot\n");
        fails++;
    }
    g_patch.values.assign(g_meta.paramCount, 0.0f);
    g_patch.has.assign(g_meta.paramCount, false);
    for (int i = 0; i < g_meta.paramCount; i++)
        if (g_meta.params[i].has_default)
        {
            g_patch.values[i] = g_meta.params[i].default_value;
            g_patch.has[i] = true;
        }
        else
            printf("  param %d (%s) has no default\n", i, g_meta.names[i].c_str());

    // MUTE=<name>: that parameter at 0 (to check the diagnosis beeps)
    if (const char* mute = getenv("MUTE"))
        for (int i = 0; i < g_meta.paramCount; i++)
            if (g_meta.names[i] == mute)
                g_patch.values[i] = 0.0f;
    g_biggest = 0; // from here: what the plugin takes
    g_sizeCount = 0;
    void* voice = api->create_voice(0);
    api->voice_set_patch(voice, &dummyPatch);
    for (int i = 0; i < g_meta.paramCount; i++)
        api->voice_on_param_change(voice, i, g_patch.has[i], g_patch.values[i]);

    printf("biggest memory taken before the first note: %zu bytes\n", g_biggest);
    // the reverb is on from the start, the delay is not: only the reverb's block
    if (g_biggest != (size_t)morph::Fx::kReverbBytes)
    {
        printf("FAIL: the reverb memory (%d) was not taken alone when the patch loaded (biggest %zu)\n",
               morph::Fx::kReverbBytes, g_biggest);
        fails++;
    }
    // the delay switched on (a parameter change, outside the audio): its block now
    for (int i = 0; i < g_meta.paramCount; i++)
        if (g_meta.names[i] == "Delay")
        {
            g_biggest = 0;
            g_patch.values[i] = 1.0f; // Digital
            api->voice_on_param_change(voice, i, true, 1.0f);
            if (g_biggest != (size_t)morph::Fx::kDelayBytes)
            {
                printf("FAIL: switching the delay on did not take its memory (biggest %zu)\n", g_biggest);
                fails++;
            }
        }
    bool chorusMem = false;
    for (int k = 0; k < g_sizeCount; ++k)
        chorusMem = chorusMem || g_sizes[k] == (size_t)monk::ModFx::kMemoryBytes;
    if (!chorusMem)
    {
        printf("FAIL: the tape/ensemble memory was not taken when the patch loaded\n");
        fails++;
    }
    PsynVoiceContext ctx{ 120.0f, 2.0f };
    PsynMidiEvent on{};
    on.type = PSYN_MIDI_NOTE_ON;
    on.data1 = 60;
    on.data2 = 100;
    api->voice_on_midi_event(voice, &ctx, &on);

    const int n = (int)polysynth::kAudioBufferSize;
    std::vector<float> L(n), R(n);
    double sum = 0, sumFx = 0;
    bool nan = false, nanFx = false;
    int blocks = (int)(2.0f * 44100 / n);
    for (int b = 0; b < blocks; b++)
    {
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        g_inAudio = true;
        api->voice_render_audio(voice, &ctx, L.data(), R.data(), nullptr, 0);
        g_inAudio = false;
        for (int i = 0; i < n; i++)
        {
            nan = nan || !std::isfinite(L[i]) || !std::isfinite(R[i]);
            sum += L[i] * L[i] + R[i] * R[i];
        }
        g_inAudio = true;
        if (api->voice_render_post_process)
            api->voice_render_post_process(voice, &ctx, L.data(), R.data());
        g_inAudio = false;
        for (int i = 0; i < n; i++)
        {
            nanFx = nanFx || !std::isfinite(L[i]) || !std::isfinite(R[i]);
            sumFx += L[i] * L[i] + R[i] * R[i];
        }
    }
    const double rms = std::sqrt(sum / (2.0 * n * blocks)), rmsFx = std::sqrt(sumFx / (2.0 * n * blocks));
    printf("voice: rms %.4f%s   after effects: rms %.4f%s   active %d\n", rms, nan ? " NaN!" : "", rmsFx,
           nanFx ? " NaN!" : "", api->voice_is_active ? (int)api->voice_is_active(voice) : -1);
    if (rms < 0.01 || nan)
    {
        printf("FAIL: the voice is silent\n");
        fails++;
    }
    if (rmsFx < 0.01 || nanFx)
    {
        printf("FAIL: silent after the effects\n");
        fails++;
    }
    // let go: the note ends (the reverb tail is the instrument's, not the voice's)
    {
        PsynMidiEvent off{};
        off.type = PSYN_MIDI_NOTE_OFF;
        off.data1 = 60;
        api->voice_on_midi_event(voice, &ctx, &off);
        int b = 0;
        for (; b < (int)(3.0f * 44100 / n) && api->voice_is_active(voice); b++)
        {
            g_inAudio = true;
            api->voice_render_audio(voice, &ctx, L.data(), R.data(), nullptr, 0);
            api->voice_render_post_process(voice, &ctx, L.data(), R.data());
            g_inAudio = false;
        }
        printf("voice ends %.2f s after the key is let go\n", b * n / 44100.0f);
        if (api->voice_is_active(voice))
        {
            printf("FAIL: the voice never ends\n");
            fails++;
        }
    }
    if (g_audioAllocs != 0)
    {
        printf("FAIL: %d memory requests inside the audio\n", g_audioAllocs);
        fails++;
    }
    // a second voice never takes effects memory
    {
        const size_t before = g_biggest;
        g_biggest = 0;
        void* v1 = api->create_voice(1);
        api->voice_set_patch(v1, &dummyPatch);
        for (int i = 0; i < g_meta.paramCount; i++)
            api->voice_on_param_change(v1, i, g_patch.has[i], g_patch.values[i]);
        if (g_biggest >= (size_t)monk::ModFx::kMemoryBytes)
        {
            printf("FAIL: voice 1 took effects memory too\n");
            fails++;
        }
        api->destroy_voice(v1);
        g_biggest = before;
    }
    // randomised patches (APE) and back to the init patch: the sound must come
    // back every time (on the Mini it stayed silent until a restart)
    {
        auto playRms = [&](int blocks)
        {
            PsynMidiEvent on2{};
            on2.type = PSYN_MIDI_NOTE_ON;
            on2.data1 = 60;
            on2.data2 = 100;
            api->voice_on_midi_event(voice, &ctx, &on2);
            double e = 0;
            bool bad = false;
            for (int b = 0; b < blocks; b++)
            {
                std::fill(L.begin(), L.end(), 0.0f);
                std::fill(R.begin(), R.end(), 0.0f);
                api->voice_render_audio(voice, &ctx, L.data(), R.data(), nullptr, 0);
                api->voice_render_post_process(voice, &ctx, L.data(), R.data());
                for (int i = 0; i < n; i++)
                {
                    bad = bad || !std::isfinite(L[i]) || !std::isfinite(R[i]);
                    e += L[i] * L[i] + R[i] * R[i];
                }
            }
            PsynMidiEvent off2{};
            off2.type = PSYN_MIDI_NOTE_OFF;
            off2.data1 = 60;
            api->voice_on_midi_event(voice, &ctx, &off2);
            for (int b = 0; b < 200 && api->voice_is_active(voice); b++)
            {
                api->voice_render_audio(voice, &ctx, L.data(), R.data(), nullptr, 0);
                api->voice_render_post_process(voice, &ctx, L.data(), R.data());
            }
            return bad ? -1.0 : std::sqrt(e / (2.0 * n * blocks));
        };
        auto setAll = [&](bool random)
        {
            for (int i = 0; i < g_meta.paramCount; i++)
            {
                const PsynParamDesc& d = g_meta.params[i];
                float v = d.has_default ? d.default_value : 0.0f;
                if (random && g_meta.names[i].find("olume") == std::string::npos)
                {
                    const float u = (float)(rand() % 10001) / 10000.0f;
                    v = d.min_value + (d.max_value - d.min_value) * u;
                    if (d.is_enum)
                        v = std::round(v);
                }
                g_patch.values[i] = v;
                g_patch.has[i] = true;
                api->voice_on_param_change(voice, i, true, v);
            }
        };
        setAll(false);
        const double base = playRms(60);
        int lost = 0, silentRandom = 0;
        srand(7);
        for (int k = 0; k < 200; k++)
        {
            setAll(true);
            const double r = playRms(30);
            if (r <= 0.0005)
                silentRandom++;
            setAll(false); // init patch
            const double back = playRms(60);
            // granular sound moves on by itself (the playhead, the LFOs): only
            // silence counts as broken
            if (back < base * 0.1 || back < 0)
            {
                if (lost < 3)
                    printf("  random patch %d: init patch afterwards plays rms %.4f (was %.4f)\n", k, back, base);
                lost++;
            }
        }
        printf("random patches: %d silent themselves, %d left the init patch silent\n", silentRandom, lost);
        if (lost > 0)
        {
            printf("FAIL: a random patch broke the sound for good\n");
            fails++;
        }
    }
    float graph[64];
    api->voice_render_graph(voice, graph, 64);
    bool graphOk = true;
    for (float g : graph)
        graphOk = graphOk && std::isfinite(g) && std::fabs(g) <= 1.0f;
    if (!graphOk)
    {
        printf("FAIL: the scope shows broken numbers\n");
        fails++;
    }
    api->destroy_voice(voice);
    // ---- the chord lock, as the Mini sends it (CC 14 = notes, CC 15.. = intervals, then the
    // note) through the plugin's C bridge: the oscillators must play the lock, not the Type.
    // Pure sines, no detune, no effects, so each oscillator is one clean partial to measure.
    {
        auto setNamed = [&](const char* name, float v)
        {
            for (int i = 0; i < g_meta.paramCount; i++)
                if (g_meta.names[i] == name)
                {
                    g_patch.values[i] = v;
                    g_patch.has[i] = true;
                    return;
                }
            printf("FAIL: no parameter %s\n", name);
            fails++;
        };
        setNamed("Wave", 0.0f);
        setNamed("Wave spread", 0.0f);
        setNamed("Wave env", 0.0f);
        setNamed("Detune", 0.0f);
        setNamed("Balance", 0.25f);
        setNamed("Cutoff", 1.0f);
        setNamed("Filter env", 0.0f);
        setNamed("LFO1 amount", 0.0f);
        setNamed("LFO2 amount", 0.0f);
        setNamed("Chorus", 0.0f);
        setNamed("Tape", 0.0f);
        setNamed("Delay mix", 0.0f);
        setNamed("Rev mix", 0.0f);
        setNamed("Sustain", 1.0f);
        setNamed("Glide", 0.0f);
        void* lv = api->create_voice(2);
        api->voice_set_patch(lv, &dummyPatch);
        for (int i = 0; i < g_meta.paramCount; i++)
            api->voice_on_param_change(lv, i, g_patch.has[i], g_patch.values[i]);
        PsynVoiceContext lctx{ 120.0f, 2.0f };
        // the level of one frequency (Goertzel) over a rendered note
        auto play = [&](int count, const int* intervals, int note, const int* probe, double* level, int probes)
        {
            auto cc = [&](int id, int value)
            {
                PsynMidiEvent e{};
                e.type = PSYN_MIDI_CONTROL_CHANGE;
                e.data1 = (uint8_t)id;
                e.data2 = (uint8_t)value;
                api->voice_on_midi_event(lv, &lctx, &e);
            };
            for (int i = 1; i < count; i++)
                cc(15 + i - 1, intervals[i - 1]);
            cc(14, count);
            PsynMidiEvent on{};
            on.type = PSYN_MIDI_NOTE_ON;
            on.data1 = (uint8_t)note;
            on.data2 = 100;
            api->voice_on_midi_event(lv, &lctx, &on);
            const int bn = (int)polysynth::kAudioBufferSize;
            std::vector<float> L(bn), R(bn), mono;
            for (int b = 0; b < (int)(0.6f * 44100 / bn); b++)
            {
                api->voice_render_audio(lv, &lctx, L.data(), R.data(), nullptr, 0);
                if (b >= (int)(0.2f * 44100 / bn)) // past the attack
                    for (int k = 0; k < bn; k++)
                        mono.push_back(0.5f * (L[k] + R[k]));
            }
            for (int q = 0; q < probes; q++)
            {
                const double f = 440.0 * std::pow(2.0, (probe[q] - 69) / 12.0);
                const double w = 2.0 * M_PI * f / 44100.0, c = 2.0 * std::cos(w);
                double s1 = 0, s2 = 0;
                for (float x : mono)
                {
                    const double s0 = x + c * s1 - s2;
                    s2 = s1;
                    s1 = s0;
                }
                level[q] = std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / (double)mono.size();
            }
            PsynMidiEvent off{};
            off.type = PSYN_MIDI_NOTE_OFF;
            off.data1 = (uint8_t)note;
            api->voice_on_midi_event(lv, &lctx, &off);
            for (int b = 0; b < 400 && api->voice_is_active(lv); b++)
                api->voice_render_audio(lv, &lctx, L.data(), R.data(), nullptr, 0);
        };
        // C3 minor (Eb G) vs C3 major (E G) vs C3 sus4 (F G): the third is where they differ
        const int probe[4] = { 51, 52, 53, 55 }; // Eb E F G
        const char* const kProbe[4] = { "Eb", "E", "F", "G" };
        struct Case { const char* name; int count; int iv[2]; int strong; };
        const Case cases[3] = { { "minor", 3, { 3, 7 }, 0 }, { "major", 3, { 4, 7 }, 1 }, { "sus4", 3, { 5, 7 }, 2 } };
        for (const Case& k : cases)
        {
            double lv4[4];
            play(k.count, k.iv, 48, probe, lv4, 4);
            printf("lock %-5s:", k.name);
            for (int q = 0; q < 4; q++)
                printf("  %s %.4f", kProbe[q], lv4[q]);
            printf("\n");
            for (int q = 0; q < 3; q++)
            {
                const bool want = q == k.strong;
                if (want && lv4[q] < 0.0005)
                {
                    printf("FAIL: lock %s does not sound its %s\n", k.name, kProbe[q]);
                    fails++;
                }
                if (!want && lv4[q] > lv4[k.strong] * 0.1)
                {
                    printf("FAIL: lock %s sounds a %s it does not have\n", k.name, kProbe[q]);
                    fails++;
                }
            }
            if (lv4[3] < lv4[k.strong] * 0.3)
            {
                printf("FAIL: lock %s has no fifth\n", k.name);
                fails++;
            }
        }
        // no lock (count 0): the Type plays again, whatever the last lock was
        {
            double a[4], b[4];
            play(0, nullptr, 48, probe, a, 4);
            const int iv[2] = { 5, 7 };
            play(3, iv, 48, probe, b, 4);
            play(0, nullptr, 48, probe, b, 4);
            bool same = true;
            for (int q = 0; q < 4; q++)
                same = same && std::fabs(a[q] - b[q]) < 0.0002;
            if (!same)
            {
                printf("FAIL: a plain note after a locked one does not go back to the Type\n");
                fails++;
            }
        }
        api->destroy_voice(lv);
    }

    printf(fails ? "GELADA PLUGIN HARNESS FAILED\n" : "GELADA PLUGIN HARNESS PASSED\n");
    return fails ? 1 : 0;
}
