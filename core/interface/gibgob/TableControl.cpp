#include "gibgob/TableControl.h"

#include "FT812.h"
#include "display.h"

#include <stdio.h>

namespace gibgob
{

namespace
{
constexpr uint32_t kRowBg = 0x151B21;
constexpr uint32_t kRowBgCursor = 0x26313A;
constexpr int kTop = kInfoY + kInfoH + 4;
constexpr int kBottom = kBottomBarY - 6;
constexpr int kHeaderH = 22;
} // namespace

// the track settings: a wavy band in the track's colour with its number and name, then the tiles
static void drawTrackCard(const TrackCardView& c, const TableView& v, int fRegular, int fBold)
{
    draw::color(color::kBg);
    draw::rect(0, kScreenTop, kScreenW - 1, kScreenTop + kScreenH - 1);
    drawInfoStrip(10, v.title, v.mode, v.modeColor, v.params, v.selectedParam, fRegular, fBold);

    // the band
    constexpr int bandTop = kInfoY + kInfoH + 6, bandH = 64;
    const uint32_t band = c.muted ? 0x3C3C46 : c.color;
    {
        constexpr int kPts = 17;
        int16_t xy[2 * kPts];
        for (int i = 0; i < kPts; i++)
        {
            xy[2 * i] = (int16_t)(i * 50);
            xy[2 * i + 1] = (int16_t)(bandTop + bandH - 10 + (i % 2 ? 4 : -4) + (i % 4 == 1 ? 2 : 0));
        }
        draw::color(scaleColor(band, 45, 100));
        draw::rect(0, bandTop, kScreenW - 1, bandTop + bandH - 14);
        draw::fillUnder(xy, kPts, 0, bandTop + bandH - 18, kScreenW - 1, bandTop + bandH);
        draw::color(band);
        draw::lineWidth(40);
        draw::lineStrip(xy, kPts);
        draw::lineWidth(16);
    }
    char num[4];
    snprintf(num, sizeof(num), "%d", c.track + 1);
    draw::color(band);
    draw::roundRect(14, bandTop + 8, 58, bandTop + bandH - 20, 10);
    draw::color(color::kTextDark);
    draw::text(36, bandTop + (bandH - 12) / 2, 30, OPT_CENTER, num);
    draw::color(color::kText);
    draw::text(72, bandTop + (bandH - 12) / 2, 30, OPT_CENTERY, c.name);
    draw::color(band);
    draw::text(kScreenW - 18, bandTop + (bandH - 12) / 2, fBold, OPT_CENTERY | OPT_RIGHTX, c.kind);

    // the tiles: 2 columns, 4 rows
    constexpr int top = bandTop + bandH + 6, bottom = kBottomBarY - 8;
    constexpr int gap = 8, colW = (kScreenW - 20 - gap) / 2;
    constexpr int rowH = (bottom - top - 3 * gap) / 4;
    for (int i = 0; i < TrackCardView::kTiles; i++)
    {
        const TrackCardView::Tile& t = c.tiles[i];
        const int x1 = 10 + (i % 2) * (colW + gap), y1 = top + (i / 2) * (rowH + gap);
        const int x2 = x1 + colW, y2 = y1 + rowH;
        const bool sel = i == c.cursor;
        if (sel)
        {
            draw::color(band);
            draw::roundRect(x1 - 3, y1 - 3, x2 + 3, y2 + 3, 12);
        }
        draw::color(sel ? 0x2E2E3A : color::kPanel);
        draw::roundRect(x1, y1, x2, y2, 10);
        draw::color(sel ? band : color::kTextDim);
        draw::text(x1 + 14, y1 + 14, fRegular, OPT_CENTERY, t.label);
        draw::color(color::kText);
        draw::text(x1 + 14, y1 + rowH / 2 + 6, fBold, OPT_CENTERY, t.value);
        if (t.fill >= 0)
        {
            const int bx1 = x1 + colW / 2, bx2 = x2 - 14, by = y1 + rowH / 2 + 2;
            draw::color(color::kLine);
            draw::roundRect(bx1, by, bx2, by + 8, 4);
            draw::color(band);
            draw::roundRect(bx1, by, bx1 + 8 + (bx2 - bx1 - 8) * t.fill / 100, by + 8, 4);
        }
        if (t.action)
        {
            draw::color(sel ? band : color::kTextDim);
            draw::text(x2 - 14, y1 + 14, fRegular, OPT_CENTERY | OPT_RIGHTX, ">");
        }
    }
    drawBottomBar(v.bar, fBold);
}

// the Sample pool's slots, beside the library: the slot the next sample loads into is lit (filled
// in the accent while the D-pad is in the pool, an outline while it is in the library)
static void drawPoolPane(const PoolPaneView& p, int x1, int top, int rowH, int fRegular, int fBold)
{
    const int x2 = kScreenW - 9;
    draw::color(p.focus ? color::kSelect : color::kTextDim);
    draw::text(x1 + 4, kTop + kHeaderH / 2, p.focus ? fBold : fRegular, OPT_CENTERY, p.header);
    for (int r = 0; r < p.rows; r++)
    {
        const int slot = p.firstSlot + r;
        const int y1 = top + r * rowH, y2 = y1 + rowH - 3, cy = y1 + (rowH - 3) / 2;
        const bool target = slot == p.targetSlot;
        if (target && p.focus)
            draw::color(color::kSelect);
        else
            draw::color(target ? kRowBgCursor : kRowBg);
        draw::rect(x1, y1, x2, y2);
        if (target && !p.focus)
        {
            draw::color(color::kSelect);
            draw::rect(x1, y1, x1 + 3, y2);
        }
        char num[12];
        snprintf(num, sizeof(num), "%02d", slot + 1);
        draw::color(target && p.focus ? color::kTextDark : color::kTextDim);
        draw::text(x1 + 10, cy, fRegular, OPT_CENTERY, num);
        draw::color(target && p.focus ? color::kTextDark : (p.filled[r] ? color::kText : color::kTextDim));
        draw::text(x1 + 44, cy, target ? fBold : fRegular, OPT_CENTERY, p.name[r]);
    }
}

TableControl::TableControl(strControlProperties* properties)
  : cDisplayControl(controlIdGibGobTable, 1)
{
    if (properties)
    {
        posX = properties->x;
        posY = properties->y;
        width = properties->w;
        height = properties->h;
        style = properties->style;
        view = (TableView*)properties->data;
    }
}

void TableControl::update()
{
    if (view == nullptr)
        return;

    const int fRegular = fonts[1].handle;
    const int fBold = fonts[3].handle;

    if (view->canopy != nullptr)
    {
        draw::begin(kDrawBudget);
        if (!drawHelp(view->help, fRegular, fBold))
        {
            draw::setLighten(view->shift);
            drawChordCanopy(*view->canopy, fRegular, fBold);
            if (view->shift)
                drawShiftBorder();
        }
        draw::end();
        return;
    }
    if (view->card != nullptr && !view->keyboard)
    {
        draw::begin(kDrawBudget);
        if (!drawHelp(view->help, fRegular, fBold))
        {
            draw::setLighten(view->shift);
            drawTrackCard(*view->card, *view, fRegular, fBold);
            if (view->shift)
                drawShiftBorder();
        }
        draw::end();
        return;
    }
    if (view->rows <= 0 || view->cols <= 0)
        return;

    const bool hasHeader = view->header[0] != nullptr;
    const int top = kTop + (hasHeader ? kHeaderH : 0);
    int rowH = (kBottom - top) / view->rows;
    if (rowH > 38)
        rowH = 38;

    const int right = (view->pool != nullptr && view->tableRight > 0) ? view->tableRight : kScreenW - 9;
    auto colRight = [&](int c) { return (c + 1 < view->cols ? view->colX[c + 1] : right - 3) - 8; };

    draw::begin(kDrawBudget);

    if (drawHelp(view->help, fRegular, fBold))
    {
        draw::end();
        return;
    }
    draw::setLighten(view->shift);

    draw::color(color::kBg);
    draw::rect(0, kScreenTop, kScreenW - 1, kScreenTop + kScreenH - 1);

    if (view->keyboard)
    {
        // the keyboard draws itself on top; keep this light so both fit
        drawInfoStrip(10, view->title, view->mode, view->modeColor, view->params, view->selectedParam, fRegular, fBold);
        drawBottomBar(view->bar, fBold);
        draw::end();
        return;
    }

    // rows
    for (int r = 0; r < view->rows; r++)
    {
        int y1 = top + r * rowH;
        draw::color(r == view->cursorRow ? kRowBgCursor : kRowBg);
        draw::rect(8, y1, right, y1 + rowH - 3);
    }

    // cursor cell
    uint32_t accent = view->rowColor[view->cursorRow] ? view->rowColor[view->cursorRow] : color::kSelect;
    if (view->cursorRow >= 0 && view->cursorRow < view->rows && view->cursorCol >= 0 &&
        view->cursorCol < view->cols)
    {
        int y1 = top + view->cursorRow * rowH;
        draw::color(accent);
        draw::rect(view->colX[view->cursorCol] - 6, y1 + 1, colRight(view->cursorCol), y1 + rowH - 4);
    }

    drawInfoStrip(10, view->title, view->mode, view->modeColor, view->params, view->selectedParam, fRegular, fBold);

    if (hasHeader)
    {
        draw::color(color::kTextDim);
        for (int c = 0; c < view->cols; c++)
            if (view->header[c])
                draw::text(view->colX[c], kTop + kHeaderH / 2, fRegular, OPT_CENTERY, view->header[c]);
    }

    for (int r = 0; r < view->rows; r++)
    {
        int cy = top + r * rowH + (rowH - 3) / 2;
        for (int c = 0; c < view->cols; c++)
        {
            bool cur = (r == view->cursorRow && c == view->cursorCol);
            if (cur)
                draw::color(color::kTextDark);
            else
                draw::color(c == 0 ? color::kTextDim : color::kText);
            draw::text(view->colX[c], cy, cur ? fBold : fRegular, OPT_CENTERY, view->cell[r][c]);
        }
    }

    if (view->pool != nullptr)
        drawPoolPane(*view->pool, right + 10, top, rowH, fRegular, fBold);

    drawBottomBar(view->bar, fBold);

    if (view->shift)
        drawShiftBorder();

    draw::end();
}

} // namespace gibgob
