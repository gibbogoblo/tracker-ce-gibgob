#include "gibgob/PianoRollControl.h"

#include "FT812.h"
#include "display.h"
#include "mtStructs.h"
#include <stdio.h>

namespace gibgob
{

namespace
{
constexpr uint32_t kRowBlack = 0x0B0E11;
constexpr uint32_t kRowC = 0x18222B;
constexpr uint32_t kGridStep = 0x20282F;
constexpr uint32_t kGridHalf = 0x151A1F; // between a step's two halves
constexpr uint32_t kGridBeat = 0x3A4752;
constexpr uint32_t kOutside = 0x050607;
constexpr uint32_t kKeyWhite = 0xC8CDD2;
constexpr uint32_t kKeyBlack = 0x2A3036;
constexpr uint32_t kNote = 0x3FB8AF;
constexpr uint32_t kNoteSelected = 0xFFB347;
constexpr uint32_t kSlide = 0xF4F1FF; // the ramp into a note that slides
constexpr uint32_t kFxLane = 0x221E30;  // a slice track's FX lane rows (every other one)
constexpr uint32_t kFxKey = 0x5B4A8C;   // ... and their keys
constexpr uint32_t kFxNote = color::kFx1Btn; // an FX note
constexpr uint32_t kCrosshair = 0x26313A;
constexpr uint32_t kOtherNote = 0xB7AEF5;  // other tracks' notes (drawn faint)
constexpr uint32_t kOtherKey = 0x9A8CF0;   // keys the other tracks play at the cursor

constexpr int kKeyW = 50;
constexpr int kGridTop = kInfoY + kInfoH + 3;
constexpr int kGridBottom = kBottomBarY - 5;
constexpr int kGridX1 = kKeyW;
constexpr int kGridX2 = kScreenW - 6;
constexpr int kReserve = 120; // words kept for ghost, box, cursor, playhead, border

inline bool isBlackKey(int pitch)
{
    int n = pitch % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}
int clampDraw(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// ---- the automation view (hold Menu): one lane of the track's synth parameters ----
constexpr uint32_t kAutoLine = 0xFF4FA3;  // the lane's line
constexpr uint32_t kAutoKey = 0x2FD3C4;   // keyframes
constexpr uint32_t kAutoBase = 0x6F8088;  // the sound's own value (dashed)
constexpr uint32_t kAutoPanel = 0x0E1215; // the lane's background

void drawAutoPicker(const AutoView& a, int fRegular, int fBold)
{
    if (!a.picking)
        return;
    {
        const int x0 = 120, x1 = kScreenW - 120, top = 74, rowH = 28, rows = kAutoPickRows;
        const int y1 = top + 44 + rows * rowH + 30;
        draw::color(color::kPanel);
        draw::rect(x0, top, x1, y1);
        draw::color(kAutoLine);
        draw::rect(x0, top, x1, top + 3);
        draw::color(color::kText);
        draw::text(x0 + 12, top + 22, fBold, OPT_CENTERY, a.pickReplace ? "Change the lane's parameter" : "Automate a parameter");
        char pos[16];
        snprintf(pos, sizeof(pos), "%d / %d", a.pickCount ? a.pickCursor + 1 : 0, a.pickCount);
        draw::color(color::kTextDim);
        draw::text(x1 - 12, top + 22, fRegular, OPT_CENTERY | OPT_RIGHTX, pos);
        for (int r = 0; r < rows; r++)
        {
            const int i = a.pickFirst + r;
            if (i >= a.pickCount)
                break;
            const int ry = top + 44 + r * rowH;
            if (i == a.pickCursor)
            {
                draw::color(kAutoLine);
                draw::rect(x0 + 8, ry, x1 - 8, ry + rowH - 3);
            }
            draw::color(i == a.pickCursor ? color::kTextDark : (a.pickUsed[i] ? color::kTextDim : color::kText));
            draw::text(x0 + 18, ry + (rowH - 3) / 2, i == a.pickCursor ? fBold : fRegular, OPT_CENTERY, a.pickName[i]);
            if (a.pickUsed[i])
                draw::text(x1 - 18, ry + (rowH - 3) / 2, fRegular, OPT_CENTERY | OPT_RIGHTX, "in use");
        }
        draw::color(color::kTextDim);
        draw::text(x0 + 12, y1 - 16, fRegular, OPT_CENTERY, "Up/Down: choose   +/-: page   Middle: pick   8: back");
    }
}

void drawAutomation(const PianoRollView& v, int fRegular, int fBold)
{
    const AutoView& a = *v.autoView;
    const int steps = v.stepsVisible > 0 ? v.stepsVisible : 16;
    const int gx1 = kGridX1, gx2 = kGridX2;
    const int gy1 = kGridTop + 8, gy2 = kGridBottom - 8; // a little room round the 0 and 100 % lines
    const int gridW = gx2 - gx1;
    const int ticksVisible = steps * v.gridTicks;
    const int firstTick = v.firstTick, lastTick = firstTick + ticksVisible;
    auto tickToX = [&](int tick) { return gx1 + ((tick - firstTick) * gridW) / ticksVisible; };
    auto valToY = [&](float val) { return gy2 - (int)(val * (float)(gy2 - gy1) + 0.5f); };
    const float pxPerStep = (float)gridW / (float)steps;

    // ---- background, the part past the track's end darker ----
    draw::color(color::kBg);
    draw::rect(0, kScreenTop, kScreenW - 1, kScreenTop + kScreenH - 1);
    draw::color(kAutoPanel);
    draw::rect(gx1, kGridTop, gx2, kGridBottom);
    if (v.patternTicks < lastTick)
    {
        draw::color(kOutside);
        draw::rect(tickToX(v.patternTicks), kGridTop, gx2, kGridBottom);
    }

    // ---- grid: steps (when wide enough), beats, and 25 / 50 / 75 % ----
    if (a.picking)
    {
        // the picker covers the lane: only the strip, the top row and the list
        drawInfoStrip(10, v.title, v.mode, v.modeColor, v.params, v.selectedParam, fRegular, fBold);
        drawBottomBar(v.bar, fBold);
        drawAutoPicker(a, fRegular, fBold);
        return;
    }
    draw::color(kGridStep);
    if (pxPerStep >= 14.0f)
    {
        for (int t = firstTick; t < lastTick; t += v.gridTicks)
            if ((t / v.gridTicks) % 4 != 0)
                draw::rect(tickToX(t), kGridTop, tickToX(t), kGridBottom);
    }
    for (int q = 1; q < 4; q++)
    {
        const int y = valToY(q * 0.25f);
        draw::rect(gx1, y, gx2, y);
    }
    draw::color(kGridBeat);
    for (int t = firstTick - firstTick % (4 * v.gridTicks); t < lastTick; t += 4 * v.gridTicks)
        if (t >= firstTick)
            draw::rect(tickToX(t), kGridTop, tickToX(t) + 1, kGridBottom);
    draw::color(kGridBeat);
    draw::rect(gx1, gy1, gx2, gy1);
    draw::rect(gx1, gy2, gx2, gy2);

    // ---- the scale on the left ----
    draw::color(color::kTextDim);
    draw::text(kKeyW - 6, gy1, fRegular, OPT_CENTERY | OPT_RIGHTX, "max");
    draw::text(kKeyW - 6, (gy1 + gy2) / 2, fRegular, OPT_CENTERY | OPT_RIGHTX, "50");
    draw::text(kKeyW - 6, gy2, fRegular, OPT_CENTERY | OPT_RIGHTX, "min");

    // ---- the track's notes, faint, so keyframes can line up with them ----
    if (v.pattern)
    {
        const int count = noteCount(v.pattern, v.track);
        int lo = 127, hi = 0;
        for (int i = 0; i < count; i++)
        {
            const Note n = getNote(v.pattern, v.track, i);
            lo = n.pitch < lo ? n.pitch : lo;
            hi = n.pitch > hi ? n.pitch : hi;
        }
        if (count > 0)
        {
            lo -= 2;
            hi += 2;
            const int span = hi - lo + 1;
            const int nh = clampDraw((gy2 - gy1) / span, 3, 14);
            draw::color(kNote);
            draw::alpha(55);
            for (int i = 0; i < count && draw::used() < kDrawBudget - 800; i++) // (the line, keyframes and strip come after)
            {
                const Note n = getNote(v.pattern, v.track, i);
                const int e = n.start + n.length;
                if (e <= firstTick || n.start >= lastTick)
                    continue;
                const int x1 = tickToX(n.start < firstTick ? firstTick : n.start);
                const int x2 = tickToX(e > lastTick ? lastTick : e) - 2;
                const int y = gy1 + ((hi - n.pitch) * (gy2 - gy1 - nh)) / (span > 1 ? span - 1 : 1);
                draw::rect(x1, y, x2 > x1 ? x2 : x1 + 1, y + nh - 1);
            }
            draw::alpha(255);
        }
    }

    // ---- the playhead ----
    if (v.playheadTick >= firstTick && v.playheadTick < lastTick)
    {
        const int x = tickToX(v.playheadTick);
        draw::color(color::kPlayhead);
        draw::rect(x, kGridTop, x + 1, kGridBottom);
    }

    const int cx1 = tickToX(a.cursorStep * v.gridTicks);
    const int cx = cx1 + (int)(pxPerStep / 2); // the keyframe sits in the middle of its step
    auto stepX = [&](float step) { return gx1 + (int)((step * v.gridTicks - firstTick) * gridW / ticksVisible + pxPerStep / 2); };

    if (!a.synth)
    {
        drawInfoStrip(10, v.title, v.mode, v.modeColor, v.params, v.selectedParam, fRegular, fBold);
        drawBottomBar(v.bar, fBold);
        draw::color(color::kText);
        draw::text(kScreenW / 2, (gy1 + gy2) / 2 - 14, fBold, OPT_CENTER, "Automation draws a synth's parameters");
        draw::color(color::kTextDim);
        draw::text(kScreenW / 2, (gy1 + gy2) / 2 + 14, fRegular, OPT_CENTER,
                   "Give this track a synth sound, then hold Menu again");
        return;
    }

    // ---- the cursor's step ----
    draw::color(color::kSelect);
    draw::alpha(26);
    draw::rect(cx1, kGridTop, cx1 + (int)pxPerStep - 1, kGridBottom);
    draw::alpha(255);

    if (!a.hasLane)
    {
        draw::color(color::kText);
        draw::text(kScreenW / 2, (gy1 + gy2) / 2 - 14, fBold, OPT_CENTER, "No automation on this track yet");
        draw::color(color::kTextDim);
        draw::text(kScreenW / 2, (gy1 + gy2) / 2 + 14, fRegular, OPT_CENTER,
                   "Press 8 (Add) and pick a parameter");
    }
    else
    {
        // ---- the sound's own value: dashed ----
        if (a.base >= 0)
        {
            const int y = valToY(a.base / 255.0f);
            draw::color(kAutoBase);
            for (int x = gx1; x < gx2; x += 16)
                draw::rect(x, y, x + 8 < gx2 ? x + 8 : gx2, y + 1);
        }

        // ---- the line and the colour under it ----
        const automation::Lane& l = a.lane;
        if (l.count > 0)
        {
            constexpr int kMaxPts = 160;
            int16_t xy[2 * (kMaxPts + 2)];
            int n = 0;
            const int every = (gridW + kMaxPts - 1) / kMaxPts < 3 ? 3 : (gridW + kMaxPts - 1) / kMaxPts;
            for (int x = gx1; x <= gx2 && n < kMaxPts; x += every)
            {
                const float step = (float)firstTick / v.gridTicks + (x - gx1 - pxPerStep / 2) / pxPerStep;
                const float val = automation::evaluate(l, step, 0.0f);
                xy[2 * n] = (int16_t)x;
                xy[2 * n + 1] = (int16_t)valToY(val);
                n++;
            }
            if (n > 0 && xy[2 * (n - 1)] < gx2)
            {
                // the last point on the right edge
                const float step = (float)firstTick / v.gridTicks + (gx2 - gx1 - pxPerStep / 2) / pxPerStep;
                xy[2 * n] = (int16_t)gx2;
                xy[2 * n + 1] = (int16_t)valToY(automation::evaluate(l, step, 0.0f));
                n++;
            }
            draw::color(kAutoLine);
            draw::alpha(45);
            int16_t fill[2 * (kMaxPts + 2)];
            for (int i = 0; i < 2 * n; i++)
                fill[i] = xy[i];
            draw::fillUnder(fill, n, gx1, gy1 - 8, gx2, gy2);
            draw::alpha(255);
            draw::lineWidth(48);
            draw::lineStrip(xy, n);

            // the slope under the cursor: lit, so +/- clearly bends it
            if (a.segment >= 0 && a.segment + 1 < l.count)
            {
                const int s1 = l.keys[a.segment].step, s2 = l.keys[a.segment + 1].step;
                int16_t seg[2 * 66];
                int m = 0;
                for (int i = 0; i <= 64; i++)
                {
                    const float step = s1 + (s2 - s1) * (i / 64.0f);
                    const int x = stepX(step);
                    if (x < gx1 || x > gx2)
                        continue;
                    seg[2 * m] = (int16_t)x;
                    seg[2 * m + 1] = (int16_t)valToY(automation::evaluate(l, step, 0.0f));
                    m++;
                }
                draw::color(color::kSelect);
                draw::lineWidth(80);
                draw::lineStrip(seg, m);
            }
            draw::lineWidth(16);

            // ---- keyframes ----
            int16_t dot[3 * automation::kMaxKeys];
            int nd = 0;
            for (int k = 0; k < l.count; k++)
            {
                const int x = stepX(l.keys[k].step);
                if (x < gx1 - 8 || x > gx2 + 8)
                    continue;
                dot[3 * nd] = (int16_t)x;
                dot[3 * nd + 1] = (int16_t)valToY(l.keys[k].value / 255.0f);
                dot[3 * nd + 2] = 7;
                nd++;
            }
            if (a.onKey >= 0 && a.onKey < l.count)
            {
                const int16_t ring[3] = { (int16_t)stepX(l.keys[a.onKey].step),
                                          (int16_t)valToY(l.keys[a.onKey].value / 255.0f), 12 };
                draw::color(color::kSelect);
                draw::dots(ring, 1);
            }
            draw::color(kAutoKey);
            draw::dots(dot, nd);
        }
        else
        {
            draw::color(color::kTextDim);
            draw::text(kScreenW / 2, kGridTop + 24, fRegular, OPT_CENTER,
                       "Middle: a keyframe here    +/-: its value");
        }
        // where the cursor meets the line (no keyframe there)
        if (a.onKey < 0 && l.count > 0)
        {
            const int16_t mark[3] = { (int16_t)cx,
                                      (int16_t)valToY(automation::evaluate(l, (float)a.cursorStep, 0.0f)), 4 };
            draw::color(color::kText);
            draw::dots(mark, 1);
        }
    }

    drawInfoStrip(10, v.title, v.mode, v.modeColor, v.params, v.selectedParam, fRegular, fBold);
    drawBottomBar(v.bar, fBold);

    drawAutoPicker(a, fRegular, fBold);
}
} // namespace

PianoRollControl::PianoRollControl(strControlProperties* properties)
  : cDisplayControl(controlIdGibGobPianoRoll, 1)
{
    if (properties)
    {
        posX = properties->x;
        posY = properties->y;
        width = properties->w;
        height = properties->h;
        style = properties->style;
        view = (PianoRollView*)properties->data;
    }
}

void PianoRollControl::update()
{
    if (view == nullptr)
        return;

    const int fRegular = fonts[1].handle;
    const int fBold = fonts[3].handle;

    const int rows = view->rowsVisible > 0 ? view->rowsVisible : 12;
    const int steps = view->stepsVisible > 0 ? view->stepsVisible : 16;
    const int rh = (kGridBottom - kGridTop) / rows;
    const int gy1 = kGridTop;
    const int gy2 = gy1 + rh * rows - 1;
    const int gridW = kGridX2 - kGridX1;
    const int ticksVisible = steps * view->gridTicks;
    const int firstTick = view->firstTick;
    const int lastTick = firstTick + ticksVisible;
    const int bottomPitch = view->topPitch - rows + 1;
    const int cellW = gridW / steps;
    const bool tiny = rh < 12 || cellW < 12;
    const int pad = tiny ? 1 : 2;

    auto tickToX = [&](int tick) { return kGridX1 + ((tick - firstTick) * gridW) / ticksVisible; };
    auto pitchToY = [&](int pitch) { return gy1 + (view->topPitch - pitch) * rh; };

    draw::begin(kDrawBudget);

    if (drawHelp(view->help, fRegular, fBold))
    {
        draw::end();
        return;
    }
    draw::setLighten(view->shift);

    if (view->autoView != nullptr)
    {
        drawAutomation(*view, fRegular, fBold);
        if (view->shift)
            drawShiftBorder();
        draw::end();
        return;
    }

    // ---- background ----
    draw::color(color::kBg);
    draw::rect(0, kScreenTop, kScreenW - 1, kScreenTop + kScreenH - 1);

    // ---- rows: black keys darker, C rows tinted (drawn per colour) ----
    const bool slices = view->sliceCount > 0;
    const int lastSlice = kFirstSliceNote + view->sliceCount - 1;
    if (slices)
    {
        // every other slice a little darker; rows past the slices greyed out
        draw::color(kRowBlack);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (pitch >= kFirstSliceNote && pitch <= lastSlice && ((pitch - kFirstSliceNote) & 1))
                draw::rect(kGridX1, gy1 + r * rh, kGridX2, gy1 + r * rh + rh - 1);
        }
        draw::color(kOutside);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if ((pitch < kFirstSliceNote && !isSliceFxPitch(pitch)) || pitch > lastSlice)
                draw::rect(kGridX1, gy1 + r * rh, kGridX2, gy1 + r * rh + rh - 1);
        }
        // the FX lane under slice 1: its own tint, a line between it and the slices
        draw::color(kFxLane);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (isSliceFxPitch(pitch) && (sliceFxOfPitch(pitch) & 1))
                draw::rect(kGridX1, gy1 + r * rh, kGridX2, gy1 + r * rh + rh - 1);
        }
        const int laneTop = kFirstSliceNote - 1;
        if (laneTop <= view->topPitch && laneTop > view->topPitch - rows)
        {
            draw::color(color::kSlice);
            const int y = gy1 + (view->topPitch - laneTop) * rh;
            draw::rect(2, y - 1, kGridX2, y);
        }
    }
    else
    {
        draw::color(kRowBlack);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (isBlackKey(pitch))
                draw::rect(kGridX1, gy1 + r * rh, kGridX2, gy1 + r * rh + rh - 1);
        }
        draw::color(kRowC);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (pitch % 12 == 0)
                draw::rect(kGridX1, gy1 + r * rh, kGridX2, gy1 + r * rh + rh - 1);
        }
    }

    // ---- crosshair on the cursor row and column (helps when zoomed out) ----
    draw::color(kCrosshair);
    if (view->cursorPitch <= view->topPitch && view->cursorPitch >= bottomPitch)
    {
        int y = pitchToY(view->cursorPitch);
        draw::rect(kGridX1, y, kGridX2, y + rh - 1);
    }
    if (view->cursorTick >= firstTick && view->cursorTick < lastTick)
    {
        draw::rect(tickToX(view->cursorTick), gy1, tickToX(view->cursorTick + view->gridTicks) - 1, gy2);
    }

    // ---- past the pattern end ----
    if (view->patternTicks < lastTick)
    {
        int x = tickToX(view->patternTicks > firstTick ? view->patternTicks : firstTick);
        draw::color(kOutside);
        draw::rect(x, gy1, kGridX2, gy2);
    }

    const bool overlayOpen = view->menu.active || view->picker.active;

    // ---- grid lines (0.61: the squares are half steps; the line between a step's halves is fainter) ----
    const int stepW = (gridW * kTicksPerStep) / ticksVisible;
    if (view->gridTicks < kTicksPerStep && cellW >= 6 && !overlayOpen)
    {
        draw::color(kGridHalf);
        for (int s = firstTick / kTicksPerStep; s * kTicksPerStep <= lastTick; s++)
        {
            const int x = tickToX(s * kTicksPerStep + kTicksPerStep / 2);
            if (x >= kGridX1 && x <= kGridX2)
                draw::rect(x, gy1, x, gy2);
        }
    }
    if (stepW >= 8 && !overlayOpen)
    {
        draw::color(kGridStep);
        for (int s = firstTick / kTicksPerStep; s * kTicksPerStep <= lastTick; s++)
        {
            if (s % 4 == 0)
                continue;
            int x = tickToX(s * kTicksPerStep);
            if (x >= kGridX1 && x <= kGridX2)
                draw::rect(x, gy1, x, gy2);
        }
    }
    if (rh >= 8 && !overlayOpen)
    {
        draw::color(kGridStep);
        for (int r = 1; r < rows; r++)
            draw::rect(kGridX1, gy1 + r * rh, kGridX2, gy1 + r * rh);
    }
    draw::color(kGridBeat);
    for (int s = firstTick / kTicksPerStep; s * kTicksPerStep <= lastTick; s++)
    {
        if (s % 4 != 0)
            continue;
        int x = tickToX(s * kTicksPerStep);
        if (x >= kGridX1 && x <= kGridX2)
            draw::rect(x, gy1, x, gy2);
    }

    // ---- slice keys: "S1".."Sn", slices on a top button in the slice colour ----
    if (slices)
    {
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (pitch < kFirstSliceNote || pitch > lastSlice)
                continue;
            bool onButton = false;
            for (int b = 0; b < 8; b++)
                onButton = onButton || (kFirstSliceNote + view->sliceButton[b] == pitch);
            draw::color(onButton ? color::kSlice : kKeyWhite);
            draw::rect(2, gy1 + r * rh, kKeyW - 3, gy1 + r * rh + (rh > 2 ? rh - 2 : rh));
        }
        const bool few = rh < 14 || overlayOpen;
        draw::color(color::kTextDark);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (pitch < kFirstSliceNote || pitch > lastSlice)
                continue;
            int s = pitch - kFirstSliceNote;
            if (few && (s % 4) != 0)
                continue;
            char t[12];
            snprintf(t, sizeof(t), "S%d", s + 1);
            draw::text(6, gy1 + r * rh + rh / 2, fRegular, OPT_CENTERY, t);
        }
        // the FX lane's keys: the effect names (Shift + top 1-8 plays them)
        draw::color(kFxKey);
        for (int r = 0; r < rows; r++)
            if (isSliceFxPitch(view->topPitch - r))
                draw::rect(2, gy1 + r * rh, kKeyW - 3, gy1 + r * rh + (rh > 2 ? rh - 2 : rh));
        draw::color(color::kText);
        for (int r = 0; r < rows; r++)
        {
            const int pitch = view->topPitch - r;
            if (!isSliceFxPitch(pitch) || (few && rh < 10))
                continue;
            draw::text(6, gy1 + r * rh + rh / 2, rh < 14 ? fonts[4].handle : fRegular, OPT_CENTERY,
                       kSliceFxNames[sliceFxOfPitch(pitch)]);
        }
    }
    else
    {
    // ---- piano keys ----
    draw::color(kKeyWhite);
    for (int r = 0; r < rows; r++)
    {
        if (!isBlackKey(view->topPitch - r))
            draw::rect(2, gy1 + r * rh, kKeyW - 3, gy1 + r * rh + (rh > 2 ? rh - 2 : rh));
    }
    draw::color(kKeyBlack);
    for (int r = 0; r < rows; r++)
    {
        if (isBlackKey(view->topPitch - r))
            draw::rect(2, gy1 + r * rh, kKeyW - 3, gy1 + r * rh + (rh > 2 ? rh - 2 : rh));
    }
    // ghost notes on: light the keys the other melodic tracks play at the cursor
    if (view->otherTracks && view->pattern)
    {
        uint32_t lit[4] = { 0, 0, 0, 0 };
        for (int t = 0; t < kTracks; t++)
        {
            if (t == view->track || !isMelodic(view->pattern, t) || isSliceTrack(view->pattern, t))
                continue;
            const int len = trackSteps(view->pattern, t) * kTicksPerStep;
            const int at = len > 0 ? view->cursorTick % len : 0;
            const int count = noteCount(view->pattern, t);
            for (int i = 0; i < count; i++)
            {
                const Note n = getNote(view->pattern, t, i);
                const int s = n.start, e = n.start + n.length;
                if ((at >= s && at < e) || (e > len && at < e - len))
                    lit[n.pitch >> 5] |= 1u << (n.pitch & 31);
            }
        }
        draw::color(kOtherKey);
        for (int r = 0; r < rows; r++)
        {
            const int pitch = view->topPitch - r;
            if (pitch >= 0 && pitch <= 127 && ((lit[pitch >> 5] >> (pitch & 31)) & 1))
                draw::rect(2, gy1 + r * rh, kKeyW - 3, gy1 + r * rh + (rh > 2 ? rh - 2 : rh));
        }
    }

    // key labels: when rows get small only the C notes are named
    const bool fewLabels = rh < 14 || overlayOpen;
    draw::color(color::kTextDark);
    for (int r = 0; r < rows; r++)
    {
        int pitch = view->topPitch - r;
        if (pitch < 0 || pitch > 127 || isBlackKey(pitch))
            continue;
        if (fewLabels && pitch % 12 != 0)
            continue;
        draw::text(6, gy1 + r * rh + rh / 2, fRegular, OPT_CENTERY, mtNotes[pitch]);
    }
    if (!fewLabels)
    {
        draw::color(color::kText);
        for (int r = 0; r < rows; r++)
        {
            int pitch = view->topPitch - r;
            if (pitch < 0 || pitch > 127 || !isBlackKey(pitch))
                continue;
            draw::text(6, gy1 + r * rh + rh / 2, fRegular, OPT_CENTERY, mtNotes[pitch]);
        }
    }
    } // piano keys

    // ---- fixed furniture before the notes, so notes can never push it out ----
    drawInfoStrip(10, view->title, view->mode, view->modeColor, view->params, view->selectedParam, fRegular, fBold);
    drawBottomBar(view->bar, fBold);

    const bool overlay = view->menu.active || view->picker.active;

    // ---- a top button being retuned: its row lit, under the notes ----
    if (view->highlightPitch >= bottomPitch && view->highlightPitch <= view->topPitch && !overlay)
    {
        draw::color(view->highlightColor);
        draw::alpha(70);
        draw::rect(tickToX(firstTick), pitchToY(view->highlightPitch), tickToX(lastTick) - 1,
                   pitchToY(view->highlightPitch) + rh - 1);
        draw::alpha(255);
    }

    // ---- notes: selected rims first, then bodies in three brightness passes ----
    if (view->pattern && !overlay)
    {
        int count = noteCount(view->pattern, view->track);

        auto noteRect = [&](const Note& n, int& x1, int& y1, int& x2, int& y2) -> bool {
            if (n.pitch > view->topPitch || n.pitch < bottomPitch)
                return false;
            int s = n.start, e = n.start + n.length;
            if (e <= firstTick || s >= lastTick)
                return false;
            x1 = tickToX(s < firstTick ? firstTick : s);
            x2 = tickToX(e > lastTick ? lastTick : e) - pad;
            if (x2 < x1 + 2)
                x2 = x1 + 2;
            y1 = pitchToY(n.pitch) + pad;
            y2 = pitchToY(n.pitch) + rh - 1 - pad;
            if (y2 < y1 + 1)
                y2 = y1 + 1;
            return true;
        };

        draw::color(color::kSelect);
        for (int i = 0; i < count; i++)
        {
            Note n = getNote(view->pattern, view->track, i);
            if (!(n.flags & kNoteFlagSelected))
                continue;
            int x1, y1, x2, y2;
            if (noteRect(n, x1, y1, x2, y2) && draw::room(3 + kReserve))
                draw::rect(x1 - 1, y1 - 1, x2 + 1, y2 + 1);
        }

        for (int pass = 0; pass < 6; pass++)
        {
            bool selPass = pass >= 3;
            int level = pass % 3; // 0 = soft, 1 = medium, 2 = loud
            draw::color(scaleColor(selPass ? kNoteSelected : kNote, level == 2 ? 100 : (level == 1 ? 78 : 52), 100));
            for (int i = 0; i < count; i++)
            {
                Note n = getNote(view->pattern, view->track, i);
                bool sel = (n.flags & kNoteFlagSelected) != 0;
                if (sel != selPass || (slices && isSliceFxPitch(n.pitch)))
                    continue;
                int v = n.velocity ? n.velocity : 100;
                int noteLevel = v >= 110 ? 2 : (v >= 70 ? 1 : 0);
                if (n.chance() < 100 && noteLevel > 0)
                    noteLevel--; // notes with a chance look fainter
                if (noteLevel != level)
                    continue;
                int x1, y1, x2, y2;
                if (noteRect(n, x1, y1, x2, y2) && draw::room(3 + kReserve))
                    draw::rect(x1, y1, x2, y2);
            }
        }
        // a slice track's FX notes: in the FX colour (their velocity is a setting, not loudness)
        if (slices)
            for (int selPass = 0; selPass < 2; selPass++)
            {
                draw::color(selPass ? kNoteSelected : kFxNote);
                for (int i = 0; i < count; i++)
                {
                    Note n = getNote(view->pattern, view->track, i);
                    if (!isSliceFxPitch(n.pitch) || ((n.flags & kNoteFlagSelected) != 0) != (selPass != 0))
                        continue;
                    int x1, y1, x2, y2;
                    if (noteRect(n, x1, y1, x2, y2) && draw::room(3 + kReserve))
                        draw::rect(x1, y1, x2, y2);
                }
            }
    }

    // ---- slides: a ramp from the note before into the note that slides ----
    if (view->pattern && !overlay)
    {
        const int count = noteCount(view->pattern, view->track);
        draw::lineWidth(tiny ? 16 : 32);
        draw::color(kSlide);
        for (int i = 0; i < count; i++)
        {
            const Note n = getNote(view->pattern, view->track, i);
            if (!(n.flags & kNoteFlagSlide) || n.start < firstTick || n.start >= lastTick)
                continue;
            if (n.pitch > view->topPitch || n.pitch < bottomPitch)
                continue;
            // the note before: the one starting last before this one
            int from = -1, fromStart = -1;
            for (int k = 0; k < count; k++)
            {
                const Note o = getNote(view->pattern, view->track, k);
                if (o.start < n.start && (int)o.start > fromStart)
                {
                    fromStart = o.start;
                    from = o.pitch;
                }
            }
            if (from < 0 || from == n.pitch || !draw::room(8 + kReserve))
                continue;
            const int x2 = tickToX(n.start);
            const int x1 = x2 - (cellW < 24 ? cellW : 24);
            const int yTo = pitchToY(n.pitch) + rh / 2;
            int yFrom = pitchToY(from) + rh / 2;
            // a note before off the view: the ramp starts at the edge
            yFrom = yFrom < gy1 ? gy1 : (yFrom > gy2 ? gy2 : yFrom);
            const int16_t xy[4] = { (int16_t)(x1 < kGridX1 ? kGridX1 : x1), (int16_t)yFrom, (int16_t)x2, (int16_t)yTo };
            draw::lineStrip(xy, 2);
        }
        draw::lineWidth(16);
    }

    // ---- syllables on the notes (a singing synth), where a note is wide enough ----
    if (view->syllables && view->pattern && !overlay && rh >= 12)
    {
        const int fSmall = fonts[4].handle;
        int count = noteCount(view->pattern, view->track);
        draw::color(color::kTextDark);
        for (int i = 0; i < count; i++)
        {
            const Note n = getNote(view->pattern, view->track, i);
            if (n.pitch > view->topPitch || n.pitch < bottomPitch)
                continue;
            int s = n.start, e = n.start + n.length;
            if (e <= firstTick || s >= lastTick || s < firstTick)
                continue;
            const int x1 = tickToX(s), x2 = tickToX(e > lastTick ? lastTick : e) - pad;
            if (x2 - x1 < 26 || !draw::room(14 + kReserve))
                continue;
            draw::text(x1 + 3, pitchToY(n.pitch) + rh / 2, fSmall, OPT_CENTERY, view->syllables[noteSyllable(n)]);
        }
    }

    // ---- chord names on the notes that carry a Canopy chord (a chord synth) ----
    if (view->chordLabels && view->pattern && !overlay && rh >= 12)
    {
        const int fSmall = fonts[4].handle;
        int count = noteCount(view->pattern, view->track);
        draw::color(color::kTextDark);
        for (int i = 0; i < count; i++)
        {
            const Note n = getNote(view->pattern, view->track, i);
            const int slot = noteChordSlot(n);
            if (slot <= 0 || n.pitch > view->topPitch || n.pitch < bottomPitch)
                continue;
            int s = n.start, e = n.start + n.length;
            if (e <= firstTick || s >= lastTick || s < firstTick)
                continue;
            const int x1 = tickToX(s), x2 = tickToX(e > lastTick ? lastTick : e) - pad;
            if (x2 - x1 < 26 || !draw::room(14 + kReserve))
                continue;
            draw::text(x1 + 3, pitchToY(n.pitch) + rh / 2, fSmall, OPT_CENTERY, view->chordLabels[slot - 1]);
        }
    }

    // ---- the other melodic tracks' notes: faint, behind nothing, dropped first ----
    if (view->otherTracks && view->pattern && !overlay)
    {
        draw::color(kOtherNote);
        draw::alpha(70);
        for (int t = 0; t < kTracks; t++)
        {
            if (t == view->track || !isMelodic(view->pattern, t) || isSliceTrack(view->pattern, t))
                continue;
            const int len = trackSteps(view->pattern, t) * kTicksPerStep;
            if (len <= 0)
                continue;
            const int count = noteCount(view->pattern, t);
            for (int i = 0; i < count; i++)
            {
                const Note n = getNote(view->pattern, t, i);
                if (n.pitch > view->topPitch || n.pitch < bottomPitch)
                    continue;
                // that track loops under this one, from the same start
                for (int s = n.start; s < lastTick && s < view->patternTicks; s += len)
                {
                    const int e = s + n.length;
                    if (e <= firstTick)
                        continue;
                    int x1 = tickToX(s < firstTick ? firstTick : s);
                    int x2 = tickToX(e > lastTick ? lastTick : e) - pad;
                    if (x2 < x1 + 2)
                        x2 = x1 + 2;
                    const int y1 = pitchToY(n.pitch) + pad;
                    int y2 = pitchToY(n.pitch) + rh - 1 - pad;
                    if (y2 < y1 + 1)
                        y2 = y1 + 1;
                    if (draw::room(3 + kReserve))
                        draw::rect(x1, y1, x2, y2);
                }
            }
        }
        draw::alpha(255);
    }

    // ---- ghost notes ----
    int gs = view->cursorTick + view->ghostNudge;
    int ge = gs + view->ghostLength;
    if (view->showGhost && !overlay)
    {
        draw::color(color::kSelect);
        draw::alpha(80);
        for (int i = 0; i < view->ghostCount; i++)
        {
            int p = view->ghostPitches[i];
            if (p > view->topPitch || p < bottomPitch)
                continue;
            int x1 = tickToX(gs < firstTick ? firstTick : gs);
            int x2 = tickToX(ge > lastTick ? lastTick : ge) - pad;
            if (x2 < x1 + 2)
                x2 = x1 + 2;
            int y1 = pitchToY(p) + pad;
            int y2 = pitchToY(p) + rh - 1 - pad;
            if (y2 < y1 + 1)
                y2 = y1 + 1;
            draw::rect(x1, y1, x2, y2);
        }
        draw::alpha(255);
        // the syllable the ghost will sing
        if (view->syllables && rh >= 12 && view->ghostCount > 0)
        {
            const int p = view->ghostPitches[0];
            if (p <= view->topPitch && p >= bottomPitch && gs >= firstTick && gs < lastTick)
            {
                draw::color(color::kSelect);
                draw::text(tickToX(gs) + 3, pitchToY(p) + rh / 2, fonts[4].handle, OPT_CENTERY,
                           view->syllables[view->ghostSyllable & 7]);
            }
        }
        // the chord the ghost will carry
        if (view->chordLabels && view->ghostChordSlot > 0 && rh >= 12 && view->ghostCount > 0)
        {
            const int p = view->ghostPitches[0];
            if (p <= view->topPitch && p >= bottomPitch && gs >= firstTick && gs < lastTick)
            {
                draw::color(color::kSelect);
                draw::text(tickToX(gs) + 3, pitchToY(p) + rh / 2, fonts[4].handle, OPT_CENTERY,
                           view->chordLabels[(view->ghostChordSlot - 1) % kChordLockSlots]);
            }
        }
    }

    // ---- box selection ----
    if (view->boxActive)
    {
        int t1 = view->boxTick1 < view->boxTick2 ? view->boxTick1 : view->boxTick2;
        int t2 = (view->boxTick1 < view->boxTick2 ? view->boxTick2 : view->boxTick1) + view->gridTicks;
        int pHi = view->boxPitch1 > view->boxPitch2 ? view->boxPitch1 : view->boxPitch2;
        int pLo = view->boxPitch1 > view->boxPitch2 ? view->boxPitch2 : view->boxPitch1;
        if (pHi > view->topPitch)
            pHi = view->topPitch;
        if (pLo < bottomPitch)
            pLo = bottomPitch;
        if (t1 < lastTick && t2 > firstTick && pHi >= pLo)
        {
            int x1 = tickToX(t1 < firstTick ? firstTick : t1);
            int x2 = tickToX(t2 > lastTick ? lastTick : t2);
            int y1 = pitchToY(pHi);
            int y2 = pitchToY(pLo) + rh - 1;
            draw::color(color::kBox);
            draw::alpha(45);
            draw::rect(x1, y1, x2, y2);
            draw::alpha(255);
            draw::frame(x1, y1, x2, y2, 2);
        }
    }

    // ---- playhead ----
    if (view->playheadTick >= firstTick && view->playheadTick < lastTick)
    {
        int x = tickToX(view->playheadTick);
        draw::color(color::kPlayhead);
        draw::rect(x, gy1, x + 1, gy2);
    }

    // ---- cursor outline (never smaller than 6 px so it stays findable) ----
    if (view->cursorPitch <= view->topPitch && view->cursorPitch >= bottomPitch &&
        view->cursorTick >= firstTick && view->cursorTick < lastTick)
    {
        int x1 = tickToX(view->cursorTick);
        int x2 = tickToX(view->cursorTick + view->gridTicks) - 1;
        if (view->showGhost)
            x2 = tickToX(ge > lastTick ? lastTick : ge) - 1;
        if (x2 < x1 + 6)
            x2 = x1 + 6;
        int y1 = pitchToY(view->cursorPitch);
        int y2 = y1 + rh - 1;
        if (y2 < y1 + 6)
            y2 = y1 + 6;
        draw::color(color::kSelect);
        draw::frame(x1, y1, x2, y2, 2);
    }

    // ---- menu / note picker on top ----
    if (view->picker.active)
    {
        const PickerView& pk = view->picker;
        const int x0 = 20, x1 = kScreenW - 20, y0 = 120, y1 = 330;
        draw::color(color::kPanel);
        draw::rect(x0 - 10, y0 - 50, x1 + 10, y1 + 40);
        int keyW = (x1 - x0) / pk.keys;
        for (int k = 0; k < pk.keys; k++)
        {
            int pitch = pk.firstPitch + k;
            if (pitch > 127)
                break;
            bool black = isBlackKey(pitch);
            bool picked = (pk.mask[pitch >> 3] >> (pitch & 7)) & 1;
            int kx = x0 + k * keyW;
            uint32_t col = picked ? color::kInstrBtn : (black ? kKeyBlack : kKeyWhite);
            draw::color(col);
            draw::rect(kx + 1, black ? y0 : y0 + 30, kx + keyW - 2, y1);
        }
        int ck = pk.cursor - pk.firstPitch;
        if (ck >= 0 && ck < pk.keys)
        {
            int kx = x0 + ck * keyW;
            draw::color(color::kRec);
            draw::frame(kx - 1, y0 - 4, kx + keyW, y1 + 4, 3);
        }
        draw::color(color::kText);
        draw::text(x0, y0 - 30, fBold, OPT_CENTERY, "Pick notes for the acid line");
        draw::text(x1, y0 - 30, fBold, OPT_CENTERY | OPT_RIGHTX, mtNotes[pk.cursor < 0 ? 0 : (pk.cursor > 127 ? 127 : pk.cursor)]);
        draw::color(color::kTextDark);
        for (int k = 0; k < pk.keys; k++)
        {
            int pitch = pk.firstPitch + k;
            if (pitch > 127 || pitch % 12 != 0)
                continue;
            draw::text(x0 + k * keyW + 2, y1 - 12, fRegular, OPT_CENTERY, mtNotes[pitch]);
        }
        draw::color(color::kTextDim);
        draw::text(x0, y1 + 22, fRegular, OPT_CENTERY,
                   "Left/Right: move   Up/Down: octave   Middle: pick / unpick   7: Apply   8: Back");
    }
    else if (view->menu.active)
    {
        const PianoMenuView& m = view->menu;
        const int x0 = 140, x1 = kScreenW - 140;
        const int rowH = 30;
        const int top = 96;
        int bodyRows = m.cols == 2 ? 2 : m.rows;
        const int toolH = 34, toolGap = 6;
        const int toolsTop = top + 40 + bodyRows * rowH + 8;
        const int toolRows = m.toolCount > 0 ? (m.toolCount + 4) / 5 : 0;
        int y1 = top + 40 + bodyRows * rowH + (toolRows ? 8 + toolRows * (toolH + toolGap) : 0) + 34;
        draw::color(color::kPanel);
        draw::rect(x0, top, x1, y1);
        draw::color(m.accent);
        draw::rect(x0, top, x1, top + 3);

        if (m.cols == 2)
        {
            // one side or the other: the side not chosen is dimmed and its
            // amount is hidden, because Quantize and Humanize undo each other
            int colW = (x1 - x0 - 30) / 2;
            for (int c2 = 0; c2 < 2; c2++)
            {
                int cx = x0 + 10 + c2 * (colW + 10);
                bool colSel = (c2 == m.colCursor);
                int ty = top + 40;
                if (colSel)
                {
                    draw::color(m.cursor < 0 ? m.accent : scaleColor(m.accent, 45, 100));
                    draw::rect(cx, ty, cx + colW, ty + rowH - 4);
                    if (m.cursor >= 0)
                    {
                        draw::color(m.accent);
                        draw::rect(cx, ty + rowH, cx + colW, ty + 2 * rowH - 4);
                    }
                }
                else
                {
                    draw::color(color::kBg);
                    draw::rect(cx, ty, cx + colW, ty + rowH - 4);
                }
            }
            for (int c2 = 0; c2 < 2; c2++)
            {
                int cx = x0 + 10 + c2 * (colW + 10);
                bool colSel = (c2 == m.colCursor);
                int ty = top + 40;
                draw::color(!colSel ? color::kTextDim : (m.cursor < 0 ? color::kTextDark : color::kText));
                draw::text(cx + 8, ty + (rowH - 4) / 2, fBold, OPT_CENTERY, m.colTitle[c2]);
                if (!colSel)
                    continue;
                int vy = ty + rowH;
                draw::color(m.cursor >= 0 ? color::kTextDark : color::kText);
                draw::text(cx + 8, vy + (rowH - 4) / 2, fRegular, OPT_CENTERY, m.row[c2].label);
                draw::text(cx + colW - 8, vy + (rowH - 4) / 2, fBold, OPT_CENTERY | OPT_RIGHTX, m.row[c2].value);
            }
        }
        else
        {
            for (int r = 0; r < m.rows; r++)
            {
                if (r != m.cursor)
                    continue;
                int ry = top + 40 + r * rowH;
                draw::color(m.accent);
                draw::rect(x0 + 10, ry, x1 - 10, ry + rowH - 4);
            }
            for (int r = 0; r < m.rows; r++)
            {
                int ry = top + 40 + r * rowH + (rowH - 4) / 2;
                bool cur = (r == m.cursor);
                draw::color(cur ? color::kTextDark : (m.row[r].isAction ? m.accent : color::kText));
                draw::text(x0 + 20, ry, m.row[r].isAction || cur ? fBold : fRegular, OPT_CENTERY, m.row[r].label);
                draw::text(x1 - 20, ry, fBold, OPT_CENTERY | OPT_RIGHTX, m.row[r].value);
            }
        }
        if (toolRows)
        {
            // the tool buttons: the one under the cursor filled, a tool that is on outlined
            const int tw = (x1 - x0 - 20 - 4 * toolGap) / 5;
            for (int t = 0; t < m.toolCount; t++)
            {
                const int tx = x0 + 10 + (t % 5) * (tw + toolGap), ty = toolsTop + (t / 5) * (toolH + toolGap);
                const bool cur = t == m.toolCursor;
                draw::color(cur ? m.accent : (m.toolOn[t] ? scaleColor(m.accent, 45, 100) : color::kBg));
                draw::rect(tx, ty, tx + tw - 1, ty + toolH - 1);
            }
            for (int t = 0; t < m.toolCount; t++)
            {
                const int tx = x0 + 10 + (t % 5) * (tw + toolGap), ty = toolsTop + (t / 5) * (toolH + toolGap);
                draw::color(t == m.toolCursor ? color::kTextDark : color::kText);
                draw::text(tx + tw / 2, ty + toolH / 2, fBold, OPT_CENTER, m.tool[t]);
            }
        }
        draw::color(color::kText);
        draw::text(x0 + 12, top + 20, fBold, OPT_CENTERY, m.title);
        draw::color(color::kTextDim);
        draw::text(x0 + 12, y1 - 16, fRegular, OPT_CENTERY, m.hint);
    }

    if (view->shift)
        drawShiftBorder();

    draw::end();
}

} // namespace gibgob
