// GibGob OS sample overview pages (SampleEditView.h).
#include "gibgob/SampleEditView.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace gibgob
{
namespace sampleui
{

using namespace synthui;

const char* const kTools[8] = { "INIT", "GO APE", "", "", "COMPARE", "REVERT", "", "BACK" };
const char* const kModeNames[kModeCount] = { "One shot", "Loop", "Loop backward", "Ping-pong", "Slice", "Stretch" };
// instrumentPlayMode: single shot 0, loop forward 1, backward 2, ping-pong 3, beat slice 5, stretch 8
const uint8_t kModeValues[kModeCount] = { 0, 1, 2, 3, 5, 8 };

namespace
{
int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void upper(char* out, int len, const char* in)
{
    int i = 0;
    for (; in && in[i] && i < len - 1; i++)
        out[i] = (char)toupper((unsigned char)in[i]);
    out[i] = 0;
}

// the names that give a row its role (SynthLayout's roleFromName): envelopes, filter, LFO
const char* const kNames[kItemCount] = {
    "Start",    "End",       "Loop start", "Loop end", "Tune",     "Fine tune", "Glide",     "Slices",
    "Play thru", "Steps",    "Style",      "Segment",  "Seg mode", "Grain",      "Window",   "Grain loop", "Position", "Type",     "Cutoff",
    "Resonance", "Envelope", "Attack",     "Decay",    "Sustain",  "Release",   "Amount",    "Target",
    "LFO",       "Shape",    "Rate",       "Trig",      "Amount",   "Target",   "Envelope",  "Attack",    "Decay",
    "Sustain",   "Release",  "Amount",     "Reverb",   "Delay",    "Drive",     "Bit depth", "Volume",
    "Pan",       "Slice",    "Position",   "Add/remove", "Even",   "Auto slice", "Previews",
    "Autotune",  "Key",      "Scale",      "Retune",
};
static_assert(sizeof(kNames) / sizeof(kNames[0]) == kItemCount, "a name for every value");

bool isEnumItem(int id)
{
    switch (id)
    {
        case iPlayThru:
        case iStretchType:
        case iWerpSeg:
        case iWerpMode:
        case iGranShape:
        case iGranLoop:
        case iFilterType:
        case iAmpOn:
        case iLfoTarget:
        case iLfoOn:
        case iLfoShape:
        case iLfoRate:
        case iLfoTrig:
        case iEnvTarget:
        case iEnvOn:
        case iSliceEdit:
        case iSliceEven:
        case iSliceAuto:
        case iSliceBank:
        case iTuneKey:
        case iTuneScale: return true;
        default: return false;
    }
}

void add(SynthModel& m, int page, const char* name, const int16_t* ids, int count)
{
    const char* names[kMaxRows];
    bool en[kMaxRows];
    for (int i = 0; i < count && i < kMaxRows; i++)
    {
        names[i] = ids[i] >= 0 && ids[i] < kItemCount ? kNames[ids[i]] : "Sample";
        en[i] = ids[i] >= 0 ? isEnumItem(ids[i]) : true;
    }
    addGroup(m, page, name, ids, names, en, count < kMaxRows ? count : kMaxRows);
}

void title(SynthModel& m, int page, const char* t)
{
    snprintf(m.page[page].title, sizeof(m.page[page].title), "%s", t);
}
} // namespace

void buildModel(SynthModel& m, int modeGroup, int stretchType)
{
    clearModel(m);
    snprintf(m.theme, sizeof(m.theme), "Sample");
    title(m, kPageMain, "Play mode");
    {
        // the sample (its picture across the top), its points and tuning; then the mode's own
        title(m, kPageOsc, "Play");
        int16_t ids[8];
        int n = 0;
        ids[n++] = kItemSampleFirst;
        ids[n++] = iStart;
        ids[n++] = iEnd;
        if (modeGroup == kModeLoop)
        {
            ids[n++] = iLoop1;
            ids[n++] = iLoop2;
        }
        add(m, kPageOsc, "Sample", ids, n);
        const int16_t tune[3] = { iTune, iFine, iGlide };
        add(m, kPageOsc, "Tune", tune, 3);
        if (modeGroup == kModeStretch)
        {
            // Smooth: its grain; Werp: the segment and how it plays; Jungle: the cycle (the grain field)
            if (stretchType == 1)
            {
                const int16_t s[4] = { iStretchSteps, iStretchType, iWerpSeg, iWerpMode };
                add(m, kPageOsc, "Stretch", s, 4);
            }
            else
            {
                const int16_t s[3] = { iStretchSteps, iStretchType, iGrain };
                add(m, kPageOsc, "Stretch", s, 3);
            }
        }
        else if (modeGroup == kModeGranular)
        {
            const int16_t s[4] = { iGrain, iGranShape, iGranLoop, iGranPos };
            add(m, kPageOsc, "Grains", s, 4);
        }
    }
    {
        title(m, kPageFilter, "Filter");
        const int16_t f[3] = { iFilterType, iCutoff, iReso };
        add(m, kPageFilter, "Filter", f, 3);
    }
    {
        title(m, kPageAmp, "Amp");
        const int16_t a[6] = { iAttack, iDecay, iSustain, iRelease, iAmpOn, iAmpAmount };
        add(m, kPageAmp, "Amp envelope", a, 6);
    }
    {
        title(m, kPageLfo, "LFO");
        const int16_t l[6] = { iLfoTarget, iLfoOn, iLfoShape, iLfoRate, iLfoTrig, iLfoAmount };
        add(m, kPageLfo, "LFO", l, 6);
    }
    if (modeGroup == kModeSlice)
    {
        // a slice sample: its slices in place of the envelope page (the picture across the top)
        title(m, kPageEnv, "Slice");
        const int16_t a[4] = { kItemSampleFirst, iSliceSel, iSlicePos, iSliceEdit };
        add(m, kPageEnv, "Slices", a, 4);
        const int16_t b[4] = { iSliceEven, iSliceAuto, iPlayThru, iSliceBank };
        add(m, kPageEnv, "Make", b, 4);
    }
    else
    {
        title(m, kPageEnv, "Env");
        const int16_t e[7] = { iEnvAttack, iEnvDecay, iEnvSustain, iEnvRelease, iEnvTarget, iEnvOn, iEnvAmount };
        add(m, kPageEnv, "Envelope", e, 7);
    }
    {
        title(m, kPageFx, "FX");
        const int16_t sends[2] = { iReverb, iDelay };
        const int16_t colour[2] = { iDrive, iBits };
        add(m, kPageFx, "Sends", sends, 2);
        add(m, kPageFx, "Colour", colour, 2);
        const int16_t tune[4] = { iTuneAmount, iTuneKey, iTuneScale, iTuneSpeed };
        add(m, kPageFx, "Autotune", tune, 4);
    }
    title(m, kPagePatch, "Sample");
    finishModel(m);
    m.valid = true;
    m.engineCount = kModeCount; // Main: the play modes, one row each
    m.engineFirst = 0;
}

void fillView(SynthView& v, const SynthModel& m, int page, int view, int cursor, const Info& info)
{
    const PageModel& pm = m.page[page];
    const int views = (page == kPageMain || page == kPagePatch) ? 1 : (pm.viewCount ? pm.viewCount : 1);
    view = clampi(view, 0, views - 1);
    layoutPage(m, page, view, v.layout);
    const ViewLayout& l = v.layout;
    v.cursor = l.cellCount ? clampi(cursor, 0, l.cellCount - 1) : 0;
    v.shift = info.shift;
    v.editing = true;
    v.cute = v.jungle = v.angelic = false;
    v.look = kLookSeq; // its own look: the main sequencer's, in the track's colour
    v.tint = info.tint;

    {
        char kind[12];
        upper(kind, sizeof(kind), info.kindName);
        snprintf(v.synthName, sizeof(v.synthName), "SAMPLE %.12s", kind);
        char name[24];
        upper(name, sizeof(name), info.hasSample ? info.sampleName : "no sample");
        snprintf(v.headerInfo, sizeof(v.headerInfo), "TRK %d // %.20s", info.track + 1, name);
    }
    if (views > 1)
        snprintf(v.pageText, sizeof(v.pageText), "%d/%d", view + 1, views);
    else
        v.pageText[0] = 0;
    if (info.comparing)
        snprintf(v.title, sizeof(v.title), "COMPARE: as opened");
    else
        snprintf(v.title, sizeof(v.title), "%s", pm.title[0] ? pm.title : kPageNames[page]);

    // the pictures
    v.grains = SynthGrainView();
    v.grains.hasSample = info.hasSample;
    v.grains.caption = info.modeIndex >= 0 && info.modeIndex < kModeCount ? kModeNames[info.modeIndex] : "Granular";
    memcpy(v.grains.peaks, info.peaks, sizeof(v.grains.peaks));
    v.grains.heads = (uint8_t)clampi(info.markCount, 0, SynthGrainView::kMaxHeads);
    for (int k = 0; k < v.grains.heads; k++)
        v.grains.head[k] = info.marks[k];
    v.grains.slices = (uint8_t)clampi(info.sliceCount, 0, SynthGrainView::kMaxSlices);
    memcpy(v.grains.slice, info.slices, sizeof(v.grains.slice));
    v.grains.sliceSel = (int8_t)info.sliceSel;
    v.grains.sliceBank = (uint8_t)clampi(info.sliceBank, 0, 5);
    for (int p = 0; p < l.panelCount; p++)
    {
        v.panelTitle[p][0] = 0;
        v.panelInfo[p][0] = 0;
        memset(&v.graph[p], 0, sizeof(v.graph[p]));
        v.graph[p].handle = -1;
        const PanelPos& pp = l.panel[p];
        if (pp.group < 0 || pp.group >= pm.groupCount)
            continue;
        const Group& g = pm.groups[pp.group];
        upper(v.panelTitle[p], sizeof(v.panelTitle[p]), g.name[0] ? g.name : pm.title);
        SynthGraph& gr = v.graph[p];
        if (g.graph == kGraphEnv)
        {
            const float* e = page == kPageAmp ? info.amp : info.env;
            gr.a = e[0];
            gr.d = e[1];
            gr.s = e[2];
            gr.r = e[3];
        }
        else if (g.graph == kGraphFilter)
        {
            gr.cutoff = info.cutoff;
            gr.reso = info.reso;
            gr.filterType = (uint8_t)clampi(info.filterType, 0, 3);
            snprintf(v.panelInfo[p], sizeof(v.panelInfo[p]), "%s", info.item[iFilterType].value);
        }
        else if (g.graph == kGraphLfo)
        {
            gr.shape = info.lfoShape;
            gr.cycles = info.lfoCycles;
            snprintf(v.panelInfo[p], sizeof(v.panelInfo[p]), "%s", info.item[iLfoTarget].value);
        }
        if (g.count > 0 && g.id[0] == iTuneAmount && info.tuneHearing[0])
            snprintf(v.panelTitle[p], sizeof(v.panelTitle[p]), "HEARS %s", info.tuneHearing); // what it hears: "A4+12>A4"
        if (g.graph == kGraphEnv && page == kPageEnv)
            snprintf(v.panelInfo[p], sizeof(v.panelInfo[p]), "%s", info.item[iEnvTarget].value);
    }
    v.hint[0] = 0;
    v.pathText[0] = 0;
    v.warn = false;
    if (l.style == kStyleMain)
    {
        snprintf(v.panelTitle[0], sizeof(v.panelTitle[0]), "PLAY MODE");
        snprintf(v.panelTitle[1], sizeof(v.panelTitle[1]), "TRACK SOUND");
        snprintf(v.pathText, sizeof(v.pathText), "Middle on a mode: play the sample that way");
        snprintf(v.hint, sizeof(v.hint), "Slice / Stretch: the track becomes that type");
    }
    else if (l.style == kStylePatch)
    {
        snprintf(v.panelTitle[0], sizeof(v.panelTitle[0]), "THE SAMPLE");
        snprintf(v.panelTitle[1], sizeof(v.panelTitle[1]), "INIT / GO APE");
        snprintf(v.hint, sizeof(v.hint), "Middle: do it");
    }

    for (int i = 0; i < l.cellCount; i++)
    {
        const CellPos& c = l.cell[i];
        SynthCellText& t = v.cells[i];
        memset(&t, 0, sizeof(t));
        t.fill = -1;
        if (isEngineItem(c.id))
        {
            const int k = c.id - kItemEngineFirst;
            snprintf(t.label, sizeof(t.label), "%s", k < kModeCount ? kModeNames[k] : "");
            t.lit = k == info.modeIndex;
            continue;
        }
        if (isSampleItem(c.id))
        {
            snprintf(t.label, sizeof(t.label), "Sample");
            snprintf(t.value, sizeof(t.value), "%.15s", info.hasSample ? info.sampleName : "-");
            continue;
        }
        const SynthCellText* src = nullptr;
        switch (c.id)
        {
            case kItemVoices: src = &info.trackType; break;
            case kItemGain: src = &info.item[iVolume]; break;
            case kItemPan: src = &info.item[iPan]; break;
            case kItemReverb: src = &info.item[iReverb]; break;
            case kItemDelay: src = &info.item[iDelay]; break;
            case kItemLoad: src = &info.load; break;
            case kItemSave: src = &info.editor; break;
            case kItemSaveAs: src = &info.revert; break;
            case kItemInit: src = &info.init; break;
            case kItemGoApe: src = &info.goApe; break;
            case kItemApeAmount: src = &info.apeAmount; break;
            default: src = c.id >= 0 && c.id < kItemCount ? &info.item[c.id] : nullptr; break;
        }
        if (src != nullptr)
            t = *src;
        else
            snprintf(t.label, sizeof(t.label), "?");
    }

    for (int k = 0; k < 4; k++)
    {
        const int c = l.quick[k];
        v.quickActive[k] = (c >= 0 && c == v.cursor);
        if (c < 0 || c >= l.cellCount)
        {
            v.quick[k].label[0] = v.quick[k].value[0] = 0;
            continue;
        }
        abbreviate(v.cells[c].label, v.quick[k].label, (int)sizeof(v.quick[k].label) - 1);
        if (l.cell[c].kind == kCellAction)
            v.quick[k].value[0] = 0;
        else
            snprintf(v.quick[k].value, sizeof(v.quick[k].value), "%.9s", v.cells[c].value);
    }

    // the tabs: the page names, or with Shift the tools (a slice sample: its 8 previewed slices)
    static char s_sliceTabs[8][6];
    for (int i = 0; i < 8; i++)
    {
        if (v.shift && info.slicePreview)
        {
            const int k = info.sliceBank * 8 + i;
            if (k < info.sliceCount)
                snprintf(s_sliceTabs[i], sizeof(s_sliceTabs[i]), "S%d", k + 1);
            else
                s_sliceTabs[i][0] = 0;
            if (info.tabNames != nullptr)
            {
                const char* t = m.page[i].title;
                upper(info.tabNames[i], sizeof(info.tabNames[i]), i > kPageMain && t[0] && strlen(t) <= 6 ? t : kPageNames[i]);
            }
            v.tabText[i] = s_sliceTabs[i];
            v.tabOn[i] = k == info.sliceSel;
            continue;
        }
        const char* t = m.page[i].title;
        const bool own = i > kPageMain && t[0] && strlen(t) <= 6;
        if (info.tabNames != nullptr)
            upper(info.tabNames[i], sizeof(info.tabNames[i]), own ? t : kPageNames[i]);
        v.tabText[i] = v.shift ? kTools[i] : (info.tabNames != nullptr ? info.tabNames[i] : kPageNames[i]);
        v.tabOn[i] = v.shift ? (i == 4 && info.comparing) : (i == page);
    }
    snprintf(v.message, sizeof(v.message), "%s", info.message ? info.message : "");
    struct NoLists : SynthListSource
    {
        int values(int, int*, int) override { return 0; }
        void name(int, int, char* out, int len) override { snprintf(out, (size_t)len, "-"); }
        int current(int) override { return 0; }
    } none;
    fillLfoLists(v, info.lists != nullptr ? *info.lists : none);
}

} // namespace sampleui
} // namespace gibgob
