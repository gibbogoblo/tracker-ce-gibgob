// Preset generator for the GibGob .psyn synths.
//
// Compiled once per synth with the plugin's own source (-DPLUGIN_SRC="..."), so the parameter
// list, enum names and macros come from the plugin itself. Reads a text preset list, writes one
// .patch file per preset (with the firmware's own nanopb encoder, so the files are exactly what
// the Tracker writes), reads each file back with the firmware's decoder, then plays a note
// through the plugin to check the preset makes sound and does not blow up.
//
//   presetgen <type id> <presets.txt> <out dir> [sample.wav] [wav dir]
//
// Preset list:
//   # comment
//   == Preset Name            (starts a preset; the name is the file name)
//   note = 36                 (the test note, not saved; default 60)
//   Param name = 0.5          (raw parameter value)
//   Param name = Saw          (an enum by the name the editor shows)
//   #12 = 0.3                 (a parameter by its number, for names used twice)
// Every parameter left out keeps its default.
#include PLUGIN_SRC

#include "pb_decode.h"
#include "pb_encode.h"
#include "source/patch/Patch.pb.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
struct Meta
{
    int paramCount = 0;
    std::vector<PsynParamDesc> params;
    std::vector<std::string> names;
    PsynMacroDesc macros[8] = {};
    char macroNames[8][33] = {}; // plain arrays: nothing may be allocated before the plugin is connected
    int slots = 0;
    char slotPaths[4][128] = {}; // each sample slot's default sample (written into every preset)
} g_meta;

struct HostPatch
{
    std::vector<float> values;
    std::vector<bool> has;
    std::vector<int16_t> pcm;
    int channels = 1;
    uint32_t rate = 44100;
    bool sample = false;
} g_patch;

void* hAlloc(size_t size, size_t align)
{
    if (align < 8)
        align = 8;
    size = (size + align - 1) / align * align;
    void* p = aligned_alloc(align, size);
    if (p)
        memset(p, 0, size);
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
    out->ready = (uint8_t)(1u | (60 << 1));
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
void mSlot(void*, const PsynSampleSlotDesc* d)
{
    if (g_meta.slots < 4 && d && d->default_sample_path)
        snprintf(g_meta.slotPaths[g_meta.slots], sizeof(g_meta.slotPaths[0]), "%s", d->default_sample_path);
    g_meta.slots++;
}
void mFlat(void*, const char*, const char*, const PsynLayoutElement*, int) {}
int m33(void*, const char*, const char*, const PsynLayoutElement*, int) { return 0; }
void m33sub(void*, int, const char*, const PsynLayoutElement*, int) {}
void mMacro(void*, int idx, const PsynMacroDesc* d)
{
    if (idx >= 0 && idx < 8 && d)
    {
        g_meta.macros[idx] = *d;
        snprintf(g_meta.macroNames[idx], sizeof(g_meta.macroNames[idx]), "%s", d->display_name ? d->display_name : "");
    }
}

std::vector<int16_t> loadWav(const char* path, int& ch, uint32_t& rate)
{
    std::vector<int16_t> out;
    FILE* f = fopen(path, "rb");
    if (!f)
        return out;
    char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
    {
        fclose(f);
        return out;
    }
    char id[4];
    uint32_t len = 0;
    while (fread(id, 1, 4, f) == 4 && fread(&len, 4, 1, f) == 1)
    {
        if (!memcmp(id, "fmt ", 4))
        {
            std::vector<char> fmt(len);
            if (fread(fmt.data(), 1, len, f) != len)
                break;
            ch = *(int16_t*)(fmt.data() + 2);
            rate = *(uint32_t*)(fmt.data() + 4);
        }
        else if (!memcmp(id, "data", 4))
        {
            out.resize(len / 2);
            if (fread(out.data(), 2, out.size(), f) != out.size())
                out.clear();
            break;
        }
        else
            fseek(f, (len + 1) & ~1u, SEEK_CUR);
    }
    fclose(f);
    return out;
}

void writeWav(const std::string& path, const std::vector<float>& L, const std::vector<float>& R)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return;
    const uint32_t n = (uint32_t)L.size(), data = n * 4, riff = 36 + data, rate = 44100, br = rate * 4;
    const uint16_t fmtTag = 1, ch = 2, align = 4, bits = 16;
    const uint32_t fmtLen = 16;
    fwrite("RIFF", 1, 4, f);
    fwrite(&riff, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmtLen, 4, 1, f);
    fwrite(&fmtTag, 2, 1, f);
    fwrite(&ch, 2, 1, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&br, 4, 1, f);
    fwrite(&align, 2, 1, f);
    fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
    for (uint32_t i = 0; i < n; i++)
    {
        int16_t s[2] = { (int16_t)std::lround(std::clamp(L[i], -1.0f, 1.0f) * 32000.0f),
                         (int16_t)std::lround(std::clamp(R[i], -1.0f, 1.0f) * 32000.0f) };
        fwrite(s, 2, 2, f);
    }
    fclose(f);
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a]))
        a++;
    while (b > a && isspace((unsigned char)s[b - 1]))
        b--;
    return s.substr(a, b - a);
}
bool sameText(const std::string& a, const std::string& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return false;
    return true;
}

struct Preset
{
    std::string name;
    int note = 60;
    float seconds = 1.5f;
    std::vector<std::pair<int, float>> set;
    int line = 0;
};

const PsynPluginApi* g_api = nullptr;
int g_dummy = 0;

std::string formatValue(int id, float v)
{
    char buf[64] = {};
    if (g_api->format_param && g_api->format_param(&g_dummy, id, v, buf, sizeof(buf)) > 0)
        return buf;
    snprintf(buf, sizeof(buf), "%g", v);
    return buf;
}

// the parameter by name (or #number); -1 if none, -2 if the name is used twice
int findParam(const std::string& key)
{
    if (!key.empty() && key[0] == '#')
        return atoi(key.c_str() + 1);
    int found = -1;
    for (int i = 0; i < g_meta.paramCount; i++)
        if (sameText(g_meta.names[i], key))
        {
            if (found >= 0)
                return -2;
            found = i;
        }
    return found;
}

bool parseValue(int id, const std::string& text, float& out)
{
    const auto& d = g_meta.params[id];
    char* end = nullptr;
    const float v = strtof(text.c_str(), &end);
    if (end && *end == '\0' && !text.empty())
    {
        out = v;
        return true;
    }
    // an enum (or any stepped parameter) by the text the editor shows for it
    for (int k = (int)std::ceil(d.min_value); k <= (int)std::floor(d.max_value); k++)
        if (sameText(formatValue(id, (float)k), text))
        {
            out = (float)k;
            return true;
        }
    return false;
}

bool encodePatch(int typeId, const std::vector<float>& values, const std::vector<bool>& has,
                 std::vector<uint8_t>& bytes)
{
    std::vector<polysynth_Param> params(values.size());
    for (size_t i = 0; i < values.size(); i++)
    {
        params[i].has_value = has[i];
        params[i].value = values[i];
    }
    polysynth_Patch pb = polysynth_Patch_init_zero;
    pb.instrumentTypeId = typeId;
    pb.params_count = (pb_size_t)params.size();
    pb.params = params.data();
    // the sample slots keep the synth's own sample (an empty path would load the preset silent)
    for (int k = 0; k < 4 && k < g_meta.slots; k++)
        snprintf(pb.samples[k].filePath, sizeof(pb.samples[k].filePath), "%s", g_meta.slotPaths[k]);
    for (int m = 0; m < 8; m++)
    {
        auto& out = pb.macros[m];
        snprintf(out.name, sizeof(out.name), "%s", g_meta.macroNames[m]);
        out.bipolar = g_meta.macros[m].bipolar != 0;
        out.modifiersCount = std::min<int>(g_meta.macros[m].modifier_count, 6);
        for (int k = 0; k < 6; k++)
        {
            out.modifiers[k].paramId = k < out.modifiersCount ? g_meta.macros[m].modifiers[k].param_id : -1;
            out.modifiers[k].amount = k < out.modifiersCount ? g_meta.macros[m].modifiers[k].amount : 0.0f;
        }
    }
    pb.has_sequencer = true;
    pb.sequencer.has_config = true;
    pb.sequencer.config.mode = polysynth_SeqMode_Off;
    pb.sequencer.config.has_arp = true;
    pb.sequencer.config.arp.style = polysynth_ArpStyle_Random;
    pb.sequencer.config.arp.octaveRange = 1;
    pb.sequencer.config.has_seq = true;
    pb.sequencer.has_sequence = true;

    size_t size = 0;
    if (!pb_get_encoded_size(&size, polysynth_Patch_fields, &pb))
        return false;
    bytes.resize(size);
    pb_ostream_t os = pb_ostream_from_buffer(bytes.data(), bytes.size());
    if (!pb_encode(&os, polysynth_Patch_fields, &pb))
    {
        fprintf(stderr, "encode: %s\n", PB_GET_ERROR(&os));
        return false;
    }
    bytes.resize(os.bytes_written);
    return true;
}

// read the file back the way the Tracker does; the values must come back the same
bool checkDecode(const std::vector<uint8_t>& bytes, int typeId, const std::vector<float>& values)
{
    polysynth_Patch pb = polysynth_Patch_init_zero;
    pb.params = nullptr;
    pb_istream_t is = pb_istream_from_buffer(bytes.data(), bytes.size());
    if (!pb_decode(&is, polysynth_Patch_fields, &pb))
    {
        fprintf(stderr, "decode: %s\n", PB_GET_ERROR(&is));
        return false;
    }
    bool ok = pb.instrumentTypeId == typeId && pb.params_count == values.size();
    for (size_t i = 0; ok && i < values.size(); i++)
        ok = pb.params[i].has_value && pb.params[i].value == values[i];
    ok = ok && sameText(pb.macros[0].name, g_meta.macroNames[0]);
    for (int k = 0; ok && k < 4 && k < g_meta.slots; k++)
        ok = strcmp(pb.samples[k].filePath, g_meta.slotPaths[k]) == 0;
    pb_release(polysynth_Patch_fields, &pb);
    return ok;
}

struct Render
{
    double rms = 0;
    float peak = 0;
    bool nan = false;
};

Render play(const Preset& p, std::vector<float>* wavL, std::vector<float>* wavR)
{
    Render r;
    void* voice = g_api->create_voice(0);
    g_api->voice_set_patch(voice, &g_dummy);
    for (int i = 0; i < g_meta.paramCount; i++)
        g_api->voice_on_param_change(voice, i, g_patch.has[i], g_patch.values[i]);
    PsynVoiceContext ctx{ 120.0f, 2.0f };
    PsynMidiEvent on{};
    on.type = PSYN_MIDI_NOTE_ON;
    on.data1 = (uint8_t)p.note;
    on.data2 = 100;
    g_api->voice_on_midi_event(voice, &ctx, &on);
    const int n = (int)polysynth::kAudioBufferSize;
    std::vector<float> L(n), R(n);
    const int blocks = (int)(p.seconds * 44100 / n), tail = (int)(1.0f * 44100 / n);
    double sum = 0;
    for (int b = 0; b < blocks + tail; b++)
    {
        if (b == blocks)
        {
            PsynMidiEvent off{};
            off.type = PSYN_MIDI_NOTE_OFF;
            off.data1 = (uint8_t)p.note;
            g_api->voice_on_midi_event(voice, &ctx, &off);
        }
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        g_api->voice_render_audio(voice, &ctx, L.data(), R.data(), nullptr, 0);
        if (g_api->voice_render_post_process)
            g_api->voice_render_post_process(voice, &ctx, L.data(), R.data());
        for (int i = 0; i < n; i++)
        {
            r.nan = r.nan || !std::isfinite(L[i]) || !std::isfinite(R[i]);
            if (b < blocks)
                sum += L[i] * L[i] + R[i] * R[i];
            r.peak = std::max(r.peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
        }
        if (wavL)
        {
            wavL->insert(wavL->end(), L.begin(), L.end());
            wavR->insert(wavR->end(), R.begin(), R.end());
        }
    }
    r.rms = std::sqrt(sum / (2.0 * n * std::max(1, blocks)));
    g_api->destroy_voice(voice);
    return r;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        fprintf(stderr, "usage: presetgen <type id> <presets.txt> <out dir> [sample.wav] [wav dir]\n");
        return 2;
    }
    const int typeId = atoi(argv[1]);
    const char* wavDir = argc > 5 ? argv[5] : nullptr;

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
    g_api = psyn_plugin_entry(&host);
    if (!g_api)
    {
        fprintf(stderr, "no plugin api\n");
        return 1;
    }
    const std::string outDir = argv[3]; // (strings only now: the plugin's memory routines serve this program)
    if (argc > 4 && argv[4][0])
    {
        g_patch.pcm = loadWav(argv[4], g_patch.channels, g_patch.rate);
        g_patch.sample = !g_patch.pcm.empty();
        if (!g_patch.sample)
            fprintf(stderr, "warning: no sample from %s\n", argv[4]);
    }
    g_api->create_metadata(&g_dummy, &g_dummy);

    // the preset list
    std::vector<Preset> presets;
    {
        FILE* f = fopen(argv[2], "r");
        if (!f)
        {
            fprintf(stderr, "cannot open %s\n", argv[2]);
            return 1;
        }
        char buf[512];
        int lineNo = 0, errors = 0;
        while (fgets(buf, sizeof(buf), f))
        {
            lineNo++;
            std::string line = trim(buf);
            if (line.empty() || (line[0] == '#' && !(line.size() > 1 && isdigit((unsigned char)line[1]))))
                continue;
            if (line.rfind("==", 0) == 0)
            {
                presets.push_back(Preset{});
                presets.back().name = trim(line.substr(2));
                presets.back().line = lineNo;
                continue;
            }
            const size_t eq = line.find('=');
            if (eq == std::string::npos || presets.empty())
            {
                fprintf(stderr, "%s:%d: cannot read \"%s\"\n", argv[2], lineNo, line.c_str());
                errors++;
                continue;
            }
            const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
            if (sameText(key, "note"))
            {
                presets.back().note = atoi(val.c_str());
                continue;
            }
            if (sameText(key, "seconds"))
            {
                presets.back().seconds = strtof(val.c_str(), nullptr);
                continue;
            }
            const int id = findParam(key);
            if (id == -2 || id < 0 || id >= g_meta.paramCount)
            {
                fprintf(stderr, "%s:%d: %s parameter \"%s\"\n", argv[2], lineNo,
                        id == -2 ? "ambiguous (use #number)" : "no", key.c_str());
                errors++;
                continue;
            }
            float v = 0;
            if (!parseValue(id, val, v))
            {
                fprintf(stderr, "%s:%d: bad value \"%s\" for %s\n", argv[2], lineNo, val.c_str(), key.c_str());
                errors++;
                continue;
            }
            const auto& d = g_meta.params[id];
            if (v < d.min_value || v > d.max_value)
            {
                fprintf(stderr, "%s:%d: %s = %g is outside %g..%g\n", argv[2], lineNo, key.c_str(), v,
                        d.min_value, d.max_value);
                errors++;
                continue;
            }
            presets.back().set.push_back({ id, v });
        }
        fclose(f);
        if (errors)
        {
            fprintf(stderr, "%d errors in the preset list\n", errors);
            fprintf(stderr, "parameters:\n");
            for (int i = 0; i < g_meta.paramCount; i++)
            {
                const auto& d = g_meta.params[i];
                fprintf(stderr, "  #%d %s (%g..%g) def %s%s", i, g_meta.names[i].c_str(), d.min_value, d.max_value,
                        formatValue(i, d.default_value).c_str(), d.is_enum ? " enum:" : "");
                if (d.is_enum)
                    for (int k = (int)d.min_value; k <= (int)d.max_value; k++)
                        fprintf(stderr, " %s|", formatValue(i, (float)k).c_str());
                fprintf(stderr, "\n");
            }
            return 1;
        }
    }

    int fails = 0;
    for (const auto& p : presets)
    {
        g_patch.values.assign(g_meta.paramCount, 0.0f);
        g_patch.has.assign(g_meta.paramCount, false);
        for (int i = 0; i < g_meta.paramCount; i++)
            if (g_meta.params[i].has_default)
            {
                g_patch.values[i] = g_meta.params[i].default_value;
                g_patch.has[i] = true;
            }
        for (auto [id, v] : p.set)
        {
            g_patch.values[id] = v;
            g_patch.has[id] = true;
        }
        // every value written, so a preset sounds the same whatever the defaults become later
        for (int i = 0; i < g_meta.paramCount; i++)
            g_patch.has[i] = true;

        std::vector<uint8_t> bytes;
        if (!encodePatch(typeId, g_patch.values, g_patch.has, bytes) ||
            !checkDecode(bytes, typeId, g_patch.values))
        {
            printf("FAIL %-20s: the patch file does not encode / read back\n", p.name.c_str());
            fails++;
            continue;
        }
        const std::string path = outDir + "/" + p.name + ".patch";
        FILE* f = fopen(path.c_str(), "wb");
        if (!f || fwrite(bytes.data(), 1, bytes.size(), f) != bytes.size())
        {
            printf("FAIL %-20s: cannot write %s\n", p.name.c_str(), path.c_str());
            fails++;
            if (f)
                fclose(f);
            continue;
        }
        fclose(f);

        std::vector<float> L, R;
        const Render r = play(p, wavDir ? &L : nullptr, wavDir ? &R : nullptr);
        const bool quiet = r.peak < 0.1f, loud = r.peak > 1.2f;
        printf("%s %-20s note %3d  rms %.3f  peak %.2f%s%s%s\n", (quiet || loud || r.nan) ? "FAIL" : "ok  ",
               p.name.c_str(), p.note, r.rms, r.peak, quiet ? "  (too quiet)" : "", loud ? "  (too loud)" : "",
               r.nan ? "  NaN" : "");
        if (quiet || loud || r.nan)
            fails++;
        if (wavDir)
            writeWav(std::string(wavDir) + "/" + p.name + ".wav", L, R);
    }
    printf("%zu presets, %d failed\n", presets.size(), fails);
    return fails ? 1 : 0;
}
