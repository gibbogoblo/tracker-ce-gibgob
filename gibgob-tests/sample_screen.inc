// GibGob OS sample overview: every page of every play mode on the synth editor's screen, with the
// longest texts. Included by screen_test.cpp. SAMPLE_SVG=<dir>: the pages as pictures.
#include "gibgob/SampleEditView.h"

static int sampleTests(int limit)
{
    using namespace synthui;
    using namespace sampleui;
    static SynthModel model;
    static SynthView view;
    static Info info;
    static char tabs[8][10];
    strControlProperties prop; prop.y = 0; prop.w = 800; prop.h = 480; prop.data = &view;
    SynthEditControl sc(&prop);
    g_minY = 0;
    const char* const svgDir = getenv("SAMPLE_SVG");
    static const char* const kGroupNames[5] = { "one shot", "loop", "slice", "stretch", "granular" };
    // the longest values each box can show
    for (int k = 0; k < kItemCount; k++)
    {
        info.item[k] = SynthCellText();
        snprintf(info.item[k].label, sizeof(info.item[k].label), "%s", k == iCutoff ? "Cutoff (pitch)" : (k == iReso ? "Resonance (fdbk)" : "Grain loop"));
        snprintf(info.item[k].value, sizeof(info.item[k].value), "%s", "Off: an LFO");
        info.item[k].fill = (int8_t)(k * 7 % 100);
    }
    for (SynthCellText* t : { &info.trackType, &info.load, &info.editor, &info.revert, &info.init, &info.goApe, &info.apeAmount })
    { *t = SynthCellText(); snprintf(t->label, sizeof(t->label), "Sample editor"); snprintf(t->value, sizeof(t->value), "BONOBONGO"); t->fill = -1; }
    info.sampleName = "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"; info.kindName = "BONOBONGO"; info.hasSample = true;
    for (int b = 0; b < SynthGrainView::kBins; b++) info.peaks[b] = (uint8_t)(b * 37 % 256);
    info.markCount = 4; info.marks[0] = 0.0f; info.marks[1] = 1.0f; info.marks[2] = 0.3f; info.marks[3] = 0.7f;
    info.filterType = 3; info.filterOn = true; info.cutoff = 0.4f; info.reso = 0.8f;
    info.tabNames = tabs; info.message = "Too big for this mode (it needs the memory)";
    snprintf(info.tuneHearing, sizeof(info.tuneHearing), "C#10-50>C#10"); // the autotune's longest readout
    // each group in the colour of a track kind (the look follows the track)
    static const uint32_t kTints[5] = { color::kDrum, color::kMelodic, color::kSlice, color::kStretch, color::kBongo };
    for (int group = 0; group < 5; group++)
    {
        buildModel(model, group);
        info.tint = kTints[group];
        for (int page = 0; page < kPageCount; page++)
        {
            const int views = (page == kPageMain || page == kPagePatch) ? 1 : (model.page[page].viewCount ? model.page[page].viewCount : 1);
            if (page != kPageMain && page != kPagePatch && model.page[page].groupCount == 0)
            { printf("  sample: %s has nothing on page %d\n", kGroupNames[group], page); fails++; }
            if (group == kModeSlice && page == kPageEnv && strcmp(model.page[page].title, "Slice") != 0)
            { printf("  sample: a slice sample's page 6 is not Slice\n"); fails++; }
            for (int vw = 0; vw < views; vw++)
                for (int shift = 0; shift < 2; shift++)
                    for (int has = 0; has < 2; has++)
                    {
                        view = SynthView();
                        info.shift = shift; info.modeGroup = group; info.modeIndex = group; info.hasSample = has;
                        // a slice sample: 48 slices (the most), the second 8 previewed
                        info.sliceCount = group == kModeSlice ? 48 : 0;
                        for (int k = 0; k < 48; k++) info.slices[k] = (uint16_t)(k * 65535 / 48 + (k * 131) % 400);
                        info.sliceSel = group == kModeSlice ? 10 : -1; info.sliceBank = 1;
                        info.slicePreview = group == kModeSlice && has;
                        fillView(view, model, page, vw, 1, info);
                        for (int i = 0; i < view.layout.cellCount; i++)
                            if (!view.cells[i].label[0] || !strcmp(view.cells[i].label, "?"))
                            { printf("  sample: %s page %d box %d has no name\n", kGroupNames[group], page, i); fails++; }
                        // the envelopes are pictures with A D S R, the filter and LFO too
                        if (page == kPageAmp || (page == kPageEnv && group != kModeSlice))
                        {
                            bool env = false;
                            for (int p = 0; p < view.layout.panelCount; p++) env = env || view.layout.panel[p].graph == kGraphEnv;
                            if (!env) { printf("  sample: page %d has no envelope picture\n", page); fails++; }
                        }
                        char nm[64]; snprintf(nm, sizeof(nm), "sample %s %s%s%s%s, full", kGroupNames[group], kPageNames[page], vw ? " 2" : "", shift ? " shift" : "", has ? "" : " empty");
                        render(sc, nm, limit, shift);
                        if (svgDir && !shift && vw == 0 && has)
                        {
                            char path[256]; snprintf(path, sizeof(path), "%s/sample_%d_%d.svg", svgDir, group, page);
                            g_svg = fopen(path, "w");
                            if (g_svg) { fprintf(g_svg, "<svg xmlns='http://www.w3.org/2000/svg' width='800' height='480'>\n"); words = 0; sc.update(); fprintf(g_svg, "</svg>\n"); fclose(g_svg); g_svg = nullptr; }
                        }
                    }
        }
    }
    // a Stretch sample's styles: Werp shows its segment and mode, Smooth / Jungle the grain (cycle)
    for (int style = 0; style < 3; style++)
    {
        buildModel(model, kModeStretch, style);
        info.modeGroup = kModeStretch; info.shift = false; info.hasSample = true;
        view = SynthView();
        fillView(view, model, kPageOsc, 0, 1, info);
        bool seg = false, grain = false, type = false;
        for (int i = 0; i < view.layout.cellCount; i++)
        {
            seg = seg || view.layout.cell[i].id == iWerpSeg || view.layout.cell[i].id == iWerpMode;
            grain = grain || view.layout.cell[i].id == iGrain;
            type = type || view.layout.cell[i].id == iStretchType;
        }
        if (!type || seg != (style == 1) || grain == (style == 1))
        { printf("  sample: stretch style %d page wrong\n", style); fails++; }
        char nm[64]; snprintf(nm, sizeof(nm), "sample stretch style %d", style);
        render(sc, nm, limit, false);
    }
    g_minY = 27;
    return 0;
}
