#include "gibgob/MainSeqControl.h"

#include "FT812.h"
#include "display.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace gibgob
{

using namespace mainseq;

namespace
{
constexpr uint32_t kBand[2] = { 0x26262E, 0x2E2E38 };
constexpr uint32_t kBandMuted = 0x1A1A20;
constexpr uint32_t kHit = 0xFFFFFF;
constexpr uint32_t kHitMuted = 0x8A8A94;
constexpr uint32_t kFillHit = color::kBox;
constexpr uint32_t kEmpty = color::kLine;
constexpr uint32_t kCursor = color::kSelect;
constexpr uint32_t kNoFillTag = 0x3C3C46;
constexpr uint32_t kFxMark = color::kFx1Btn;
constexpr int kWavePts = 17;
constexpr int kBudget = 1350;

void wave(int y, float amp, int phase, int16_t* xy)
{
    for (int i = 0; i < kWavePts; i++)
    {
        const int x = i * 50;
        const float a = (float)(x + phase) * 6.2831853f / 230.0f;
        xy[2 * i] = (int16_t)x;
        xy[2 * i + 1] = (int16_t)(y + amp * sinf(a) + amp * 0.3f * sinf((float)(x + phase * 3) / 37.0f));
    }
}

inline int stepX(int s)
{
    return kX0 + s * kStepX;
}
// quarter steps (0 .. 64) to x
inline int quarterX(int q)
{
    return kX0 - kStepX / 2 + q * kStepX / 4;
}
} // namespace

MainSeqControl::MainSeqControl(strControlProperties* properties)
  : cDisplayControl(controlIdGibGobTrackGrid, 1)
{
    if (properties)
    {
        posX = properties->x;
        posY = properties->y;
        width = properties->w;
        height = properties->h;
        style = properties->style;
        view = (MainSeqView*)properties->data;
    }
}

void MainSeqControl::update()
{
    if (view == nullptr)
        return;
    const MainSeqView& v = *view;
    const int fSmall = fonts[4].handle, fRegular = fonts[1].handle, fBold = fonts[3].handle;

    draw::begin(kBudget);
    if (drawHelp(v.help, fRegular, fBold) || drawWelcome(v.welcome, fRegular, fBold))
    {
        draw::end();
        return;
    }
    draw::color(color::kBg);
    draw::rect(0, kScreenTop, kScreenW - 1, 479);

    // ---- the info strip ----
    ParamBox boxes[4];
    static const uint32_t kBoxColor[4] = { color::kNoteBtn, color::kInstrBtn, color::kFx1Btn, color::kFx2Btn };
    for (int k = 0; k < 4; k++)
    {
        snprintf(boxes[k].label, sizeof(boxes[k].label), "%s", v.cloudLabel[k]);
        snprintf(boxes[k].value, sizeof(boxes[k].value), "%s", v.cloudValue[k]);
        boxes[k].color = kBoxColor[k];
    }
    drawInfoStrip(12, v.title, v.fillOn ? "FILL" : (v.mode[0] ? v.mode : nullptr), v.fillOn ? color::kBox : v.modeColor,
                  boxes, v.cloudLit, fRegular, fBold);

    // ---- the bands: the selected one wide, the others share the rest ----
    const int n = MainSeqView::kTracks;
    const int small = (kBot - kTop - kBigBand) / (n - 1);
    int edge[MainSeqView::kTracks + 1];
    edge[0] = kTop;
    for (int i = 0; i < n; i++)
        edge[i + 1] = edge[i] + (i == v.sel ? kBigBand : small);
    edge[n] = kBot;
    uint32_t col[MainSeqView::kTracks];
    for (int i = 0; i < n; i++)
    {
        const MainSeqRow& r = v.rows[i];
        col[i] = r.muted ? kBandMuted : (i == v.sel ? scaleColor(r.color, 42, 100) : kBand[i & 1]);
    }
    float amp = (float)small * 0.14f;
    amp = amp > 7.0f ? 7.0f : amp;
    int16_t xy[2 * kWavePts];
    for (int i = 0; i < n; i++)
    {
        wave(edge[i] - (i == 0 ? 4 : 0), i == 0 ? 3.0f : amp, i * 90, xy);
        draw::color(col[i]);
        draw::fillUnder(xy, kWavePts, 0, edge[i] - 12 < kTop - 4 ? kTop - 4 : edge[i] - 12, kScreenW - 1, kBot);
    }
    wave(edge[v.sel] - (v.sel == 0 ? 4 : 0), v.sel == 0 ? 3.0f : amp, v.sel * 90, xy);
    draw::color(v.rows[v.sel].color);
    draw::lineWidth(40);
    draw::lineStrip(xy, kWavePts);
    draw::lineWidth(16);

    // ---- the 4-step groups: every second group a little darker (step tracks) ----
    draw::alpha(70);
    draw::color(0x000000);
    for (int i = 0; i < n; i++)
    {
        const MainSeqRow& r = v.rows[i];
        if (!r.steps || !r.exists)
            continue;
        const int y1 = edge[i] + 7, y2 = edge[i + 1] - 7;
        if (y2 <= y1)
            continue;
        for (int g = 1; g < 4; g += 2)
        {
            if (!(r.exists & (0xF << (4 * g))))
                continue;
            draw::rect(stepX(4 * g) - kStepX / 2, y1, stepX(4 * g + 3) + kStepX / 2 - 1, y2);
        }
    }
    draw::alpha(255);

    // ---- the playhead: the step being played, on each track that plays one on this page ----
    for (int i = 0; i < n; i++)
    {
        const MainSeqRow& r = v.rows[i];
        if (r.play < 0)
            continue;
        draw::alpha(i == v.sel ? 70 : 55);
        draw::color(color::kPlayhead);
        if (i == v.sel)
            draw::roundRect(stepX(r.play) - 17, edge[i] + 4, stepX(r.play) + 17, edge[i + 1] - 6, 16);
        else
            draw::rect(stepX(r.play) - 15, edge[i] + 3, stepX(r.play) + 15, edge[i + 1] - 3);
    }
    draw::alpha(255);

    // ---- names and kinds ----
    for (int i = 0; i < n; i++)
    {
        const MainSeqRow& r = v.rows[i];
        const int mid = (edge[i] + edge[i + 1]) / 2;
        const bool sel = i == v.sel;
        draw::color(r.muted ? color::kTextDim : color::kText);
        if (sel)
        {
            draw::text(kNameX, mid - 8, strlen(r.name) <= 6 ? 30 : 29, OPT_CENTERY, r.name);
            draw::color(r.color);
            draw::text(kNameX + 2, mid + 22, fSmall, OPT_CENTERY, r.tag);
            if (r.steps)
            {
                draw::color(0xE8D8D0);
                for (int k = 0; k < 2; k++)
                {
                    draw::text(kNameX + 2, edge[i] + 18 + k * 18, fSmall, OPT_CENTERY, v.labelTop[k]);
                    draw::text(kNameX + 2, edge[i + 1] - 36 + k * 18, fSmall, OPT_CENTERY, v.labelBot[k]);
                }
            }
        }
        else
        {
            // (shorter when the mute / solo tag sits beside it)
            char shortName[12];
            snprintf(shortName, sizeof(shortName), (r.muted || r.soloed) ? "%.7s" : "%s", r.name);
            draw::text(kNameX + 2, mid, edge[i + 1] - edge[i] >= 30 ? fBold : fSmall, OPT_CENTERY, shortName);
        }
        // the kind's colour beside the name
        const int pill = sel ? 18 : 6;
        draw::color(r.muted ? color::kTextDim : r.color);
        draw::roundRect(4, mid - pill, 9, mid + pill, 3);
        if (r.muted || r.soloed)
        {
            draw::color(r.soloed ? color::kBox : color::kTextDim);
            draw::text(kX0 - kStepX / 2 - 6, sel ? mid + 22 : mid, fSmall, OPT_CENTERY | OPT_RIGHTX,
                       r.soloed ? "solo" : "mute");
        }
        if (sel && v.cursor < 0)
        {
            // the cursor on the name (Middle: the track's settings)
            draw::color(kCursor);
            draw::rect(kNameX, mid + 34, kNameX + 140, mid + 37);
        }
    }

    // ---- each track's steps or notes ----
    for (int i = 0; i < n; i++)
    {
        const MainSeqRow& r = v.rows[i];
        const bool sel = i == v.sel;
        const int mid = (edge[i] + edge[i + 1]) / 2;
        const int h = edge[i + 1] - edge[i];
        if (!r.steps)
        {
            // notes: a bar each, high notes higher
            const int y1 = edge[i] + (sel ? 14 : 5), y2 = edge[i + 1] - (sel ? 14 : 5);
            const int span = r.pitchHi > r.pitchLo ? r.pitchHi - r.pitchLo : 1;
            const int barH = sel ? 6 : (h >= 30 ? 3 : 2);
            draw::color(r.muted ? kHitMuted : scaleColor(r.color, 150, 100));
            for (int k = 0; k < r.noteCount; k++)
            {
                const int y = r.pitchHi > r.pitchLo ? y2 - (r.notePitch[k] - r.pitchLo) * (y2 - y1) / span : mid;
                const int x1 = quarterX(r.noteFrom[k]) + 1, x2 = quarterX(r.noteTo[k]) - 1;
                draw::rect(x1, y - barH / 2, x2 > x1 + 2 ? x2 : x1 + 2, y + barH / 2);
            }
            if (sel && v.cursor >= 0)
            {
                // the cursor: where the piano roll opens
                draw::color(kCursor);
                draw::rect(stepX(v.cursor) - kStepX / 2, edge[i] + 6, stepX(v.cursor) - kStepX / 2 + 2, edge[i + 1] - 8);
            }
            if (sel && r.noteCount == 0)
            {
                draw::color(color::kTextDim);
                draw::text((kX0 + stepX(15)) / 2, mid, fRegular, OPT_CENTER, "Middle: piano roll");
            }
            continue;
        }
        int R = sel ? 14 : (h * 32 / 100 < 9 ? h * 32 / 100 : 9);
        R = R < 3 ? 3 : R;
        if (sel && v.cursor >= 0)
        {
            const int16_t ring[3] = { (int16_t)stepX(v.cursor), (int16_t)mid, (int16_t)(R + 7) };
            const int16_t hole[3] = { (int16_t)stepX(v.cursor), (int16_t)mid, (int16_t)(R + 4) };
            draw::color(kCursor);
            draw::dots(ring, 1);
            draw::color(col[i]);
            draw::dots(hole, 1);
        }
        int16_t hits[3 * 16], gold[3 * 16], empty[3 * 16];
        int nh = 0, ng = 0, ne = 0;
        for (int s = 0; s < MainSeqView::kSteps; s++)
        {
            if (!(r.exists & (1 << s)))
                continue;
            if (r.hit & (1 << s))
            {
                int16_t* d = (r.fillOnly & (1 << s)) ? &gold[3 * ng++] : &hits[3 * nh++];
                d[0] = (int16_t)stepX(s);
                d[1] = (int16_t)mid;
                d[2] = (int16_t)R;
            }
            else
            {
                empty[3 * ne] = (int16_t)stepX(s);
                empty[3 * ne + 1] = (int16_t)mid;
                empty[3 * ne + 2] = (int16_t)(sel ? 4 : 2);
                ne++;
            }
        }
        draw::color(r.muted ? kHitMuted : kHit);
        draw::dots(hits, nh);
        draw::color(kFillHit);
        draw::dots(gold, ng);
        if (ne > 0)
        {
            draw::color(kEmpty);
            draw::dots(empty, ne);
        }
        int16_t holes[3 * 16];
        int nl = 0;
        for (int s = 0; s < MainSeqView::kSteps; s++)
            if ((r.exists & r.hit & r.noFill) & (1 << s))
            {
                holes[3 * nl] = (int16_t)stepX(s);
                holes[3 * nl + 1] = (int16_t)mid;
                holes[3 * nl + 2] = (int16_t)(R * 55 / 100);
                nl++;
            }
        if (nl > 0)
        {
            draw::color(col[i]);
            draw::dots(holes, nl);
        }
        if (sel && v.fxMark)
        {
            int16_t fx[3 * 16];
            int nf = 0;
            for (int s = 0; s < MainSeqView::kSteps; s++)
                if ((r.exists & r.hit & v.fxMark) & (1 << s))
                {
                    fx[3 * nf] = (int16_t)stepX(s);
                    fx[3 * nf + 1] = (int16_t)(mid + R + 9);
                    fx[3 * nf + 2] = 3;
                    nf++;
                }
            draw::color(kFxMark);
            draw::dots(fx, nf);
        }
    }

    // ---- the button bar: the tracks (Shift: the CHIMP OUT effects) ----
    drawBottomBar(v.bar, fBold);

    // ---- Shift + FX1 / FX2 held: the effect (lock) list under its box ----
    if (v.fxList >= 2 && v.fxList <= 3 && v.fxCount > 0)
    {
        constexpr int kRows = 7, kRowH = 24, boxW = 112;
        const int x1 = kScreenW - 4 * (boxW + 4) - 2 + v.fxList * (boxW + 4);
        const int y0 = kInfoY + kInfoH + 2;
        const uint32_t accent = v.fxList == 2 ? color::kFx1Btn : color::kFx2Btn;
        int first = v.fxSel - kRows / 2;
        first = first < 0 ? 0 : (first > v.fxCount - kRows ? (v.fxCount - kRows < 0 ? 0 : v.fxCount - kRows) : first);
        const int rows = v.fxCount < kRows ? v.fxCount : kRows;
        draw::color(accent);
        draw::rect(x1 - 2, y0 - 2, x1 + boxW + 2, y0 + rows * kRowH + 1);
        draw::color(color::kPanel);
        draw::rect(x1, y0, x1 + boxW, y0 + rows * kRowH - 1);
        for (int k2 = 0; k2 < rows; k2++)
        {
            const int k = first + k2;
            const int y = y0 + k2 * kRowH;
            if (k == v.fxSel)
            {
                draw::color(accent);
                draw::rect(x1, y, x1 + boxW, y + kRowH - 1);
            }
            draw::color(k == v.fxSel ? color::kTextDark : color::kText);
            draw::text(x1 + 8, y + kRowH / 2, k == v.fxSel ? fBold : fRegular, OPT_CENTERY, v.fxNames[k] ? v.fxNames[k] : "");
        }
        draw::color(color::kTextDim);
        if (first > 0)
            draw::text(x1 + boxW - 8, y0 + kRowH / 2, fSmall, OPT_CENTERY | OPT_RIGHTX, "^");
        if (first + rows < v.fxCount)
            draw::text(x1 + boxW - 8, y0 + (rows - 1) * kRowH + kRowH / 2, fSmall, OPT_CENTERY | OPT_RIGHTX, "v");
    }

    // ---- the selected step track's locks and fill tags (the first to go when room runs out) ----
    const MainSeqRow& selR = v.rows[v.sel];
    if (v.fxList < 0 && selR.steps)
    {
        const int i = v.sel;
        const int mid = (edge[i] + edge[i + 1]) / 2;
        for (int s = 0; s < MainSeqView::kSteps; s++)
        {
            const int x = stepX(s);
            if ((selR.exists & selR.hit & (selR.fillOnly | selR.noFill)) & (1 << s))
            {
                const bool only = selR.fillOnly & (1 << s);
                if (draw::room(20 + 40))
                {
                    const int w = only ? 32 : 36;
                    const int tx = x - w / 2;
                    draw::color(only ? kFillHit : kNoFillTag);
                    draw::rect(tx, mid - 30, tx + w, mid - 19);
                    draw::color(only ? color::kTextDark : color::kText);
                    draw::text(x, mid - 25, fSmall, OPT_CENTER, only ? "FILL" : "NO");
                }
            }
            draw::color(color::kText);
            for (int k = 0; k < 2; k++)
            {
                if (v.lockTop[s][k][0] && draw::room(12 + 40))
                    draw::text(x, edge[i] + 18 + k * 18, fSmall, OPT_CENTER, v.lockTop[s][k]);
                if (v.lockBot[s][k][0] && draw::room(12 + 40))
                    draw::text(x, edge[i + 1] - 36 + k * 18, fSmall, OPT_CENTER, v.lockBot[s][k]);
            }
        }
    }

    if (v.shift)
        drawShiftBorder();
    draw::end();
}

} // namespace gibgob
