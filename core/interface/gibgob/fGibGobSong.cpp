// GibGob OS - song mode: the song's clips around your picture (the Gibbon vision layout).
// Every shortcut is listed in gibgobHelp.h (Shift + Menu shows them).

#include "gibgob/gibgobSong.h"

#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "fileManager.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/Perform.h"
#include "gibgob/PerformControl.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobUi.h"
#include "mtStructs.h"

#include <new>
#include <stdio.h>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif

cGibGobSong gibgobSong;
static cGibGobSong* GS = &gibgobSong;

using namespace gibgob;

static void functPlay(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functMiddle(uint8_t state);
static void functInsert(uint8_t state);
static void functDelete(uint8_t state);
static void functShift(uint8_t state);
static void functTopRow(uint8_t button, uint8_t state);
static void functEncoder(int16_t value);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);
static void functParams(uint8_t state);
static void functPattern(uint8_t state);

namespace
{
// the pictures in the display chip's memory (where the image viewer puts its pictures)
struct PictureSlot
{
    const char* path; // without .jpg
    uint32_t address;
    int maxW, maxH;
};
constexpr int kPictureSlots = 2;
const PictureSlot kSlots[kPictureSlots] = {
    { "GibGob/Vision/1", 350000, kVisionTileW, kVisionTileH },
    { "GibGob/Vision/2", 410000, kVisionTileW, kVisionTileH },
};
constexpr int kTicksPerBeat = 4 * kTicksPerStep;
constexpr int kPerPage = 8;
constexpr int kPages = song::kMaxClips / kPerPage;
constexpr int kTileUnits = kVisionScreenSteps * 4; // a tile's width in mark units

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// a colour per pattern, so the same pattern looks the same wherever it is
uint32_t patternColor(int pattern)
{
    static const uint32_t kColors[8] = { color::kDrum,    color::kMelodic, color::kSlice,   color::kBongo,
                                         color::kStretch, color::kNoteBtn, color::kInstrBtn, color::kFx2Btn };
    return kColors[(pattern - 1) & 7];
}

// the playlist place playing now (-1: the song isn't playing)
int songPlace()
{
    if (!sequencer.isPlay() || !sequencer.isSongMode())
        return -1;
    return mtProject.song.playlistPos;
}
} // namespace

// the pictures stay in the display's memory until another screen loads one
static bool s_picturesKept = false;
static uint32_t s_loadCallsAfterMine = 0;

// the view lives in the external memory (the fast memory is full)
__NOINIT(EXTERNAL_RAM) alignas(8) static uint8_t s_viewMemory[sizeof(VisionView)];
__NOINIT(EXTERNAL_RAM) static song::Clip s_clips[song::kMaxClips];
__NOINIT(EXTERNAL_RAM) static char s_barText[8][16];

// ---------------------------------------------------------------------------
void cGibGobSong::initDisplayControls()
{
    if (view == nullptr)
        view = new (s_viewMemory) VisionView();
    clips = s_clips;
    barText = s_barText;
    strControlProperties prop;
    prop.x = 0;
    prop.y = kScreenTop;
    prop.w = kScreenW;
    prop.h = kScreenH;
    prop.style = controlStyleShow;
    prop.data = view;
    control = display.createControl<VisionControl>(&prop);
}

void cGibGobSong::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    perform::loadSaved();
    if (options & 0x100)
        backTrack = (int)(options & 7);
    clipCount = song::clips(clips, song::kMaxClips);
    cursor = clampInt(cursor, 0, clipCount < song::kMaxClips ? clipCount : song::kMaxClips - 1);
    picking = false;
    view->pick = false;
    view->help.active = false;
    view->help.title = "Song - shortcuts";
    view->help.lines = kHelpSong;
    view->help.count = (int)(sizeof(kHelpSong) / sizeof(kHelpSong[0]));
    view->welcome.active = false;
    for (int i = 0; i < 8; i++)
        perfHeld[i] = false;
    lastPlayX = -2;
    lastFrame = -1;
    lastSongPos = -1;

    // the pictures, loaded one after the other by the display; not again if no other screen has
    // loaded a picture since (they are still there)
    if (!s_picturesKept || display.imgLoadCalls != s_loadCallsAfterMine)
    {
        view->pictureLoaded = false;
        view->pictureHint = "/GibGob/Vision/1.jpg + 2.jpg";
        loadSlot = 0;
        loadBusy = false;
        s_picturesKept = false;
        for (int i = 0; i < kPictureSlots; i++)
            loadedW[i] = loadedH[i] = 0;
    }

    songTimer.show();
    titleBar->show();
    titleBar->setTitle("GibGob OS - Song");

    setDefaultScreenFunct();
    refresh();
    display.synchronizeRefresh();
}

void cGibGobSong::stop()
{
    releaseAll();
    moduleRefresh = 0;
}

void cGibGobSong::setDefaultScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();
    ip->setButtonObj(interfaceButtonPlay, functPlay);
    ip->setButtonObj(interfaceButtonUp, functUp);
    ip->setButtonObj(interfaceButtonDown, functDown);
    ip->setButtonObj(interfaceButtonLeft, functLeft);
    ip->setButtonObj(interfaceButtonRight, functRight);
    ip->setButtonObj(interfaceButtonMiniMiddle, functMiddle);
    ip->setButtonObj(interfaceButtonInsert, functInsert);
    ip->setButtonObj(interfaceButtonDelete, functDelete);
    ip->setButtonObj(interfaceButtonShift, functShift);
    ip->setButtonObj(interfaceButtonMiniMenu, functMenu);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, functTopRow);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonParams, functParams);
    ip->setButtonObj(interfaceButtonPattern, functPattern);
    ip->setPotObj(interfacePot0, functEncoder, false);
}

// ---------------------------------------------------------------------------
void cGibGobSong::update()
{
    perform::uiTick();
    // pictures: frame 1, frame 2, one after the other (the display decodes them into its own memory)
    if (loadSlot < kPictureSlots)
    {
        const PictureSlot& slot = kSlots[loadSlot];
        if (!loadBusy)
        {
            if (display.getImgLoadState() == 0 || display.getImgLoadState() == 3)
            {
                char path[40];
                snprintf(path, sizeof(path), "%s", slot.path);
                if (display.readImgFromSd(path, slot.address, slot.maxW, slot.maxH) == 0)
                    loadBusy = true;
                else
                    pictureDone(false); // missing, too big or not a baseline JPEG
            }
        }
        else if (display.isImgLoaded())
        {
            loadedW[loadSlot] = getProps.Width;
            loadedH[loadSlot] = getProps.Height;
            pictureDone(true);
        }
        else if (display.getImgLoadState() == 0)
        {
            pictureDone(false); // the load failed
        }
    }
    bool changed = false;
    const bool shiftNow = shiftActive();
    if (shiftNow != lastShift)
    {
        lastShift = shiftNow;
        changed = true;
    }
    // redraw when something moved: the clip playing, its progress (1/4 steps), the picture's frame
    const perform::Clock c = perform::currentClock();
    const int place = songPlace();
    const int patTicks = patternSteps(current()) * kTicksPerStep;
    const int playX = place >= 0 && patTicks > 0 ? (int)((c.ticks % (uint32_t)patTicks) / (kTicksPerStep / 4)) : -1;
    const int frame = c.playing ? (int)((c.ticks / kTicksPerBeat) & 1) : 0;
    uint8_t active = 0;
    for (int i = 0; i < 8; i++)
        if (perform::isHeld(i) || perform::engine().cellActive(i))
            active |= (uint8_t)(1u << i);
    if (place != lastSongPos && place >= 0 && !picking)
    {
        // the page follows the song
        int rep = 0;
        const int playing = song::clipAt(clips, clipCount, place, &rep);
        if (playing >= 0 && playing / kPerPage != cursor / kPerPage && lastSongPos >= 0)
            cursor = playing;
    }
    if (changed || playX != lastPlayX || frame != lastFrame || place != lastSongPos || active != lastPerfActive)
        refresh();
}

void cGibGobSong::refresh()
{
    VisionView& v = *view;
    v.shift = shiftActive();
    const int pageNo = cursor / kPerPage;
    v.cursor = cursor % kPerPage;

    const perform::Clock c = perform::currentClock();
    const int place = songPlace();
    lastSongPos = place;
    int playRep = 0;
    const int playing = place >= 0 ? song::clipAt(clips, clipCount, place, &playRep) : -1;
    const int patTicks = patternSteps(current()) * kTicksPerStep;
    const int into = place >= 0 && patTicks > 0 ? (int)(c.ticks % (uint32_t)patTicks) : 0;
    lastPlayX = place >= 0 && patTicks > 0 ? into / (kTicksPerStep / 4) : -1;
    lastFrame = c.playing ? (int)((c.ticks / kTicksPerBeat) & 1) : 0;
    v.frame = lastFrame;

    for (int i = 0; i < kPerPage; i++)
    {
        VisionTile& tile = v.tiles[i];
        const int k = pageNo * kPerPage + i;
        tile.count = 0;
        tile.muted = tile.soloed = false;
        tile.playX = -1;
        tile.flash = false;
        if (k < clipCount)
        {
            const song::Clip& cl = clips[k];
            snprintf(tile.name, sizeof(tile.name), "Clip %d", k + 1);
            snprintf(tile.info, sizeof(tile.info), "Pat %d  x%d", cl.pattern, cl.repeats);
            snprintf(tile.big, sizeof(tile.big), "%d", cl.pattern);
            tile.color = patternColor(cl.pattern);
            tile.empty = false;
            // a block for each time it plays
            const int n = cl.repeats;
            const int w = kTileUnits / n;
            for (int r = 0; r < n && r < VisionTile::kMaxMarks; r++)
            {
                VisionTile::Mark& m = tile.marks[tile.count++];
                m.x0 = (uint16_t)(r * w + (n > 1 ? 2 : 0));
                m.x1 = (uint16_t)((r + 1) * w - (n > 1 ? 2 : 0));
                m.y0 = (uint8_t)(k == playing && r < playRep ? 205 : 215);
                m.y1 = 245;
            }
            if (k == playing)
            {
                tile.flash = true;
                // where in the clip: the passes done plus this one's part
                const int units = patTicks > 0 ? (int)((int64_t)(playRep * patTicks + into) * kTileUnits / ((int64_t)n * patTicks)) : 0;
                tile.playX = clampInt(units, 0, kTileUnits - 1);
            }
        }
        else
        {
            snprintf(tile.name, sizeof(tile.name), "%s", k == clipCount ? "New clip" : "");
            snprintf(tile.info, sizeof(tile.info), "%s", k == clipCount ? "Middle: add" : "");
            snprintf(tile.big, sizeof(tile.big), "%s", k == clipCount ? "+" : "");
            tile.color = 0x3C3C46;
            tile.empty = true;
        }
    }

    // the header: the song, the selected clip
    int passes = 0;
    for (int k = 0; k < clipCount; k++)
        passes += clips[k].repeats;
    snprintf(v.patText, sizeof(v.patText), "Song");
    if (clipCount == 0)
        snprintf(v.title, sizeof(v.title), "No clips yet: Middle picks a pattern");
    else
        snprintf(v.title, sizeof(v.title), "%d clip%s   %d passes   page %d/%d", clipCount, clipCount == 1 ? "" : "s",
                 passes, pageNo + 1, kPages);
    snprintf(v.mode, sizeof(v.mode), "%s", place >= 0 ? "PLAYING" : "");
    v.modeColor = color::kPlayhead;
    ParamBox* pb = v.params;
    for (int i = 0; i < 4; i++)
        pb[i].label[0] = pb[i].value[0] = 0;
    pb[0].color = color::kNoteBtn;
    pb[1].color = color::kInstrBtn;
    pb[2].color = color::kFx1Btn;
    pb[3].color = color::kFx2Btn;
    snprintf(pb[0].label, sizeof(pb[0].label), "Clip");
    snprintf(pb[0].value, sizeof(pb[0].value), "%d", cursor + 1);
    if (cursor < clipCount)
    {
        snprintf(pb[1].label, sizeof(pb[1].label), "Pat");
        snprintf(pb[1].value, sizeof(pb[1].value), "%d", clips[cursor].pattern);
        snprintf(pb[2].label, sizeof(pb[2].label), "Times");
        snprintf(pb[2].value, sizeof(pb[2].value), "x%d", clips[cursor].repeats);
    }
    snprintf(pb[3].label, sizeof(pb[3].label), "BPM");
    snprintf(pb[3].value, sizeof(pb[3].value), "%d", (int)(mtProject.values.globalTempo + 0.5f));
    v.selectedParam = -1;

    // the clip being set
    v.pick = picking;
    if (picking)
    {
        snprintf(v.pickTitle, sizeof(v.pickTitle), "Clip %d", cursor + 1);
        snprintf(v.pickValue, sizeof(v.pickValue), "Pat %d  x%d", pickClip.pattern, pickClip.repeats);
        snprintf(v.pickInfo, sizeof(v.pickInfo), "Up/Down, +/-: pattern   L/R: times");
        v.pickColor = patternColor(pickClip.pattern);
    }

    // the button bar: the clips on this page (Shift: the CHIMP OUT effects)
    uint8_t active = 0;
    for (int i = 0; i < 8; i++)
    {
        const bool on = perform::isHeld(i) || perform::engine().cellActive(i);
        if (on)
            active |= (uint8_t)(1u << i);
        if (v.shift)
        {
            const perform::Cell cell = perform::getLiveCell(i);
            performBarLabel(cell.fx, cell.p, barText[i], sizeof(s_barText[i]));
            v.bar.fill[i] = cell.fx == perform::kFxOff ? 0x3C3C42 : performFxColor(cell.fx);
            v.bar.highlighted[i] = on;
        }
        else
        {
            const int k = pageNo * kPerPage + i;
            if (k < clipCount)
                snprintf(barText[i], sizeof(s_barText[i]), "Pat %d", clips[k].pattern);
            else
                barText[i][0] = 0;
            v.bar.fill[i] = k < clipCount ? v.tiles[i].color : 0x3C3C42;
            v.bar.highlighted[i] = v.tiles[i].flash || k == cursor;
        }
        v.bar.text[i] = barText[i];
    }
    lastPerfActive = active;
    display.refreshControl(control);
}

// one picture slot finished (loaded or not): use it, go on with the next
void cGibGobSong::pictureDone(bool ok)
{
    loadBusy = false;
    if (loadSlot == 0 && ok)
    {
        view->frameAddress[0] = view->frameAddress[1] = kSlots[0].address;
        view->frameW = loadedW[0];
        view->frameH = loadedH[0];
        view->pictureLoaded = true;
    }
    else if (loadSlot == 1 && ok && view->pictureLoaded && loadedW[1] == loadedW[0] && loadedH[1] == loadedH[0])
    {
        view->frameAddress[1] = kSlots[1].address; // frame 2 (same size as frame 1)
    }
    loadSlot++;
    if (loadSlot >= kPictureSlots)
    {
        s_picturesKept = true;
        s_loadCallsAfterMine = display.imgLoadCalls;
    }
    refresh();
}

// ---------------------------------------------------------------------------
// actions

// around the grid (over the picture); off an edge: the clip before / after, on the next page
void cGibGobSong::moveCursor(int dCol, int dRow)
{
    const int pageNo = cursor / kPerPage;
    int cell = visionCellOfTrack(cursor % kPerPage);
    int col = cell % 3 + dCol, row = cell / 3 + dRow;
    if (col == 1 && row == 1)
    {
        col += dCol;
        row += dRow;
    }
    if (dCol != 0 && (col < 0 || col > 2))
    {
        // left of the first column / right of the last: the clip before / after
        selectClip(cursor + dCol);
        return;
    }
    if (row < 0 || row > 2)
        return;
    cell = row * 3 + col;
    selectClip(pageNo * kPerPage + (cell < 4 ? cell : cell - 1));
}

void cGibGobSong::selectClip(int clip)
{
    cursor = clampInt(clip, 0, song::kMaxClips - 1);
    refresh();
}

void cGibGobSong::changePage(int delta)
{
    const int pageNo = clampInt(cursor / kPerPage + delta, 0, kPages - 1);
    cursor = pageNo * kPerPage + cursor % kPerPage;
    refresh();
}

// Middle: set the clip (an empty place: a new clip at the song's end)
void cGibGobSong::openPick()
{
    if (cursor > clipCount)
        cursor = clipCount; // the clips have no gaps: the first empty place
    if (cursor >= song::kMaxClips)
    {
        mtPopups.show(0, "The song is full (64 clips)", 1);
        return;
    }
    if (cursor < clipCount)
        pickClip = clips[cursor];
    else
        pickClip = song::Clip{ (uint8_t)(clipCount > 0 ? clips[clipCount - 1].pattern : mtProject.values.actualPattern),
                               1 };
    picking = true;
    refresh();
}

void cGibGobSong::pickChange(int dPattern, int dRepeats)
{
    pickClip.pattern = (uint8_t)clampInt(pickClip.pattern + dPattern, PATTERN_INDEX_MIN, PATTERN_INDEX_MAX);
    pickClip.repeats = (uint8_t)clampInt(pickClip.repeats + dRepeats, 1, song::kMaxRepeats);
    refresh();
}

void cGibGobSong::pickConfirm()
{
    song::Clip next[song::kMaxClips];
    memcpy(next, clips, sizeof(s_clips));
    int n = clipCount;
    if (cursor < n)
        next[cursor] = pickClip;
    else
        next[n++] = pickClip;
    if (!song::setClips(next, n))
    {
        mtPopups.show(0, "The song is full (254 passes)", 2);
        return;
    }
    memcpy(clips, next, sizeof(s_clips));
    clipCount = n;
    picking = false;
    newFileManager.setProjectStructChanged();
    // on to the next place, ready for the next clip
    if (cursor + 1 < song::kMaxClips)
        cursor++;
    refresh();
}

void cGibGobSong::pickCancel()
{
    picking = false;
    refresh();
}

// Delete: the clip goes, the ones after move up
void cGibGobSong::deleteClip()
{
    if (cursor >= clipCount)
        return;
    song::Clip next[song::kMaxClips];
    int n = 0;
    for (int k = 0; k < clipCount; k++)
        if (k != cursor)
            next[n++] = clips[k];
    song::setClips(next, n); // (fewer passes always fit)
    memcpy(clips, next, sizeof(s_clips));
    clipCount = n;
    newFileManager.setProjectStructChanged();
    refresh();
}

// Insert: a copy of the clip right after it
void cGibGobSong::copyClip()
{
    if (cursor >= clipCount)
        return;
    if (clipCount >= song::kMaxClips)
    {
        mtPopups.show(0, "The song is full (64 clips)", 1);
        return;
    }
    song::Clip next[song::kMaxClips];
    int n = 0;
    for (int k = 0; k < clipCount; k++)
    {
        next[n++] = clips[k];
        if (k == cursor)
            next[n++] = clips[k];
    }
    if (!song::setClips(next, n))
    {
        mtPopups.show(0, "The song is full (254 passes)", 2);
        return;
    }
    memcpy(clips, next, sizeof(s_clips));
    clipCount = n;
    cursor++;
    newFileManager.setProjectStructChanged();
    refresh();
}

// Play: the song from the selected clip (playing: stop)
void cGibGobSong::play()
{
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP || sequencer.isCountingIn())
    {
        releaseAll();
        sequencer.stop();
        setRecArmed(false);
        perform::releaseAll();
        refresh();
        return;
    }
    if (clipCount == 0)
    {
        mtPopups.show(0, "No clips yet: Middle picks a pattern", 1);
        return;
    }
    const int from = cursor < clipCount ? cursor : 0;
    sequencer.playSongFromPosition((uint8_t)song::clipStart(clips, clipCount, from));
    refresh();
}

void cGibGobSong::goBack()
{
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobHome, homeOptions(backTrack));
}

void cGibGobSong::topButton(int button, bool pressed)
{
    // Shift + top row: CHIMP OUT, held as long as the button is
    if (pressed && shiftActive())
    {
        perfHeld[button] = true;
        perform::press(button);
        refresh();
        return;
    }
    if (!pressed)
    {
        if (perfHeld[button])
        {
            perfHeld[button] = false;
            perform::release(button);
            refresh();
        }
        return;
    }
    if (!picking)
        selectClip((cursor / kPerPage) * kPerPage + button); // the page's clips
}

void cGibGobSong::releaseAll()
{
    for (int i = 0; i < 8; i++)
        if (perfHeld[i])
        {
            perfHeld[i] = false;
            perform::release(i);
        }
}

// ---------------------------------------------------------------------------
// button handlers
static void functPlay(uint8_t state)
{
    if (state == buttonPress)
        GS->play();
}

static bool twisting(uint8_t state, int twist)
{
    if (!perform::anyHeld())
        return false;
    if (state == buttonPress && perform::twist(twist))
        GS->refresh();
    return true;
}
static bool pressOrRepeat(uint8_t s)
{
    return s == buttonPress || s == buttonHold;
}
static void functUp(uint8_t s)
{
    if (twisting(s, +1) || !pressOrRepeat(s))
        return;
    if (GS->picking)
        GS->pickChange(1, 0);
    else
        GS->moveCursor(0, -1);
}
static void functDown(uint8_t s)
{
    if (twisting(s, -1) || !pressOrRepeat(s))
        return;
    if (GS->picking)
        GS->pickChange(-1, 0);
    else
        GS->moveCursor(0, 1);
}
static void functLeft(uint8_t s)
{
    if (twisting(s, -2) || !pressOrRepeat(s))
        return;
    if (GS->picking)
        GS->pickChange(0, -1);
    else
        GS->moveCursor(-1, 0);
}
static void functRight(uint8_t s)
{
    if (twisting(s, 2) || !pressOrRepeat(s))
        return;
    if (GS->picking)
        GS->pickChange(0, 1);
    else
        GS->moveCursor(1, 0);
}

static void functMiddle(uint8_t state)
{
    if (middleBlocked(state) || state != buttonPress)
        return;
    if (GS->picking)
        GS->pickConfirm();
    else
        GS->openPick();
}

static void functInsert(uint8_t state)
{
    if (state == buttonPress && !GS->picking)
        GS->copyClip();
}

static void functDelete(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (GS->picking)
        GS->pickCancel();
    else
        GS->deleteClip();
}

static void functShift(uint8_t state)
{
    if (shiftButton(state))
        GS->refresh();
}

static void functTopRow(uint8_t button, uint8_t state)
{
    const int i = button - interfaceButton0;
    if (i < 0 || i > 7)
        return;
    if (state == buttonPress)
        GS->topButton(i, true);
    else if (state == buttonRelease)
        GS->topButton(i, false);
}

static void functEncoder(int16_t value)
{
    if (perform::anyHeld())
    {
        if (perform::twist(perform::twistDir(value)))
            GS->refresh();
        return;
    }
    const bool big = value >= 10 || value <= -10;
    const int dir = value > 0 ? 1 : -1;
    if (GS->picking)
        GS->pickChange(dir * (big ? 8 : 1), 0); // the pattern (big: 8 at a time)
    else
        GS->changePage(dir); // the page
}

static void functSwitchModule(uint8_t button)
{
    GS->eventFunct(eventSwitchModule, GS, &button, 0);
}

static void functMenu(uint8_t state)
{
    if (state == buttonPress && !mtMenuPopup.isPopupVisible() && (shiftActive() || GS->view->help.active))
    {
        toggleHelp(GS->view->help, GS->ip);
        GS->refresh();
        return;
    }
    if (GS->view->help.active)
        return;
    if (state == buttonPress)
        mtMenuPopup.showModulePopup(GS);
    else if (state == buttonRelease)
        mtMenuPopup.hideModulePopup(GS);
}

// button 1: back to the main sequencer
static void functPattern(uint8_t state)
{
    if (state == buttonPress)
        GS->goBack();
}

static void functParams(uint8_t state)
{
    if (state == buttonPress)
        openSoundParameters(GS, GS->backTrack);
}
