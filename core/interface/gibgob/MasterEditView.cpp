// GibGob OS master screen (MasterEditView.h).
#include "gibgob/MasterEditView.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace gibgob
{
namespace masterui
{

using namespace synthui;

// Shift + a top button
const char* const kTools[8] = { "SONG FX", "PATT FX", "TO SONG", "INIT FX", "", "", "", "BACK" };
// the pages (top buttons)
const char* const kTabs[8] = { "MASTER", "COLOUR", "GLUE", "EQ", "SPACE", "MIXER", "LEVELS", "SCENE" };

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

const char* const kPageTitles[8] = { "Master out", "Colour FX", "Glue & duck", "Equaliser",
                                     "Reverb & delay", "Track volumes", "Mix levels", "Song / pattern FX" };

void add(SynthModel& m, int page, const char* name, const int16_t* ids, const char* const* names, const bool* en,
         int count, int graph = kGraphNone)
{
    addGroup(m, page, name, ids, names, en, count);
    // (plain pages: only the pictures asked for)
    PageModel& pm = m.page[page];
    for (int g = 0; g < pm.groupCount; g++)
        if (strncmp(pm.groups[g].name, name, sizeof(pm.groups[g].name) - 1) == 0)
            pm.groups[g].graph = (uint8_t)graph;
}
} // namespace

void buildModel(SynthModel& m, const char* const colourNames[2][4])
{
    clearModel(m);
    m.plain = true;
    snprintf(m.theme, sizeof(m.theme), "Master");
    for (int p = 0; p < 8; p++)
        snprintf(m.page[p].title, sizeof(m.page[p].title), "%s", kPageTitles[p]);
    {
        const int16_t out[2] = { mVolume, mSaturation };
        const char* on[2] = { "Volume", "Saturation" };
        const bool oe[2] = { false, true };
        add(m, 0, "Output", out, on, oe, 2);
        const int16_t lim[4] = { mLimThreshold, mLimAttack, mLimRelease, mLimKey };
        const char* ln[4] = { "Threshold", "Attack", "Release", "Key" };
        const bool le[4] = { false, false, false, true };
        add(m, 0, "Limiter", lim, ln, le, 4);
        const int16_t tone[2] = { mBass, mStereo };
        const char* tn[2] = { "Bass boost", "Stereo width" };
        const bool te[2] = { false, false };
        add(m, 0, "Tone & space", tone, tn, te, 2);
    }
    for (int k = 0; k < 2; k++)
    {
        const int16_t first = k == 0 ? mC1Type : mC2Type;
        const int16_t ids[5] = { first, (int16_t)(first + 1), (int16_t)(first + 2), (int16_t)(first + 3),
                                 (int16_t)(first + 4) };
        const char* names[5] = { "Effect", colourNames[k][0], colourNames[k][1], colourNames[k][2], colourNames[k][3] };
        const bool en[5] = { true, false, false, false, false };
        int count = 1;
        while (count < 5 && names[count] != nullptr && names[count][0])
            count++;
        add(m, 1, k == 0 ? "Colour 1" : "Colour 2", ids, names, en, count);
    }
    {
        const int16_t glue[2] = { mGlue, mGlueStyle };
        const char* gn[2] = { "Amount", "Style" };
        const bool ge[2] = { false, true };
        add(m, 2, "Glue", glue, gn, ge, 2);
        const int16_t duck[6] = { mDuckOn, mDuckTrack, mDuckDepth, mDuckRelease, mDuckShape, mDuckNoise };
        const char* dn[6] = { "Duck", "Kick track", "Depth", "Release", "Shape", "Noise ducks" };
        const bool de[6] = { true, true, false, true, true, true };
        add(m, 2, "Duck (last)", duck, dn, de, 6);
    }
    {
        const int16_t eq[5] = { mEq0, mEq1, mEq2, mEq3, mEq4 };
        const char* en[5] = { "115 Hz", "330 Hz", "990 Hz", "3 kHz", "9.9 kHz" };
        const bool ee[5] = { false, false, false, false, false };
        add(m, 3, "Bands", eq, en, ee, 5);
    }
    {
        const int16_t rev[5] = { mRevSize, mRevDamp, mRevPredelay, mRevDiffusion, mRevVolume };
        const char* rn[5] = { "Size", "Damp", "Predelay", "Diffusion", "Volume" };
        const bool re[5] = { false, false, false, false, false };
        add(m, 4, "Reverb", rev, rn, re, 5, kGraphReverb);
        const int16_t dly[6] = { mDlyTime, mDlySync, mDlyPingPong, mDlyFeedback, mDlyFilter, mDlyVolume };
        const char* dn[6] = { "Time", "Sync", "Ping-pong", "Feedback", "Filter", "Volume" };
        const bool dde[6] = { false, true, true, false, false, false };
        add(m, 4, "Delay", dly, dn, dde, 6, kGraphDelay);
    }
    {
        for (int h = 0; h < 2; h++)
        {
            int16_t ids[4];
            const char* names[4];
            bool en[4];
            static const char* const kTrackNames[8] = { "Track 1", "Track 2", "Track 3", "Track 4",
                                                        "Track 5", "Track 6", "Track 7", "Track 8" };
            for (int i = 0; i < 4; i++)
            {
                ids[i] = (int16_t)(mTrack0 + h * 4 + i);
                names[i] = kTrackNames[h * 4 + i];
                en[i] = false;
            }
            add(m, 5, h == 0 ? "Tracks 1-4" : "Tracks 5-8", ids, names, en, 4);
        }
    }
    {
        const int16_t mix[1] = { mDryMix };
        const char* mn[1] = { "Dry mix" };
        const bool me[1] = { false };
        add(m, 6, "Tracks", mix, mn, me, 1);
        const int16_t in[3] = { mLineIn, mInRevSend, mInDlySend };
        const char* inn[3] = { "Volume", "To reverb", "To delay" };
        const bool ine[3] = { false, false, false };
        add(m, 6, "Line in", in, inn, ine, 3);
        const int16_t syn[kSynthGains] = { mSynth0, (int16_t)(mSynth0 + 1), (int16_t)(mSynth0 + 2) };
        const char* sn[kSynthGains] = { "Synth 1", "Synth 2", "Synth 3" };
        const bool se[kSynthGains] = { false, false, false };
        add(m, 6, "Synths", syn, sn, se, kSynthGains);
    }
    {
        const int16_t sc[1] = { mScope };
        const char* scn[1] = { "Edit" };
        const bool sce[1] = { true };
        add(m, 7, "FX settings", sc, scn, sce, 1);
        const int16_t act[3] = { mCopyToPattern, mBackToSong, mInitFx };
        const char* an[3] = { "Song FX to pattern", "Pattern to song FX", "Init FX" };
        const bool ae[3] = { true, true, true };
        add(m, 7, "Do (Middle)", act, an, ae, 3);
    }
    finishModel(m);
    m.valid = true;
}

void fillView(SynthView& v, const SynthModel& m, int page, int view, int cursor, const Info& info)
{
    const PageModel& pm = m.page[page];
    const int views = pm.viewCount ? pm.viewCount : 1;
    view = clampi(view, 0, views - 1);
    layoutPage(m, page, view, v.layout);
    const ViewLayout& l = v.layout;
    v.cursor = l.cellCount ? clampi(cursor, 0, l.cellCount - 1) : 0;
    v.shift = info.shift;
    v.editing = true;
    v.cute = v.jungle = v.angelic = false;
    v.look = kLookSeq; // the main sequencer's look, in the master's own colour
    v.tint = 0x3A9FD9;
    snprintf(v.synthName, sizeof(v.synthName), "MASTER");
    snprintf(v.headerInfo, sizeof(v.headerInfo), "%.30s", info.scopeText ? info.scopeText : "");
    if (views > 1)
        snprintf(v.pageText, sizeof(v.pageText), "%d/%d", view + 1, views);
    else
        v.pageText[0] = 0;
    snprintf(v.title, sizeof(v.title), "%s", pm.title);
    v.grains = SynthGrainView();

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
        upper(v.panelTitle[p], sizeof(v.panelTitle[p]), g.name);
        if (g.graph == kGraphReverb)
            v.graph[p].amount = info.reverbAmount;
        else if (g.graph == kGraphDelay)
            v.graph[p].amount = info.delayAmount;
    }
    v.hint[0] = 0;
    v.pathText[0] = 0;
    v.warn = false;

    for (int i = 0; i < l.cellCount; i++)
    {
        const CellPos& c = l.cell[i];
        SynthCellText& t = v.cells[i];
        if (c.id >= 0 && c.id < kItemCount)
            t = info.item[c.id];
        else
        {
            memset(&t, 0, sizeof(t));
            t.fill = -1;
            snprintf(t.label, sizeof(t.label), "?");
        }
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
        snprintf(v.quick[k].value, sizeof(v.quick[k].value), "%.9s", v.cells[c].value);
    }

    for (int i = 0; i < 8; i++)
    {
        if (info.tabNames != nullptr)
            snprintf(info.tabNames[i], sizeof(info.tabNames[i]), "%s", kTabs[i]);
        v.tabText[i] = v.shift ? kTools[i] : (info.tabNames != nullptr ? info.tabNames[i] : kTabs[i]);
        v.tabOn[i] = !v.shift && i == page;
    }
    snprintf(v.message, sizeof(v.message), "%s", info.message ? info.message : "");
    struct NoLists : SynthListSource
    {
        int values(int, int*, int) override { return 0; }
        void name(int, int, char* out, int len) override { snprintf(out, (size_t)len, "-"); }
        int current(int) override { return 0; }
    } none;
    fillLfoLists(v, none);
}

} // namespace masterui
} // namespace gibgob
