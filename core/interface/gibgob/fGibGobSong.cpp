// GibGob OS - song mode: the song's clips around your picture (the Gibbon vision layout).
// Every shortcut is listed in gibgobHelp.h (Shift + Menu shows them).

#include "gibgob/gibgobSong.h"

#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "fileManager.h"
#include "gibgob/Automation.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/Offspring.h"
#include "gibgob/Perform.h"
#include "gibgob/PerformControl.h"
#include "gibgob/SongRecorder.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobUi.h"
#include "mtStructs.h"

#include <elapsedMillis.h>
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
static void functRec(uint8_t state);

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

constexpr int kMenuItems = 4;
const char* const kMenuNames[kMenuItems] = { "Edit clip", "Clone to next slot", "Offspring", "Wild offspring" };
const char* const kMenuInfo[kMenuItems] = { "its pattern and repeats", "the same pattern, a new number",
                                            "a slight variation, new number", "a bolder variation, new number" };

// the playlist place playing now (-1: the song isn't playing)
int songPlace()
{
    if (!sequencer.isPlay() || !sequencer.isSongMode())
        return -1;
    return mtProject.song.playlistPos;
}
} // namespace

// song record (Rec held): the press, its timing and the last message (popups keep the text's address)
constexpr uint32_t kRecHoldMs = 700;
__BSS(SRAM_OC) static bool s_recDown;
__BSS(SRAM_OC) static bool s_recHeldDone;
__BSS(SRAM_OC) static elapsedMillis s_recClock;
__BSS(SRAM_OC) static char s_takeMsg[48];
__BSS(SRAM_OC) static int s_takeSig;

// the take's question (save / delete) and the saving have the buttons
static bool takeHasButtons()
{
    const songrec::State st = songrec::state();
    return st == songrec::State::Ask || st == songrec::State::Saving;
}

// what changes the take's look: its state and whole seconds (and the save's progress)
static int takeSignature()
{
    const songrec::State st = songrec::state();
    return (int)st * 100000 + (st == songrec::State::Saving ? songrec::saveProgress() : (int)songrec::seconds());
}

static void takeTime(char* out, int len, float seconds)
{
    const int t = (int)seconds;
    snprintf(out, (size_t)len, "%d:%02d", t / 60, t % 60);
}

// the take on the screen: the mode box (armed / recording), the question, the saving
static void applyTake(VisionView& v)
{
    constexpr uint32_t kRed = 0xE8384A;
    char t[12];
    s_takeSig = takeSignature();
    switch (songrec::state())
    {
        case songrec::State::Off: return;
        case songrec::State::Armed:
            snprintf(v.mode, sizeof(v.mode), "REC ARMED");
            v.modeColor = kRed;
            return;
        case songrec::State::Recording:
        case songrec::State::Tail:
            takeTime(t, sizeof(t), songrec::seconds());
            snprintf(v.mode, sizeof(v.mode), "REC %s", t);
            v.modeColor = kRed;
            return;
        case songrec::State::Ask:
            takeTime(t, sizeof(t), songrec::seconds());
            v.pick = true;
            snprintf(v.pickTitle, sizeof(v.pickTitle), "Song take  %s", t);
            snprintf(v.pickValue, sizeof(v.pickValue), "Save to card?");
            snprintf(v.pickInfo, sizeof(v.pickInfo), "Middle: save   Delete: delete");
            v.pickColor = kRed;
            return;
        case songrec::State::Saving:
            v.pick = true;
            snprintf(v.pickTitle, sizeof(v.pickTitle), "Song take");
            snprintf(v.pickValue, sizeof(v.pickValue), "Saving %d%%", songrec::saveProgress());
            snprintf(v.pickInfo, sizeof(v.pickInfo), "to Export/<project>/Song takes");
            v.pickColor = kRed;
            return;
    }
}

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
    launchMode = (options & kOptLaunch) != 0;
    view->columns = launchMode;
    lastLaunchSig = -1;
    if (launchMode)
    {
        launch = song::launch();
        cursor = 0;
        for (int i = 0; i < song::kLaunchClips; i++)
            if (launch.pattern[i] == mtProject.values.actualPattern)
            {
                cursor = i;
                break;
            }
    }
    clipCount = song::clips(clips, song::kMaxClips);
    cursor = clampInt(cursor, 0, clipCount < song::kMaxClips ? clipCount : song::kMaxClips - 1);
    picking = false;
    menuOpen = false;
    view->pick = false;
    view->help.active = false;
    view->help.title = launchMode ? "Clip launch - shortcuts" : "Song - shortcuts";
    view->help.lines = launchMode ? kHelpLaunch : kHelpSong;
    view->help.count = launchMode ? (int)(sizeof(kHelpLaunch) / sizeof(kHelpLaunch[0]))
                                  : (int)(sizeof(kHelpSong) / sizeof(kHelpSong[0]));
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
    titleBar->setTitle(launchMode ? "GibGob OS - Clip launch" : "GibGob OS - Song");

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
    ip->setButtonObj(interfaceButtonRec, functRec);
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
    // song record: Rec held arms it; the screen follows the take
    if (s_recDown && !s_recHeldDone && s_recClock >= kRecHoldMs)
    {
        s_recHeldDone = true;
        songrec::toggleArm(s_takeMsg, sizeof(s_takeMsg));
        if (s_takeMsg[0])
            mtPopups.show(0, s_takeMsg, 2);
        refresh();
    }
    else if (takeSignature() != s_takeSig)
        refresh();
    if (launchMode)
    {
        updateLaunch();
        return;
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
    if (launchMode)
    {
        refreshLaunch();
        return;
    }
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
    v.pick = picking || menuOpen;
    if (menuOpen && cursor < clipCount)
    {
        snprintf(v.pickTitle, sizeof(v.pickTitle), "Clip %d  Pat %d  %d/%d", cursor + 1, clips[cursor].pattern,
                 menuItem + 1, kMenuItems);
        snprintf(v.pickValue, sizeof(v.pickValue), "%s", kMenuNames[menuItem]);
        snprintf(v.pickInfo, sizeof(v.pickInfo), "%s", kMenuInfo[menuItem]);
        v.pickColor = patternColor(clips[cursor].pattern);
    }
    else if (picking)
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
    applyTake(v);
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

// ---------------------------------------------------------------------------
// the clip menu (Middle on a clip)

namespace
{
uint32_t s_menuSeed = 0x1234567u;

// a pattern buffer, borrowed from the free end of the sample memory
Sequencer::strPattern* borrowPattern()
{
    const uint32_t used = mtProject.used_memory + 64 * 1024;
    if (used + sizeof(Sequencer::strPattern) + 64 >= EDIT_BUFF_OFFSET)
        return nullptr;
    uintptr_t a = reinterpret_cast<uintptr_t>(reinterpret_cast<uint8_t*>(externalRamSampleMemory) + used);
    a = (a + 7u) & ~(uintptr_t)7u;
    return reinterpret_cast<Sequencer::strPattern*>(a);
}
} // namespace

void cGibGobSong::openMenu()
{
    if (cursor >= clipCount)
    {
        openPick(); // an empty place: straight to picking its pattern
        return;
    }
    menuOpen = true;
    menuItem = 0;
    refresh();
}

void cGibGobSong::menuMove(int delta)
{
    menuItem = (menuItem + delta + kMenuItems) % kMenuItems;
    refresh();
}

void cGibGobSong::menuCancel()
{
    menuOpen = false;
    refresh();
}

void cGibGobSong::menuConfirm()
{
    menuOpen = false;
    switch (menuItem)
    {
    case 0: openPick(); return;
    case 1: cloneClip(0); break;
    case 2: cloneClip(2); break;
    case 3: cloneClip(3); break;
    }
    refresh();
}

// the clip's pattern into the first unused pattern number, as a new clip right after it
void cGibGobSong::cloneClip(int offspringAmount)
{
    if (cursor >= clipCount)
        return;
    if (clipCount >= song::kMaxClips)
    {
        mtPopups.show(0, "The song is full (64 clips)", 1);
        return;
    }
    const int src = clips[cursor].pattern;
    const int actual = mtProject.values.actualPattern;
    // the first number after it that no clip uses and has nothing in it
    int target = -1;
    for (int k = 1; k <= PATTERN_INDEX_MAX - PATTERN_INDEX_MIN && target < 0; k++)
    {
        const int p = PATTERN_INDEX_MIN + (src - PATTERN_INDEX_MIN + k) % (PATTERN_INDEX_MAX - PATTERN_INDEX_MIN + 1);
        if (p == actual || p == src || !newFileManager.isPatternEmpty((uint8_t)p))
            continue;
        bool inSong = false;
        for (int c = 0; c < clipCount && !inSong; c++)
            inSong = clips[c].pattern == p;
        if (!inSong)
            target = p;
    }
    if (target < 0)
    {
        mtPopups.show(0, "No empty pattern left", 1);
        return;
    }
    Sequencer::strPattern* buf = borrowPattern();
    if (buf == nullptr)
    {
        mtPopups.show(0, "Sample memory is full: no room to copy", 2);
        return;
    }
    // the new clip first (it must fit the song)
    song::Clip next[song::kMaxClips];
    int n = 0;
    for (int k = 0; k < clipCount; k++)
    {
        next[n++] = clips[k];
        if (k == cursor)
            next[n++] = song::Clip{ (uint8_t)target, clips[k].repeats };
    }
    if (!song::setClips(next, n))
    {
        mtPopups.show(0, "The song is full (254 passes)", 2);
        return;
    }
    // the pattern: the one in memory (with its latest edits), else its file
    if (src == actual)
        memcpy(buf, sequencer.getActualPattern(), sizeof(Sequencer::strPattern));
    else if (!newFileManager.readWorkspacePatternTo((uint8_t)src, buf))
        sequencer.clearPattern(buf);
    if (offspringAmount > 0)
    {
        TrackKind kinds[kTracks];
        for (int t = 0; t < kTracks; t++)
            kinds[t] = trackKind(buf, t);
        s_menuSeed = s_menuSeed * 1664525u + 1013904223u + perform::currentClock().ticks * 2654435761u + (uint32_t)target;
        offspring::make(buf, kinds, s_menuSeed, offspringAmount);
    }
    const bool ok = newFileManager.writeWorkspacePatternFrom((uint8_t)target, buf);
    if (!ok)
    {
        song::setClips(clips, clipCount); // back as it was
        mtPopups.show(0, "Could not write the pattern", 2);
        return;
    }
    automation::copyPattern(src, target);
    memcpy(clips, next, sizeof(s_clips));
    clipCount = n;
    cursor++;
    newFileManager.setProjectStructChanged();
    char text[48];
    snprintf(text, sizeof(text), offspringAmount > 0 ? "Pattern %d: offspring of %d" : "Pattern %d: a clone of %d",
             target, src);
    mtPopups.show(0, text, 1);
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
    if (launchMode)
    {
        // the pattern (not the song)
        if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP || sequencer.isCountingIn())
        {
            releaseAll();
            sequencer.stop();
            setRecArmed(false);
            perform::releaseAll();
        }
        else
            playFromStop();
        refresh();
        return;
    }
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
    if (launchMode)
        launchClip(button);
    else if (!picking)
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
// clip launch

namespace
{
// stopped: the pattern right away (as the main sequencer's pattern change)
void switchPatternNow(int target)
{
    if (target == mtProject.values.actualPattern)
        return;
    stopAll();
    sequencer.sequencialSwitch_Reset();
    newFileManager.saveWorkspacePatternNow(mtProject.values.actualPattern);
    mtProject.values.actualPattern = (uint8_t)target;
    newFileManager.loadWorkspacePatternNow(mtProject.values.actualPattern);
    sequencer.switchRamPatternsNow();
}

// how far through the pattern playing (0 .. kTileUnits - 1; -1: stopped)
int launchProgress()
{
    if (!sequencer.isPlay())
        return -1;
    const int ticks = trackSteps(current(), 0) * kTicksPerStep;
    if (ticks <= 0)
        return -1;
    return clampInt((int)((int64_t)playheadTick(0) * kTileUnits / ticks), 0, kTileUnits - 1);
}
} // namespace

void cGibGobSong::launchClip(int clip)
{
    cursor = clampInt(clip, 0, song::kLaunchClips - 1);
    const int pattern = launch.pattern[cursor];
    if (pattern < PATTERN_INDEX_MIN)
    {
        mtPopups.show(0, "Empty clip: Up/Down picks a pattern", 1);
        refresh();
        return;
    }
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP && !sequencer.isCountingIn())
        sequencer.instantSwitch((uint8_t)pattern, launch.restart); // on the next step
    else
        switchPatternNow(pattern);
    refresh();
}

void cGibGobSong::launchChangePattern(int delta)
{
    int p = launch.pattern[cursor];
    p = p < PATTERN_INDEX_MIN ? (delta > 0 ? PATTERN_INDEX_MIN - 1 : PATTERN_INDEX_MIN + 1) : p;
    launch.pattern[cursor] = (uint8_t)clampInt(p + delta, PATTERN_INDEX_MIN, PATTERN_INDEX_MAX);
    song::setLaunch(launch);
    newFileManager.setProjectStructChanged();
    refresh();
}

void cGibGobSong::launchToggleMode()
{
    launch.restart = !launch.restart;
    song::setLaunch(launch);
    newFileManager.setProjectStructChanged();
    mtPopups.show(0, launch.restart ? "From Start: clips play from the top" : "From Here: the playheads go on", 1);
    refresh();
}

void cGibGobSong::launchClear()
{
    launch.pattern[cursor] = 0;
    song::setLaunch(launch);
    newFileManager.setProjectStructChanged();
    refresh();
}

void cGibGobSong::updateLaunch()
{
    // redraw when something moved: the pattern playing or queued, the progress, Shift, CHIMP OUT
    uint8_t active = 0;
    for (int i = 0; i < 8; i++)
        if (perform::isHeld(i) || perform::engine().cellActive(i))
            active |= (uint8_t)(1u << i);
    const int sig = (launchProgress() + 1) | (mtProject.values.actualPattern << 9) |
                    (sequencer.instantSwitchPending() << 17) | (shiftActive() ? 1 << 25 : 0) |
                    ((int)(active & 0x1F) << 26);
    if (sig != lastLaunchSig || active != lastPerfActive)
        refresh();
}

void cGibGobSong::refreshLaunch()
{
    VisionView& v = *view;
    v.shift = shiftActive();
    lastShift = v.shift;
    v.columns = true;
    v.cursor = cursor;
    v.pick = false;
    const int playingPat = mtProject.values.actualPattern;
    const int pending = sequencer.instantSwitchPending();
    const bool playing = sequencer.isPlay();
    const int progress = launchProgress();
    uint8_t active = 0;
    for (int i = 0; i < 8; i++)
        if (perform::isHeld(i) || perform::engine().cellActive(i))
            active |= (uint8_t)(1u << i);
    lastLaunchSig = (progress + 1) | (playingPat << 9) | (pending << 17) | (v.shift ? 1 << 25 : 0) |
                    ((int)(active & 0x1F) << 26);
    lastPerfActive = active;

    for (int i = 0; i < song::kLaunchClips; i++)
    {
        VisionTile& tile = v.tiles[i];
        const int pat = launch.pattern[i];
        tile.count = 0;
        tile.muted = tile.soloed = false;
        tile.playX = -1;
        tile.flash = false;
        tile.state[0] = 0;
        snprintf(tile.name, sizeof(tile.name), "Clip %d", i + 1);
        if (pat >= PATTERN_INDEX_MIN)
        {
            tile.empty = false;
            tile.color = patternColor(pat);
            snprintf(tile.big, sizeof(tile.big), "%d", pat);
            snprintf(tile.info, sizeof(tile.info), "pattern");
            if (pat == pending && pending != 0)
                snprintf(tile.state, sizeof(tile.state), "NEXT");
            else if (pat == playingPat && pending == 0)
            {
                tile.flash = playing;
                snprintf(tile.state, sizeof(tile.state), "%s", playing ? "PLAYING" : "READY");
                tile.playX = progress;
            }
        }
        else
        {
            tile.empty = true;
            tile.color = 0x3C3C46;
            snprintf(tile.big, sizeof(tile.big), "-");
            snprintf(tile.info, sizeof(tile.info), "empty");
        }
    }

    snprintf(v.patText, sizeof(v.patText), "Clips");
    // (short: the mode and the four boxes share the strip)
    if (pending != 0)
        snprintf(v.title, sizeof(v.title), "Pat %d > %d", playingPat, pending);
    else
        snprintf(v.title, sizeof(v.title), "Pat %d", playingPat);
    snprintf(v.mode, sizeof(v.mode), "%s", playing ? "PLAYING" : "");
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
    snprintf(pb[1].label, sizeof(pb[1].label), "Pat");
    if (launch.pattern[cursor] >= PATTERN_INDEX_MIN)
        snprintf(pb[1].value, sizeof(pb[1].value), "%d", launch.pattern[cursor]);
    else
        snprintf(pb[1].value, sizeof(pb[1].value), "-");
    // the switch mode: from the clip's start (Restart) or from here (Continue)
    snprintf(pb[2].label, sizeof(pb[2].label), "From");
    snprintf(pb[2].value, sizeof(pb[2].value), "%s", launch.restart ? "Start" : "Here");
    snprintf(pb[3].label, sizeof(pb[3].label), "BPM");
    snprintf(pb[3].value, sizeof(pb[3].value), "%d", (int)(mtProject.values.globalTempo + 0.5f));
    v.selectedParam = -1;

    // the button bar: each clip's pattern under its button (Shift: the CHIMP OUT effects)
    for (int i = 0; i < 8; i++)
    {
        const bool on = (active >> i) & 1;
        if (v.shift)
        {
            const perform::Cell cell = perform::getLiveCell(i);
            performBarLabel(cell.fx, cell.p, barText[i], sizeof(s_barText[i]));
            v.bar.fill[i] = cell.fx == perform::kFxOff ? 0x3C3C42 : performFxColor(cell.fx);
            v.bar.highlighted[i] = on;
        }
        else
        {
            if (launch.pattern[i] >= PATTERN_INDEX_MIN)
                snprintf(barText[i], sizeof(s_barText[i]), "Pat %d", launch.pattern[i]);
            else
                barText[i][0] = 0;
            v.bar.fill[i] = v.tiles[i].color;
            v.bar.highlighted[i] = v.tiles[i].flash || v.tiles[i].state[0] == 'N';
        }
        v.bar.text[i] = barText[i];
    }
    v.pick = false;
    applyTake(v);
    display.refreshControl(control);
}

// ---------------------------------------------------------------------------
// button handlers
static void functPlay(uint8_t state)
{
    if (state == buttonPress && !takeHasButtons())
        GS->play();
}

// Rec: held (0.7 s) arms song record (update() times it); a tap says how
static void functRec(uint8_t state)
{
    if (state == buttonPress)
    {
        s_recDown = true;
        s_recHeldDone = false;
        s_recClock = 0;
    }
    else if (state == buttonRelease)
    {
        if (s_recDown && !s_recHeldDone && !takeHasButtons())
            mtPopups.show(0, "Hold Rec: record the song", 2);
        s_recDown = false;
    }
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
    if (takeHasButtons())
        return;
    if (twisting(s, +1) || !pressOrRepeat(s))
        return;
    if (GS->launchMode)
        GS->launchChangePattern(1);
    else if (GS->menuOpen)
        GS->menuMove(-1);
    else if (GS->picking)
        GS->pickChange(1, 0);
    else
        GS->moveCursor(0, -1);
}
static void functDown(uint8_t s)
{
    if (takeHasButtons())
        return;
    if (twisting(s, -1) || !pressOrRepeat(s))
        return;
    if (GS->launchMode)
        GS->launchChangePattern(-1);
    else if (GS->menuOpen)
        GS->menuMove(1);
    else if (GS->picking)
        GS->pickChange(-1, 0);
    else
        GS->moveCursor(0, 1);
}
static void functLeft(uint8_t s)
{
    if (takeHasButtons())
        return;
    if (twisting(s, -2) || !pressOrRepeat(s))
        return;
    if (GS->launchMode)
        GS->selectClip(GS->cursor > 0 ? GS->cursor - 1 : 0);
    else if (GS->menuOpen)
        return;
    else if (GS->picking)
        GS->pickChange(0, -1);
    else
        GS->moveCursor(-1, 0);
}
static void functRight(uint8_t s)
{
    if (takeHasButtons())
        return;
    if (twisting(s, 2) || !pressOrRepeat(s))
        return;
    if (GS->launchMode)
        GS->selectClip(GS->cursor < song::kLaunchClips - 1 ? GS->cursor + 1 : song::kLaunchClips - 1);
    else if (GS->menuOpen)
        return;
    else if (GS->picking)
        GS->pickChange(0, 1);
    else
        GS->moveCursor(1, 0);
}

static void functMiddle(uint8_t state)
{
    if (middleBlocked(state) || state != buttonPress)
        return;
    if (takeHasButtons())
    {
        songrec::save();
        GS->refresh();
        return;
    }
    if (GS->launchMode)
        GS->launchClip(GS->cursor);
    else if (GS->menuOpen)
        GS->menuConfirm();
    else if (GS->picking)
        GS->pickConfirm();
    else
        GS->openMenu();
}

static void functInsert(uint8_t state)
{
    if (takeHasButtons())
        return;
    if (state == buttonPress && GS->launchMode)
        GS->launchToggleMode();
    else if (state == buttonPress && !GS->picking && !GS->menuOpen)
        GS->copyClip();
}

static void functDelete(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (takeHasButtons())
    {
        songrec::discard();
        GS->refresh();
        return;
    }
    if (GS->launchMode)
        GS->launchClear();
    else if (GS->menuOpen)
        GS->menuCancel();
    else if (GS->picking)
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
    if (state == buttonPress && !takeHasButtons())
        GS->topButton(i, true);
    else if (state == buttonRelease)
        GS->topButton(i, false);
}

static void functEncoder(int16_t value)
{
    if (takeHasButtons())
        return;
    if (perform::anyHeld())
    {
        if (perform::twist(perform::twistDir(value)))
            GS->refresh();
        return;
    }
    const bool big = value >= 10 || value <= -10;
    const int dir = value > 0 ? 1 : -1;
    if (GS->launchMode)
        GS->launchChangePattern(dir * (big ? 8 : 1));
    else if (GS->menuOpen)
        GS->menuMove(dir > 0 ? -1 : 1);
    else if (GS->picking)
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

// button 1: back to the main sequencer; Shift held + 1: between the song and clip launch
static void functPattern(uint8_t state)
{
    if (state != buttonPress || takeHasButtons())
        return;
    if (shiftHeld())
    {
        shiftUsed();
        const uint32_t opts = homeOptions(GS->backTrack) | (GS->launchMode ? 0 : cGibGobSong::kOptLaunch);
        GS->releaseAll();
        GS->start(opts); // (the same screen, the other view)
        return;
    }
    GS->goBack();
}

static void functParams(uint8_t state)
{
    if (state == buttonPress)
        openSoundParameters(GS, GS->backTrack);
}
