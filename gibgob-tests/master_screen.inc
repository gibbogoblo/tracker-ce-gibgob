// GibGob OS master screen: all 8 pages, every colour effect in the two slots, with the longest
// texts. Included by screen_test.cpp. MASTER_SVG=<dir>: the pages as pictures.
#include "gibgob/MasterEditView.h"
#include "gibgob/MasterFx.h"

static int masterTests(int limit)
{
    using namespace synthui;
    using namespace masterui;
    namespace ms = gibgob::master;
    static SynthModel model;
    static SynthView view;
    static Info info;
    static char tabs[8][10];
    strControlProperties prop; prop.y = 0; prop.w = 800; prop.h = 480; prop.data = &view;
    SynthEditControl sc(&prop);
    g_minY = 0;
    const char* const svgDir = getenv("MASTER_SVG");
    for (int k = 0; k < kItemCount; k++)
    {
        info.item[k] = SynthCellText();
        snprintf(info.item[k].label, sizeof(info.item[k].label), "%s", "Song FX to pattern");
        snprintf(info.item[k].value, sizeof(info.item[k].value), "%s", "+12.0 dB WWWWW");
        info.item[k].fill = (int8_t)(k * 13 % 100);
    }
    info.scopeText = "PATTERN 255 FX (SONG'S)";
    info.message = "The song's FX copied to this pattern";
    info.tabNames = tabs;
    for (int a = 0; a < ms::kColourCount; a++)
    {
        const int b = (a + 2) % ms::kColourCount;
        const char* names[2][4];
        for (int p = 0; p < 4; p++)
        {
            names[0][p] = p < ms::colourInfo(a).paramCount ? ms::colourInfo(a).params[p].name : "";
            names[1][p] = p < ms::colourInfo(b).paramCount ? ms::colourInfo(b).params[p].name : "";
        }
        buildModel(model, names);
        for (int page = 0; page < 8; page++)
        {
            if (model.page[page].groupCount == 0)
            { printf("  master: page %d is empty\n", page); fails++; }
            const int views = model.page[page].viewCount ? model.page[page].viewCount : 1;
            for (int vw = 0; vw < views; vw++)
                for (int shift = 0; shift < 2; shift++)
                {
                    view = SynthView();
                    info.shift = shift;
                    fillView(view, model, page, vw, 1, info);
                    if (view.layout.style == kStyleMain || view.layout.style == kStylePatch || view.layout.style == kStyleLfo)
                    { printf("  master: page %d is laid out as a synth's special page\n", page); fails++; }
                    for (int i = 0; i < view.layout.cellCount; i++)
                        if (!view.cells[i].label[0] || !strcmp(view.cells[i].label, "?"))
                        { printf("  master: page %d box %d has no name\n", page, i); fails++; }
                    if (strcmp(view.tabText[page], kTabs[page]) != 0 && !shift)
                    { printf("  master: tab %d is '%s'\n", page, view.tabText[page]); fails++; }
                    char nm[64]; snprintf(nm, sizeof(nm), "master %s%s%s (%s/%s), full", kTabs[page], vw ? " 2" : "", shift ? " shift" : "", ms::colourInfo(a).name, ms::colourInfo(b).name);
                    render(sc, nm, limit, shift);
                    if (svgDir && !shift && vw == 0 && (a == ms::kColourCassette || page != 1))
                    {
                        char path[256]; snprintf(path, sizeof(path), "%s/master_%d_%d.svg", svgDir, page, a);
                        g_svg = fopen(path, "w");
                        if (g_svg) { fprintf(g_svg, "<svg xmlns='http://www.w3.org/2000/svg' width='800' height='480'>\n"); words = 0; sc.update(); fprintf(g_svg, "</svg>\n"); fclose(g_svg); g_svg = nullptr; }
                    }
                }
        }
        // every value the module can name has a box somewhere
        if (a == ms::kColourCassette)
        {
            bool seen[kItemCount] = { false };
            for (int page = 0; page < 8; page++)
            {
                const int views = model.page[page].viewCount ? model.page[page].viewCount : 1;
                for (int vw = 0; vw < views; vw++)
                {
                    view = SynthView();
                    fillView(view, model, page, vw, 0, info);
                    for (int i = 0; i < view.layout.cellCount; i++)
                        if (view.layout.cell[i].id >= 0 && view.layout.cell[i].id < kItemCount)
                            seen[view.layout.cell[i].id] = true;
                }
            }
            for (int k = 0; k < kItemCount; k++)
                if (!seen[k])
                { printf("  master: value %d is on no page\n", k); fails++; }
        }
    }
    g_minY = 27;
    return 0;
}
