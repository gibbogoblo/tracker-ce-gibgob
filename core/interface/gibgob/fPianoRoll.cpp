// GibGob OS - piano roll editor (melodic tracks)
// Every shortcut is listed in gibgobHelp.h (Shift + Menu shows them).

#include "gibgob/pianoRoll.h"

#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "fileManager.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/AutomationDevice.h"
#include "gibgob/Impro.h"
#include "gibgob/Whistle.h"
#include "gibgob/WhistleRec.h"
#include "gibgob/gibgobChords.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobPages.h"
#include "gibgob/gibgobUi.h"
#include "mtStructs.h"

#include "cr_section_macros.h"

#include <stdio.h>
#include <string.h>

cPianoRoll pianoRoll;
static cPianoRoll* PR = &pianoRoll;
static elapsedMillis s_clock;

// a whistle take: the track's notes before it (for Delete) and the notes it
// made; in the external RAM (the fast RAM is full)
__NOINIT(EXTERNAL_RAM) static gibgob::Note s_whistleBackup[gibgob::kMaxNotes];
__NOINIT(EXTERNAL_RAM) static gibgob::Note s_whistleNotes[gibgob::kMaxNotes];

// a slice track's FX lane: the setting each effect gets when Shift + top plays,
// records or places it (the last one set by hand; 0 = the effect's own default)
static uint8_t s_sliceFxSetting[kSampleTracks][gibgob::kSliceFxCount] = {};
static uint8_t sliceFxSetting(int track, int fx)
{
    const uint8_t v = s_sliceFxSetting[track & 7][fx];
    return v ? v : gibgob::sliceFxDefault(fx);
}

// the whistle take's choices (Grid, Scale) and the key names
static const int kWhistleGrid[6] = { 0, 12, 24, 48, 96, 192 };
static const char* const kWhistleGridNames[6] = { "Free", "1/64", "1/32", "1/16", "1/8", "1/4" };
static const char* const kWhistleSnapNames[gibgob::whistle::kSnapCount] = { "Chrom", "Major", "Minor" };
static const char* const kKeyNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

using namespace gibgob;

static void functPlay(uint8_t state);
static void functRec(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functMiddle(uint8_t state);
static void functDelete(uint8_t state);
static void functInsert(uint8_t state);
static void functShift(uint8_t state);
static void functEncoder(int16_t value);
static void functTopRow(uint8_t button, uint8_t state);
static void functParamButton(uint8_t button, uint8_t state);
static void functPattern(uint8_t state);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);
static void functParams(uint8_t state);
static void functCopy(uint8_t state);

static bool s_otherTracks = false; // ghost notes (Edit menu)
// the top row without Shift: the 8 Canopy chords (default) or the track's 8 notes
static bool s_noteMode = false;
// Shift + top: the tools
enum TopTool
{
    kTopNotesChords = 0,
    kTopSelectAll,
    kTopOctDown,
    kTopOctUp,
    kTopPLock,
    kTopLegato,
    kTopDouble,
    kTopGhosts,
};
static const char* const kTopToolNames[8] = { "", "Sel all", "Oct -", "Oct +", "P-lock", "Legato", "Double", "Ghosts" };
static int s_toolCol = 0;          // Edit menu: the tool column under the cursor

// the Edit menu's tool buttons (Shift + Note), 2 rows of 5; values are utility() codes
enum Tool : int8_t
{
    kToolOctDown = 0,
    kToolOctUp,
    kToolGhosts,
    kToolSemiUp,
    kToolSelectAll,
    kToolReverse,
    kToolDouble,
    kToolLegato,
    kToolSemiDown,
    kToolNone = -1,
};
static const int8_t kToolGrid[2][5] = { { kToolOctDown, kToolOctUp, kToolSemiDown, kToolSemiUp, kToolGhosts },
                                        { kToolSelectAll, kToolReverse, kToolDouble, kToolLegato, kToolNone } };
static const char* const kToolNames[9] = { "Oct -",   "Oct +",   "Ghosts", "Semi +", "Sel all",
                                           "Reverse", "Double",  "Legato", "Semi -" };
static const uint32_t kButtonNoteColor = 0x53B886;

static void markChanged()
{
    newFileManager.setActualPatternStructChanged();
}

enum EditKind
{
    kEditPlace = 20,
    kEditMove,
    kEditDelete,
    kEditParam,
    kEditLength,
    kEditRecord,
    kEditTool,
    kEditClear,
    kEditSlide,
    kEditWhistle,
};

static int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// ---------------------------------------------------------------------------
void cPianoRoll::initDisplayControls()
{
    strControlProperties prop;
    prop.x = 0;
    prop.y = kScreenTop;
    prop.w = kScreenW;
    prop.h = kScreenH;
    prop.style = controlStyleShow;
    prop.data = &view;
    grid = display.createControl<PianoRollControl>(&prop);
}

void cPianoRoll::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    track = (int)(options % kTracks);
    view.help.active = false;
    view.help.title = "Piano roll - shortcuts";
    view.help.lines = kHelpPianoRoll;
    view.help.count = (int)(sizeof(kHelpPianoRoll) / sizeof(kHelpPianoRoll[0]));

    for (int i = 0; i < 8; i++)
    {
        held[i] = false;
        heldRecording[i] = false;
        heldCount[i] = 0;
        heldFeel[i] = false;
    }
    clearSelection();
    mode = Mode::Idle;
    menu = Menu::None;
    paramHeld = false;
    autoMode = false;
    menuDown = false;
    view.autoView = nullptr;
    view.menu.active = false;
    view.picker.active = false;
    view.boxActive = false;
    auditionOffAt = 0;
    lastPlayheadDrawn = -2;

    if (padsMode())
    {
        // sliced sample: start on the slices
        chordSlot = -1;
        int n = sliceCount(current(), track);
        if (view.cursorPitch < kFirstSliceNote || view.cursorPitch > kFirstSliceNote + n - 1)
            view.cursorPitch = kFirstSliceNote;
        view.topPitch = kFirstSliceNote + n - 1;
    }

    songTimer.hide();
    snprintf(titleText, sizeof(titleText), padsMode() ? "Track %d  -  Slices" : "Track %d  -  Piano Roll",
             track + 1);
    titleBar->show();
    titleBar->setTitle(titleText);

    whistle = Whistle::None;
    setDefaultScreenFunct();
    refreshView();
    display.synchronizeRefresh();
    if (options & kOptionWhistle)
        startWhistle(); // Rec held on this track in the main sequencer
}

void cPianoRoll::stop()
{
    if (whistle == Whistle::Taking)
        whistlerec::cancel();
    whistle = Whistle::None; // a preview is kept
    if (menu != Menu::None)
        closeMenu(false);
    releaseAllButtons();
    auditionOff(track);
    clearSelection();
    mode = Mode::Idle;
    moduleRefresh = 0;
}

void cPianoRoll::setDefaultScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();

    ip->setButtonObj(interfaceButtonPlay, functPlay);
    ip->setButtonObj(interfaceButtonRec, functRec);
    ip->setButtonObj(interfaceButtonUp, functUp);
    ip->setButtonObj(interfaceButtonDown, functDown);
    ip->setButtonObj(interfaceButtonLeft, functLeft);
    ip->setButtonObj(interfaceButtonRight, functRight);
    ip->setButtonObj(interfaceButtonMiniMiddle, functMiddle);
    ip->setButtonObj(interfaceButtonDelete, functDelete);
    ip->setButtonObj(interfaceButtonInsert, functInsert);
    ip->setButtonObj(interfaceButtonShift, functShift);
    ip->setButtonObj(interfaceButtonMiniMenu, functMenu);

    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, functTopRow);

    ip->setButtonObj(interfaceButtonNote, functParamButton);
    ip->setButtonObj(interfaceButtonInstr, functParamButton);
    ip->setButtonObj(interfaceButtonFx1, functParamButton);
    ip->setButtonObj(interfaceButtonFx2, functParamButton);

    ip->setButtonObj(interfaceButtonPattern, functPattern);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonParams, functParams);
    ip->setButtonObj(interfaceButtonCopy, functCopy);

    ip->setPotObj(interfacePot0, functEncoder, false);
}

// ---------------------------------------------------------------------------
bool cPianoRoll::padsMode()
{
    // slice track (beat-slice sample): one row per slice
    return isSliceTrack(current(), track);
}

bool cPianoRoll::singMode()
{
    return !padsMode() && g_singsSyllables != nullptr && g_singsSyllables(getSound(current(), track));
}

// the palette chords' names, for a chord synth's notes that carry them (kept out of the fast memory)
__NOINIT(EXTERNAL_RAM) static char s_chordLabels[kChordLockSlots][8];

bool cPianoRoll::lockMode()
{
    return !padsMode() && g_chordSynth != nullptr && g_chordSynth(getSound(current(), track)) == kChordSynthLocks;
}

int cPianoRoll::chordNoteCount()
{
    if (chordSlot < 0)
        return 1;
    const PaletteChord c = getPaletteChord(current(), chordSlot);
    return gibgob::chordNoteCount(c.type, c.voicing);
}

void cPianoRoll::refreshView()
{
    const Sequencer::strPattern* p = current();
    view.pattern = p;
    view.track = track;
    view.shift = shiftActive();
    view.patternTicks = trackSteps(p, track) * kTicksPerStep;
    // 0.61: the notes' grid is a half step (1/32), two squares per step; the automation lane keeps
    // whole steps (its points sit on steps)
    const int perStep = autoMode ? 1 : 2;
    view.gridTicks = kTicksPerStep / perStep;
    view.stepsVisible = clampInt(16 + zoom, 4, 64) * perStep;
    view.rowsVisible = clampInt(12 + zoom, 4, 36);

    // cursor inside the pattern, on the grid
    view.cursorTick = clampInt(view.cursorTick, 0, view.patternTicks - view.gridTicks);
    view.cursorTick -= view.cursorTick % view.gridTicks;
    view.cursorPitch = clampInt(view.cursorPitch, 0, 127);
    const int slices = sliceCount(p, track);
    view.sliceCount = slices;
    view.otherTracks = s_otherTracks && slices == 0;
    if (slices > 0)
        view.cursorPitch = clampInt(view.cursorPitch, kSliceFxFirstNote, kFirstSliceNote + slices - 1); // slices + FX lane

    // scroll horizontally just enough to keep the cursor visible
    int vis = view.stepsVisible * view.gridTicks;
    if (view.cursorTick < view.firstTick)
        view.firstTick = view.cursorTick;
    if (view.cursorTick + view.gridTicks > view.firstTick + vis)
        view.firstTick = view.cursorTick + view.gridTicks - vis;
    if (view.firstTick + vis > view.patternTicks)
        view.firstTick = view.patternTicks - vis;
    if (view.firstTick < 0)
        view.firstTick = 0;
    view.firstTick -= view.firstTick % view.gridTicks;

    // scroll vertically
    if (view.cursorPitch > view.topPitch)
        view.topPitch = view.cursorPitch;
    if (view.cursorPitch < view.topPitch - view.rowsVisible + 1)
        view.topPitch = view.cursorPitch + view.rowsVisible - 1;
    view.topPitch = clampInt(view.topPitch, view.rowsVisible - 1, 127);
    if (slices > 0)
    {
        // never scroll past the last slice (rows below the first are empty)
        int top = kFirstSliceNote + slices - 1;
        if (view.topPitch > top)
            view.topPitch = top;
        if (view.topPitch < view.cursorPitch)
            view.topPitch = view.cursorPitch;
        for (int b = 0; b < 8; b++)
            view.sliceButton[b] = (int8_t)sliceForButton(p, track, b);
    }

    // ghost: a single note, or the palette chord's shape on the cursor note
    bool pads = padsMode();
    const bool sing = singMode();
    if (pads || sing)
        chordSlot = -1;
    syllable = ((syllable % kSyllables) + kSyllables) % kSyllables;
    view.syllables = sing ? kSyllableNames : nullptr;
    view.ghostSyllable = syllable;
    if (sing)
        g_liveSyllable = syllable;
    view.showGhost = (mode == Mode::Idle);
    view.ghostLength = lengthTicks;
    view.ghostNudge = nudge;
    PaletteChord ghostChord{};
    const bool locks = lockMode();
    view.ghostChordSlot = 0;
    view.chordLabels = nullptr;
    if (locks)
    {
        // a chord synth: each note that carries a chord shows its name
        for (int i = 0; i < kChordLockSlots; i++)
            paletteChordLabel(getPaletteChord(p, i), s_chordLabels[i], sizeof(s_chordLabels[i]));
        view.chordLabels = s_chordLabels;
    }
    if (chordSlot >= 0 && locks)
    {
        // one note, its chord locked on it (the chord's lowest note on the cursor)
        ghostChord = getPaletteChord(p, chordSlot);
        view.ghostPitches[0] = (uint8_t)view.cursorPitch;
        view.ghostCount = 1;
        view.ghostChordSlot = chordSlot + 1;
    }
    else if (chordSlot >= 0)
    {
        ghostChord = getPaletteChord(p, chordSlot);
        view.ghostCount = buildChordNotes(ghostChord.type, view.cursorPitch, inversion, ghostChord.voicing,
                                          view.ghostPitches, kMaxChordNotes);
        if (view.ghostCount == 0)
        {
            view.ghostPitches[0] = (uint8_t)view.cursorPitch;
            view.ghostCount = 1;
        }
    }
    else
    {
        view.ghostPitches[0] = (uint8_t)view.cursorPitch;
        view.ghostCount = 1;
    }
    view.playheadTick = playheadTick(track);

    // box
    if (mode == Mode::BoxDrag)
    {
        view.boxActive = true;
        view.boxTick2 = view.cursorTick;
        view.boxPitch2 = view.cursorPitch;
    }
    else
    {
        view.boxActive = false;
    }

    // values shown: selection / note under cursor / defaults for new notes
    int idx = -1;
    int count = noteCount(p, track);
    int sel = 0;
    for (int i = 0; i < count; i++)
    {
        if (getNote(p, track, i).flags & kNoteFlagSelected)
        {
            if (idx < 0)
                idx = i;
            sel++;
        }
    }
    if (idx < 0)
        idx = findEditNote(view.cursorTick, view.cursorPitch);

    int pitch = view.cursorPitch, vel = velocity, nud = nudge, len = lengthTicks, chn = chance;
    int syl = syllable;
    if (idx >= 0)
    {
        Note n = getNote(p, track, idx);
        syl = noteSyllable(n);
        pitch = n.pitch;
        vel = n.velocity;
        chn = n.chance();
        len = n.length;
        nud = n.start - ((n.start + view.gridTicks / 2) / view.gridTicks) * view.gridTicks;
    }

    // the cursor's step: "5", or "5+" on its second half (the grid is half steps)
    char stepText[8];
    snprintf(stepText, sizeof(stepText), "%d%s", view.cursorTick / kTicksPerStep + 1,
             (view.cursorTick % kTicksPerStep) ? "+" : "");
    const bool fxRow = pads && isSliceFxPitch(pitch);
    char fxSet[16] = { 0 };
    if (fxRow)
    {
        // an FX lane row: the effect and its setting (the note's velocity)
        const int f = sliceFxOfPitch(pitch);
        sliceFxSettingText(f, idx >= 0 ? vel : sliceFxSetting(track, f), fxSet, sizeof(fxSet));
        snprintf(view.title, sizeof(view.title), "%s %s  Step %s  Len %d.%02d", kSliceFxNames[f], fxSet,
                 stepText, len / kTicksPerStep, (len % kTicksPerStep) * 100 / kTicksPerStep);
    }
    else if (pads)
        snprintf(view.title, sizeof(view.title), "Slice %d  Step %s  Len %d.%02d", pitch - kFirstSliceNote + 1,
                 stepText, len / kTicksPerStep,
                 (len % kTicksPerStep) * 100 / kTicksPerStep);
    else
    {
        char ghostLabel[20] = "";
        if (chordSlot >= 0)
            paletteChordLabel(ghostChord, ghostLabel, sizeof(ghostLabel));
        snprintf(view.title, sizeof(view.title), "%s %s  Step %s  Len %d.%02d", mtNotes[pitch],
                 sing ? kSyllableNames[syl] : (chordSlot >= 0 ? ghostLabel : "Note"),
                 stepText,
                 len / kTicksPerStep, (len % kTicksPerStep) * 100 / kTicksPerStep);
    }

    // a top button held: its note, its row lit (Up/Down / +/- retune it)
    view.highlightPitch = -1;
    for (int b = 0; b < 8; b++)
        if (held[b] && heldIsNote[b])
        {
            const int note = buttonNote(p, track, b);
            view.highlightPitch = note;
            view.highlightColor = kButtonNoteColor;
            snprintf(view.title, sizeof(view.title), "Top %d: %s   Up/Down, +/-: change it", b + 1, mtNotes[note]);
            break;
        }

    view.modeColor = color::kBox;
    if (g_recArmed)
    {
        snprintf(view.mode, sizeof(view.mode), "%s", recModeText());
        view.modeColor = color::kRec;
    }
    else if (mode == Mode::BoxDrag)
        snprintf(view.mode, sizeof(view.mode), "BOX");
    else if (mode == Mode::Move)
        snprintf(view.mode, sizeof(view.mode), "MOVE %d", sel);
    else if (autoAudition)
        snprintf(view.mode, sizeof(view.mode), "AUD");
    else
        view.mode[0] = 0;

    snprintf(view.params[0].label, sizeof(view.params[0].label), "Prob");
    snprintf(view.params[0].value, sizeof(view.params[0].value), "%d%%", chn);
    view.params[0].color = color::kNoteBtn;
    snprintf(view.params[1].label, sizeof(view.params[1].label), "%s", fxRow ? "Set" : "Vel");
    if (fxRow)
        snprintf(view.params[1].value, sizeof(view.params[1].value), "%s", fxSet); // the FX note's setting
    else
        snprintf(view.params[1].value, sizeof(view.params[1].value), "%d", vel);
    view.params[1].color = color::kInstrBtn;
    snprintf(view.params[2].label, sizeof(view.params[2].label), "Nudge");
    snprintf(view.params[2].value, sizeof(view.params[2].value), "%+d", nud);
    view.params[2].color = color::kFx1Btn;
    if (sing)
    {
        // FX2 picks the syllable (of the note under the cursor, or of the next one)
        snprintf(view.params[3].label, sizeof(view.params[3].label), "Syl");
        snprintf(view.params[3].value, sizeof(view.params[3].value), "%s", kSyllableNames[syl]);
    }
    else
    {
        snprintf(view.params[3].label, sizeof(view.params[3].label), "Inv");
        snprintf(view.params[3].value, sizeof(view.params[3].value), "%d", inversion);
    }
    view.params[3].color = color::kFx2Btn;
    view.selectedParam = paramHeld ? param : -1; // lit while its button is held

    if (whistle == Whistle::Taking)
    {
        // the take: what it hears now
        const whistlerec::Phase ph = whistlerec::phase();
        snprintf(view.mode, sizeof(view.mode), "WHISTLE");
        view.modeColor = color::kRec;
        if (ph == whistlerec::Phase::Taking)
        {
            const float heard = whistlerec::pitchNow();
            if (heard > 0.0f)
            {
                const int n = (int)(heard + 0.5f);
                snprintf(view.title, sizeof(view.title), "Whistle!   %s%d", kKeyNames[n % 12], n / 12 - 1);
            }
            else
                snprintf(view.title, sizeof(view.title), "Whistle!   ...");
        }
        else
            snprintf(view.title, sizeof(view.title), "Count-in: whistle when the track starts");
        const int level = clampInt((int)(whistlerec::levelNow() * 400.0f), 0, 100);
        snprintf(view.params[0].label, sizeof(view.params[0].label), "Level");
        snprintf(view.params[0].value, sizeof(view.params[0].value), "%d%%", level);
        for (int i = 1; i < 4; i++)
            view.params[i].label[0] = view.params[i].value[0] = 0;
        snprintf(view.params[3].label, sizeof(view.params[3].label), "Play");
        snprintf(view.params[3].value, sizeof(view.params[3].value), "stop");
        view.selectedParam = -1;
    }
    else if (whistle == Whistle::Preview)
    {
        snprintf(view.mode, sizeof(view.mode), "TAKE");
        view.modeColor = color::kRec;
        snprintf(view.title, sizeof(view.title), "Middle: keep  Delete: undo  Ins: slides %s",
                 wSlides ? "on" : "off");
        snprintf(view.params[0].label, sizeof(view.params[0].label), "Oct");
        snprintf(view.params[0].value, sizeof(view.params[0].value), "%+d", wOctaves);
        snprintf(view.params[1].label, sizeof(view.params[1].label), "Key");
        snprintf(view.params[1].value, sizeof(view.params[1].value), "%s", kKeyNames[wKey]);
        snprintf(view.params[2].label, sizeof(view.params[2].label), "Scale");
        snprintf(view.params[2].value, sizeof(view.params[2].value), "%s", kWhistleSnapNames[wSnap]);
        snprintf(view.params[3].label, sizeof(view.params[3].label), "Grid");
        snprintf(view.params[3].value, sizeof(view.params[3].value), "%s", kWhistleGridNames[clampInt(wGrid, 0, 5)]);
    }

    if (view.shift)
    {
        // what the coloured buttons do with Shift
        static const char* const kShiftNames[4] = { "Edit", "Bass", "Arp", padsMode() ? "" : "Impro" };
        for (int i = 0; i < 4; i++)
        {
            snprintf(view.params[i].label, sizeof(view.params[i].label), "%s", kShiftNames[i]);
            view.params[i].value[0] = 0;
        }
        view.selectedParam = -1;
    }

    // bottom bar: the track's 8 notes (Shift: the chord palette); sliced
    // sample = slices; singing synth = syllables
    for (int i = 0; i < 8; i++)
    {
        if (view.shift && !pads)
        {
            // Shift: the tools
            snprintf(barText[i], sizeof(barText[i]), "%s",
                     i == kTopNotesChords ? (s_noteMode ? "Notes" : "Chords") : kTopToolNames[i]);
            view.bar.fill[i] = i == kTopPLock ? color::kFx1Btn : color::kMelodic;
            view.bar.highlighted[i] = (i == kTopNotesChords && s_noteMode) || (i == kTopGhosts && s_otherTracks);
        }
        else if (!pads && !s_noteMode)
        {
            // the 8 Canopy chords
            paletteChordName(getPaletteChord(p, i), barText[i], sizeof(barText[i]));
            view.bar.fill[i] = color::kMelodic;
            view.bar.highlighted[i] = held[i] || (chordSlot == i);
        }
        else if (view.shift)
        {
            // a slice track: Shift + top = the FX lane's effects
            snprintf(barText[i], sizeof(barText[i]), "%s", kSliceFxNames[i]);
            view.bar.fill[i] = color::kFx1Btn;
            view.bar.highlighted[i] = held[i] || view.cursorPitch == pitchOfSliceFx(i);
        }
        else if (sing)
        {
            // a singing synth: the top row = the 8 syllables
            snprintf(barText[i], sizeof(barText[i]), "%s", kSyllableNames[i]);
            view.bar.fill[i] = color::kMelodic;
            view.bar.highlighted[i] = (syllable == i);
        }
        else if (pads)
        {
            int s = sliceForButton(p, track, i);
            snprintf(barText[i], sizeof(barText[i]), "Slice %d", s + 1);
            view.bar.fill[i] = color::kSlice;
            view.bar.highlighted[i] = (view.cursorPitch == kFirstSliceNote + s);
        }
        else
        {
            const int note = buttonNote(p, track, i);
            snprintf(barText[i], sizeof(barText[i]), "%s", mtNotes[note]);
            view.bar.fill[i] = color::kMelodic;
            view.bar.highlighted[i] = held[i] || (chordSlot < 0 && view.cursorPitch == note);
        }
        view.bar.text[i] = barText[i];
    }

    if (autoMode)
    {
        autoRefresh(); // the automation view (fPianoRollAuto.cpp) takes the strip and the top row
        display.refreshControl(grid);
        return;
    }
    view.autoView = nullptr;

    if (menu != Menu::None)
        refreshMenu();
    else
    {
        view.menu.active = false;
        view.picker.active = false;
    }

    display.refreshControl(grid);
}

// ---------------------------------------------------------------------------
// whistle take: Rec held 1 s (here, or on a melodic track in the main
// sequencer). One bar of count-in, then the track once through while the mic
// listens; the notes found go into the track as a preview. Hold a coloured
// button + +/-: Octave / Key / Scale / Grid. Insert: slides on / off.
// Middle keeps the take, Delete throws it away, Rec held: again.


void cPianoRoll::startWhistle()
{
    if (padsMode())
    {
        mtPopups.show(0, "Whistle: not on a sliced sample track", 2);
        return;
    }
    if (whistle == Whistle::Taking)
        return;
    if (whistle == Whistle::Preview)
        dropWhistle(); // again: the take before goes
    if (menu != Menu::None)
        closeMenu(false);
    releaseAllButtons();
    clearSelection();
    mode = Mode::Idle;
    setRecArmed(false);
    char why[48];
    if (!whistlerec::start(track, why, sizeof(why)))
    {
        mtPopups.show(0, why, 2);
        refreshView();
        return;
    }
    whistle = Whistle::Taking;
    view.firstTick = 0;
    view.cursorTick = 0;
    refreshView();
}

void cPianoRoll::whistlePoll()
{
    if (whistle != Whistle::Taking)
        return;
    whistlerec::poll();
    const whistlerec::Phase ph = whistlerec::phase();
    if (ph == whistlerec::Phase::Off)
    {
        whistle = Whistle::None; // stopped during the count-in
        mtPopups.show(0, "Whistle take stopped", 1);
        refreshView();
        return;
    }
    if (ph != whistlerec::Phase::Done)
    {
        if ((uint32_t)s_clock - wLastDraw >= 60)
        {
            wLastDraw = (uint32_t)s_clock;
            refreshView(); // what it hears, as it hears it
        }
        return;
    }

    const whistle::Take& t = whistlerec::take();
    if (t.count == 0)
    {
        whistlerec::finish();
        whistle = Whistle::None;
        mtPopups.show(0, "No whistle heard - try closer to the mic", 2);
        refreshView();
        return;
    }
    // the track as it was, for Delete
    Sequencer::strPattern* p = current();
    wBackupCount = noteCount(p, track);
    for (int i = 0; i < wBackupCount; i++)
        s_whistleBackup[i] = getNote(p, track, i);
    beginEdit(kEditWhistle);
    wOctaves = whistle::autoOctaves(t, buttonNote(p, track, 0));
    wKey = t.key;
    wSnap = t.minor ? whistle::kSnapMinor : whistle::kSnapMajor;
    wGrid = 3;
    wSlides = true;
    whistle = Whistle::Preview;
    whistlerec::finish();
    applyWhistle();
    char msg[64];
    snprintf(msg, sizeof(msg), "%d notes in %s %s - Middle: keep", t.count, kKeyNames[wKey],
             t.minor ? "minor" : "major");
    mtPopups.show(0, msg, 2);
}

// the preview: the track as it was, plus the take with the settings now
void cPianoRoll::applyWhistle()
{
    Sequencer::strPattern* p = current();
    stopTrack(track);
    clearNotes(p, track);
    for (int i = 0; i < wBackupCount; i++)
        addNote(p, track, s_whistleBackup[i]);
    whistle::Placement pl{};
    pl.hopsPerTick = whistlerec::hopsPerTick();
    pl.anchorHop = whistlerec::anchorHop();
    pl.patternTicks = whistlerec::trackTicks() > 0 ? whistlerec::trackTicks() : trackSteps(p, track) * kTicksPerStep;
    pl.gridTicks = kWhistleGrid[clampInt(wGrid, 0, 5)];
    pl.octaves = wOctaves;
    pl.snap = wSnap;
    pl.key = wKey;
    pl.slides = wSlides;
    const int room = kMaxNotes - wBackupCount;
    const int n = whistle::toNotes(whistlerec::take(), pl, s_whistleNotes, room > 0 ? room : 0);
    for (int i = 0; i < n; i++)
        addNote(p, track, s_whistleNotes[i]);
    markChanged();
    refreshView();
}

void cPianoRoll::keepWhistle()
{
    if (whistle != Whistle::Preview)
        return;
    whistle = Whistle::None;
    mtPopups.show(0, "Whistle take kept", 1);
    refreshView();
}

void cPianoRoll::keepIfPreview()
{
    if (whistle == Whistle::Preview)
    {
        whistle = Whistle::None; // quietly: editing the notes keeps them
        refreshView();
    }
}

void cPianoRoll::dropWhistle()
{
    if (whistle != Whistle::Preview)
        return;
    Sequencer::strPattern* p = current();
    stopTrack(track);
    clearNotes(p, track);
    for (int i = 0; i < wBackupCount; i++)
        addNote(p, track, s_whistleBackup[i]);
    markChanged();
    whistle = Whistle::None;
    mtPopups.show(0, "Whistle take thrown away", 1);
    refreshView();
}

// a coloured button held + +/-: 0 octave, 1 key, 2 scale, 3 grid
void cPianoRoll::changeWhistle(int which, int dir)
{
    switch (which)
    {
        case 0: wOctaves = clampInt(wOctaves + dir, -5, 3); break;
        case 1: wKey = ((wKey + dir) % 12 + 12) % 12; break;
        case 2: wSnap = (uint8_t)(((int)wSnap + dir + whistle::kSnapCount) % whistle::kSnapCount); break;
        case 3: wGrid = clampInt(wGrid + dir, 0, 5); break;
        default: return;
    }
    applyWhistle();
}

void cPianoRoll::update()
{
    // Menu held 0.5 s: the automation view on / off
    if (menuDown && !menuHoldDone && (uint32_t)s_clock - menuDownAt >= 500)
    {
        menuHoldDone = true;
        toggleAuto();
    }
    if (!g_recArmed || !sequencer.isPlay())
        g_recTrack = track; // a take starting here is on this track
    if (recPoll())
        refreshView();
    if (takeWhistleRequest())
        startWhistle(); // Rec held 1 s
    whistlePoll();

    if (auditionOffAt != 0 && (uint32_t)s_clock >= auditionOffAt)
    {
        auditionOffAt = 0;
        bool anyHeld = false;
        for (int i = 0; i < 8; i++)
            anyHeld = anyHeld || held[i];
        if (!anyHeld)
            auditionOff(track);
    }

    int ph = playheadTick(track);
    int phStep = ph < 0 ? -1 : ph / (kTicksPerStep / 4);
    if (phStep != lastPlayheadDrawn)
    {
        lastPlayheadDrawn = phStep;
        // live-recorded notes appear as they are played
        refreshView();
    }
}

// ---------------------------------------------------------------------------
// selection helpers

int cPianoRoll::selectionCount()
{
    const Sequencer::strPattern* p = current();
    int count = noteCount(p, track), n = 0;
    for (int i = 0; i < count; i++)
        if (getNote(p, track, i).flags & kNoteFlagSelected)
            n++;
    return n;
}

void cPianoRoll::clearSelection()
{
    Sequencer::strPattern* p = current();
    int count = noteCount(p, track);
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        if (n.flags & kNoteFlagSelected)
        {
            n.flags &= (uint8_t)~kNoteFlagSelected;
            setNote(p, track, i, n);
        }
    }
}

// the note the cursor is on: one starting within +-10 of the cursor square
// (closest first), otherwise one that covers it
int cPianoRoll::findEditNote(int tick, int pitch)
{
    const Sequencer::strPattern* p = current();
    int count = noteCount(p, track);
    int best = -1, bestDist = 11;
    for (int i = count - 1; i >= 0; i--)
    {
        Note n = getNote(p, track, i);
        if (n.pitch != pitch)
            continue;
        int d = (int)n.start - tick;
        if (d < 0)
            d = -d;
        if (d < bestDist)
        {
            bestDist = d;
            best = i;
        }
    }
    if (best >= 0)
        return best;
    return findNoteAt(p, track, tick, pitch);
}

int cPianoRoll::selectUnderCursor()
{
    Sequencer::strPattern* p = current();
    int idx = findEditNote(view.cursorTick, view.cursorPitch);
    if (idx < 0)
        return 0;
    Note n = getNote(p, track, idx);
    n.flags |= kNoteFlagSelected;
    setNote(p, track, idx, n);
    return 1;
}

int cPianoRoll::selectInBox()
{
    Sequencer::strPattern* p = current();
    int t1 = view.boxTick1 < view.boxTick2 ? view.boxTick1 : view.boxTick2;
    int t2 = (view.boxTick1 < view.boxTick2 ? view.boxTick2 : view.boxTick1) + view.gridTicks;
    int pHi = view.boxPitch1 > view.boxPitch2 ? view.boxPitch1 : view.boxPitch2;
    int pLo = view.boxPitch1 > view.boxPitch2 ? view.boxPitch2 : view.boxPitch1;

    int count = noteCount(p, track), selected = 0;
    for (int i = 0; i < count; i++)
    {
        Note n = getNote(p, track, i);
        bool inside = n.pitch >= pLo && n.pitch <= pHi && n.start < t2 && n.start + n.length > t1;
        if (inside)
        {
            n.flags |= kNoteFlagSelected;
            setNote(p, track, i, n);
            selected++;
        }
    }
    return selected;
}

// indices to edit: the selection, else the note(s) of the ghost under the cursor
static int collectTargets(int* out, int maxOut)
{
    const Sequencer::strPattern* p = current();
    int count = noteCount(p, PR->track);
    int n = 0;
    for (int i = 0; i < count && n < maxOut; i++)
        if (getNote(p, PR->track, i).flags & kNoteFlagSelected)
            out[n++] = i;
    if (n > 0 || PR->mode != cPianoRoll::Mode::Idle)
        return n;
    for (int g = 0; g < PR->view.ghostCount && n < maxOut; g++)
    {
        (void)p;
        int idx = PR->findEditNote(PR->view.cursorTick, PR->view.ghostPitches[g]);
        if (idx < 0)
            continue;
        bool dup = false;
        for (int k = 0; k < n; k++)
            dup = dup || out[k] == idx;
        if (!dup)
            out[n++] = idx;
    }
    return n;
}

// ---------------------------------------------------------------------------
// actions

void cPianoRoll::auditionGhost(bool on)
{
    if (on && singMode())
        g_liveSyllable = syllable;
    if (on)
    {
        g_liveChordSlot = view.ghostChordSlot; // a chord synth: the ghost's chord with it
        auditionChord(track, view.ghostPitches, view.ghostCount, (uint8_t)velocity);
        g_liveChordSlot = 0;
    }
    else
        auditionOff(track);
}

void cPianoRoll::moveCursor(int dTicks, int dPitch)
{
    view.cursorTick += dTicks;
    view.cursorPitch += dPitch;
    refreshView();
    if (autoAudition && dPitch != 0 && mode == Mode::Idle)
    {
        auditionGhost(true);
        auditionOffAt = (uint32_t)s_clock + 250;
    }
}

void cPianoRoll::moveSelection(int dTicks, int dPitch)
{
    Sequencer::strPattern* p = current();
    int targets[kMaxNotes];
    int n = collectTargets(targets, kMaxNotes);
    if (n == 0)
        return;

    // limit the move so every selected note stays inside the pattern / pitch range
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, track, targets[i]);
        if (note.start + dTicks < 0)
            dTicks = -note.start;
        if (note.start + dTicks > view.patternTicks - 1)
            dTicks = view.patternTicks - 1 - note.start;
        if (note.pitch + dPitch < 0)
            dPitch = -note.pitch;
        if (note.pitch + dPitch > 127)
            dPitch = 127 - note.pitch;
        if (view.sliceCount > 0)
        {
            // slices stay on slice rows, FX notes in the FX lane
            const bool fx = isSliceFxPitch(note.pitch);
            const int lo = fx ? kSliceFxFirstNote : kFirstSliceNote;
            const int hi = fx ? kFirstSliceNote - 1 : kFirstSliceNote + view.sliceCount - 1;
            if (note.pitch + dPitch < lo)
                dPitch = lo - note.pitch;
            if (note.pitch + dPitch > hi)
                dPitch = hi - note.pitch;
        }
    }
    if (dTicks == 0 && dPitch == 0)
        return;

    beginEdit(kEditMove);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, track, targets[i]);
        note.start = (uint16_t)(note.start + dTicks);
        note.pitch = (uint8_t)(note.pitch + dPitch);
        setNote(p, track, targets[i], note);
    }
    view.cursorTick += dTicks;
    view.cursorPitch += dPitch;
    markChanged();
    refreshView();

    if (dPitch != 0)
    {
        // let you hear where the grabbed note went
        Note first = getNote(p, track, targets[0]);
        if (singMode())
            g_liveSyllable = noteSyllable(first);
        auditionOn(track, first.pitch, first.velocity);
        auditionOffAt = (uint32_t)s_clock + 200;
    }
}

void cPianoRoll::pressUp()
{
    int d = shiftActive() ? 12 : 1;
    if (mode == Mode::Move)
        moveSelection(0, d);
    else
        moveCursor(0, d);
}

void cPianoRoll::pressDown()
{
    int d = shiftActive() ? -12 : -1;
    if (mode == Mode::Move)
        moveSelection(0, d);
    else
        moveCursor(0, d);
}

void cPianoRoll::pressLeft()
{
    int d = shiftActive() ? -4 * kTicksPerStep : -view.gridTicks; // Shift: a beat
    if (mode == Mode::Move)
        moveSelection(d, 0);
    else
        moveCursor(d, 0);
}

void cPianoRoll::pressRight()
{
    int d = shiftActive() ? 4 * kTicksPerStep : view.gridTicks; // Shift: a beat
    if (mode == Mode::Move)
        moveSelection(d, 0);
    else
        moveCursor(d, 0);
}

void cPianoRoll::placeGhost()
{
    Sequencer::strPattern* p = current();
    int start = clampInt(view.cursorTick + nudge, 0, view.patternTicks - 1);
    bool any = false;
    beginEdit(kEditPlace);
    for (int g = 0; g < view.ghostCount; g++)
    {
        uint8_t pitch = view.ghostPitches[g];
        if (findEditNote(view.cursorTick, pitch) >= 0)
            continue;
        Note n{};
        n.start = (uint16_t)start;
        n.length = (uint16_t)lengthTicks;
        n.pitch = pitch;
        n.velocity = (uint8_t)velocity;
        if (view.sliceCount > 0 && isSliceFxPitch(pitch))
            n.velocity = sliceFxSetting(track, sliceFxOfPitch(pitch)); // an FX note: its setting
        n.setChance(chance);
        if (singMode())
            setNoteSyllable(n, syllable);
        else if (view.ghostChordSlot > 0)
            setNoteChordSlot(n, view.ghostChordSlot); // a chord synth: one note, its chord locked on it
        if (addNote(p, track, n) < 0)
        {
            mtPopups.show(0, "Track is full (251 notes)", 1);
            break;
        }
        any = true;
    }
    if (any)
        markChanged();
}

// slice tracks: hold a top button, move to a slice row, press Middle =
// that button plays the slice from now on
bool cPianoRoll::assignSliceToHeld()
{
    if (!padsMode() || mode != Mode::Idle)
        return false;
    int button = -1;
    for (int i = 0; i < 8; i++)
        if (held[i])
        {
            button = i;
            break;
        }
    if (button < 0)
        return false;
    int slice = view.cursorPitch - kFirstSliceNote;
    if (slice < 0 || slice >= sliceCount(current(), track))
        return false;
    setSliceForButton(current(), track, button, slice);
    heldNotes[button][0] = (uint8_t)view.cursorPitch; // its release frees the right note
    char msg[40];
    snprintf(msg, sizeof(msg), "Button %d = slice %d", button + 1, slice + 1);
    mtPopups.show(0, msg, 1);
    markChanged();
    refreshView();
    return true;
}

void cPianoRoll::pressMiddle()
{
    switch (mode)
    {
        case Mode::Idle:
        {
            int idx = findEditNote(view.cursorTick, view.cursorPitch);
            if (idx >= 0 && selectUnderCursor())
            {
                mode = Mode::Move; // grabbed a note
                Note n = getNote(current(), track, idx);
                if (singMode())
                    g_liveSyllable = noteSyllable(n);
                auditionOn(track, n.pitch, n.velocity);
            }
            else
            {
                auditionGhost(true);
                placeGhost();
            }
            break;
        }
        case Mode::Move:
            clearSelection(); // let go
            mode = Mode::Idle;
            break;
        case Mode::BoxDrag:
            pressInsert(); // middle also locks the box
            return;
    }
    refreshView();
}

void cPianoRoll::pressInsert()
{
    switch (mode)
    {
        case Mode::Idle:
            clearSelection();
            mode = Mode::BoxDrag;
            view.boxTick1 = view.cursorTick;
            view.boxPitch1 = view.cursorPitch;
            break;
        case Mode::BoxDrag:
            mode = selectInBox() > 0 ? Mode::Move : Mode::Idle;
            if (mode == Mode::Idle)
                mtPopups.show(0, "No notes inside the box", 1);
            break;
        case Mode::Move:
            clearSelection();
            mode = Mode::Idle;
            break;
    }
    refreshView();
}

// Shift + Insert: the note(s) under the cursor (or selected) slide in from
// the note before, or stop sliding. A note that slides gets the note before
// held up to it (a sample track glides only while that note still sounds).
void cPianoRoll::toggleSlide()
{
    Sequencer::strPattern* p = current();
    int targets[kMaxNotes];
    const int n = collectTargets(targets, kMaxNotes);
    if (n == 0)
    {
        mtPopups.show(0, "Slide: stand on a note", 1);
        return;
    }
    bool allOn = true;
    for (int i = 0; i < n; i++)
        allOn = allOn && (getNote(p, track, targets[i]).flags & kNoteFlagSlide);
    beginEdit(kEditSlide);
    const int count = noteCount(p, track);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, track, targets[i]);
        if (allOn)
            note.flags &= (uint8_t)~kNoteFlagSlide;
        else
        {
            note.flags |= kNoteFlagSlide;
            // the note before (starting last before this one): held up to this one
            int before = -1;
            for (int k = 0; k < count; k++)
            {
                const Note o = getNote(p, track, k);
                if (o.start < note.start && (before < 0 || o.start > getNote(p, track, before).start))
                    before = k;
            }
            if (before >= 0)
            {
                Note o = getNote(p, track, before);
                if (o.start + o.length < note.start)
                {
                    o.length = (uint16_t)(note.start - o.start);
                    setNote(p, track, before, o);
                }
            }
        }
        setNote(p, track, targets[i], note);
    }
    markChanged();
    mtPopups.show(0, allOn ? "Slide OFF" : "Slide ON", 1);
    refreshView();
}

void cPianoRoll::pressDelete()
{
    if (mode == Mode::BoxDrag)
    {
        mode = Mode::Idle;
        refreshView();
        return;
    }
    Sequencer::strPattern* p = current();
    if (shiftActive())
    {
        beginEdit(kEditClear);
        stopTrack(track);
        clearNotes(p, track);
        markChanged();
        mode = Mode::Idle;
        mtPopups.show(0, "Track cleared", 1);
        refreshView();
        return;
    }
    int targets[kMaxNotes];
    int n = collectTargets(targets, kMaxNotes);
    if (n == 0)
    {
        if (chordSlot >= 0)
        {
            chordSlot = -1; // nothing to delete: the ghost goes back to a single note
            inversion = 0;
            refreshView();
        }
        return;
    }
    beginEdit(kEditDelete);
    // remove highest indices first so the others stay valid
    for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++)
            if (targets[b] > targets[a])
            {
                int t = targets[a];
                targets[a] = targets[b];
                targets[b] = t;
            }
    for (int i = 0; i < n; i++)
        removeNote(p, track, targets[i]);
    if (n > 0)
        markChanged();
    mode = Mode::Idle;
    refreshView();
}

void cPianoRoll::toggleShift()
{
    refreshView();
}

void cPianoRoll::changeParam(int delta)
{
    if (whistle == Whistle::Preview)
    {
        changeWhistle((int)param, delta > 0 ? 1 : -1);
        return;
    }
    Sequencer::strPattern* p = current();
    int targets[kMaxNotes];
    const bool sing = singMode();
    int n = (param == kParamInversion && !sing) ? 0 : collectTargets(targets, kMaxNotes);

    if (n == 0)
    {
        // nothing under the cursor: change what the next placed note gets
        switch (param)
        {
            case kParamProb: chance = clampInt(chance + delta * 5, 0, 100); break;
            case kParamVelocity: velocity = clampInt(velocity + delta, 1, 127); break;
            case kParamNudge:
                nudge = clampInt(nudge + delta, -(view.gridTicks / 2), view.gridTicks / 2 - 1);
                break;
            case kParamInversion:
            {
                if (sing)
                {
                    syllable = ((syllable + delta) % kSyllables + kSyllables) % kSyllables; // the next note's syllable
                    break;
                }
                int c = chordNoteCount();
                inversion = ((inversion + delta) % c + c) % c;
                break;
            }
            default: break;
        }
        refreshView();
        if (mode == Mode::Idle && (autoAudition || param == kParamInversion))
        {
            auditionGhost(true);
            auditionOffAt = (uint32_t)s_clock + 250;
        }
        return;
    }

    beginEdit(kEditParam);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, track, targets[i]);
        switch (param)
        {
            case kParamProb: note.setChance(note.chance() + delta * 5); break;
            case kParamVelocity:
                note.velocity = (uint8_t)clampInt(note.velocity + delta, 1, 127);
                if (view.sliceCount > 0 && isSliceFxPitch(note.pitch))
                    s_sliceFxSetting[track & 7][sliceFxOfPitch(note.pitch)] = note.velocity; // the next one gets it too
                break;
            case kParamNudge:
                note.start = (uint16_t)clampInt(note.start + delta, 0, view.patternTicks - 1);
                break;
            case kParamInversion: setNoteSyllable(note, noteSyllable(note) + delta); break; // a singing synth
            default: break;
        }
        setNote(p, track, targets[i], note);
    }
    markChanged();
    refreshView();
    if (sing && param == kParamInversion && mode == Mode::Idle)
    {
        // hear the new syllable
        Note first = getNote(p, track, targets[0]);
        g_liveSyllable = noteSyllable(first);
        auditionOn(track, first.pitch, first.velocity);
        auditionOffAt = (uint32_t)s_clock + 250;
    }
}

void cPianoRoll::changeLength(int deltaGrid)
{
    Sequencer::strPattern* p = current();
    int step = view.gridTicks;
    int minLen = step / 2;
    int maxLen = Sequencer::MAXSTEP * kTicksPerStep;
    int targets[kMaxNotes];
    int n = collectTargets(targets, kMaxNotes);

    auto stepLength = [&](int len) {
        // half a step is the shortest; from there lengths move in whole steps
        if (len <= minLen && deltaGrid > 0)
            return step;
        if (len == step && deltaGrid < 0)
            return minLen;
        return clampInt(len + deltaGrid * step, minLen, maxLen);
    };

    if (n == 0)
    {
        lengthTicks = stepLength(lengthTicks);
        refreshView();
        return;
    }
    beginEdit(kEditLength);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, track, targets[i]);
        note.length = (uint16_t)stepLength(note.length);
        setNote(p, track, targets[i], note);
        lengthTicks = note.length;
    }
    markChanged();
    refreshView();
}

// big +/- with notes selected: their length in whole bars (to the next / previous bar line,
// never shorter than one grid step)
void cPianoRoll::changeLengthBars(int dir)
{
    Sequencer::strPattern* p = current();
    const int bar = 16 * kTicksPerStep;
    const int maxLen = Sequencer::MAXSTEP * kTicksPerStep;
    int targets[kMaxNotes];
    const int n = collectTargets(targets, kMaxNotes);
    if (n == 0)
        return;
    beginEdit(kEditLength);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, track, targets[i]);
        int len = note.length;
        if (dir > 0)
            len = (len / bar + 1) * bar;
        else
            len = len % bar ? (len / bar) * bar : len - bar;
        if (len < view.gridTicks)
            len = view.gridTicks;
        note.length = (uint16_t)clampInt(len, 1, maxLen);
        setNote(p, track, targets[i], note);
        lengthTicks = note.length;
    }
    markChanged();
    refreshView();
}

void cPianoRoll::changeZoom(int delta)
{
    zoom = clampInt(zoom + delta, -12, 48);
    refreshView();
}

void cPianoRoll::topButton(int button, bool pressed)
{
    if (button < 0 || button >= 8)
        return;

    if (!pressed)
    {
        if (!held[button])
            return;
        held[button] = false;
        if (heldFx[button])
        {
            heldFx[button] = false;
            setLiveSliceFx(track, button, false, 0); // the effect goes off
        }
        if (heldFeel[button])
        {
            heldFeel[button] = false;
            chordRelease(track, button); // its notes stop (and end their recording)
            if (g_recArmed)
                markChanged();
        }
        if (heldRecording[button])
        {
            liveRecordOff(track, heldNotes[button], heldCount[button]);
            heldRecording[button] = false;
            markChanged();
        }
        bool anyHeld = false;
        for (int i = 0; i < 8; i++)
            anyHeld = anyHeld || held[i];
        if (!anyHeld && auditionOffAt == 0)
            auditionOff(track);
        refreshView();
        return;
    }

    Sequencer::strPattern* p = current();
    bool pads = padsMode();
    if (shiftActive() && pads)
    {
        sliceFxButton(button);
        return;
    }
    if (shiftActive())
    {
        topTool(button); // Shift + top: the tools
        return;
    }
    const bool chords = !pads && !s_noteMode; // the Canopy chords (the note mode: the track's notes)
    bool recording = g_recArmed && sequencer.isPlay();
    int slot = button; // top 1-8 = palette chords 1-8
    heldIsNote[button] = false;

    uint8_t notes[kMaxChordNotes];
    int n = 0;
    int lockSlot = 0; // a chord synth: the palette chord the one note carries
    if (pads)
    {
        int pitch = clampInt(kFirstSliceNote + sliceForButton(p, track, button), 0, 127);
        notes[0] = (uint8_t)pitch;
        n = 1;
        chordSlot = -1;
        view.cursorPitch = pitch;
    }
    else if (!chords && singMode())
    {
        // a singing synth: the button picks the syllable and sings it at C
        chordSlot = -1;
        inversion = 0;
        syllable = button;
        g_liveSyllable = button;
        notes[0] = 60;
        n = 1;
    }
    else if (!chords)
    {
        // the button's own note; the ghost goes there, so Middle places it
        chordSlot = -1;
        inversion = 0;
        notes[0] = (uint8_t)buttonNote(p, track, button);
        view.cursorPitch = notes[0];
        heldIsNote[button] = true;
        n = 1;
    }
    else
    {
        PaletteChord c = getPaletteChord(p, slot);
        chordSlot = slot;
        inversion = c.inversion;
        view.cursorPitch = c.root;
        n = buildPaletteChord(c, notes, kMaxChordNotes);
        if (n == 0)
        {
            notes[0] = c.root;
            n = 1;
        }
        if (lockMode())
        {
            // a chord synth: ONE note, the chord's lowest, with the chord locked on it
            uint8_t low = notes[0];
            for (int i = 1; i < n; i++)
                low = notes[i] < low ? notes[i] : low;
            notes[0] = low;
            n = 1;
            view.cursorPitch = low;
            lockSlot = slot + 1;
        }
    }

    held[button] = true;
    heldCount[button] = (uint8_t)n;
    for (int i = 0; i < n; i++)
        heldNotes[button][i] = notes[i];
    heldFeel[button] = false;

    auditionOffAt = 0;
    if (chords && lockSlot == 0 && getSettings(p, track).feel.any())
    {
        // the chord page's feel: strummed, arpeggiated or humanized while held;
        // the chord player records each note as it plays
        if (recording)
            beginEdit(kEditRecord);
        auditionOff(track);
        heldFeel[button] = true;
        chordPress(track, button, notes, n, (uint8_t)velocity);
        if (recording)
            markChanged();
        refreshView();
        return;
    }
    g_liveChordSlot = lockSlot; // a chord synth: the chord goes with the note (and is recorded on it)
    auditionChord(track, notes, n, (uint8_t)velocity);

    if (recording)
    {
        // slices on a drum track are single hits; everything else records its held length
        bool hold = !pads;
        beginEdit(kEditRecord);
        if (liveRecordOn(track, notes, n, (uint8_t)velocity, hold))
        {
            heldRecording[button] = hold;
            markChanged();
        }
        else
        {
            mtPopups.show(0, "Track is full (251 notes)", 1);
        }
    }
    g_liveChordSlot = 0;
    refreshView();
}

// a slice track, Shift + top button: the FX lane's effect `fx`.
//  - always: on while held, for the slices playing (live)
//  - playing with Rec on: recorded as an FX note as long as it is held
//  - stopped: an FX note placed at the cursor (the ghost's length)
void cPianoRoll::sliceFxButton(int fx)
{
    Sequencer::strPattern* p = current();
    const uint8_t pitch = (uint8_t)pitchOfSliceFx(fx);
    const uint8_t setting = sliceFxSetting(track, fx);
    held[fx] = true;
    heldFx[fx] = true;
    heldIsNote[fx] = false;
    heldFeel[fx] = false;
    heldCount[fx] = 1;
    heldNotes[fx][0] = pitch;
    setLiveSliceFx(track, fx, true, setting);
    view.cursorPitch = pitch;
    if (g_recArmed && sequencer.isPlay())
    {
        beginEdit(kEditRecord);
        if (liveRecordOn(track, &pitch, 1, setting, true))
        {
            heldRecording[fx] = true;
            markChanged();
        }
        else
            mtPopups.show(0, "Track is full (251 notes)", 1);
    }
    else if (!sequencer.isPlay())
    {
        if (findEditNote(view.cursorTick, pitch) < 0)
        {
            beginEdit(kEditPlace);
            Note n{};
            n.start = (uint16_t)clampInt(view.cursorTick, 0, view.patternTicks - 1);
            n.length = (uint16_t)lengthTicks;
            n.pitch = pitch;
            n.velocity = setting;
            if (addNote(p, track, n) < 0)
                mtPopups.show(0, "Track is full (251 notes)", 1);
            else
                markChanged();
        }
    }
    refreshView();
}

bool cPianoRoll::retuneHeld(int semis)
{
    int b = -1;
    for (int i = 0; i < 8; i++)
        if (held[i] && heldIsNote[i])
        {
            b = i;
            break;
        }
    if (b < 0 || heldRecording[b])
        return false; // nothing held (or a note being recorded keeps its pitch)
    Sequencer::strPattern* p = current();
    const int note = clampInt(buttonNote(p, track, b) + semis, 0, 127);
    setButtonNote(p, track, b, note);
    markChanged();
    // hear it: the old note off, the new one on, still held
    auditionOff(track);
    heldNotes[b][0] = (uint8_t)note;
    auditionOn(track, (uint8_t)note, (uint8_t)velocity);
    view.cursorPitch = note;
    refreshView();
    return true;
}

void cPianoRoll::releaseAllButtons()
{
    for (int i = 0; i < 8; i++)
    {
        if (!held[i])
            continue;
        held[i] = false;
        if (heldFx[i])
        {
            heldFx[i] = false;
            setLiveSliceFx(track, i, false, 0);
        }
        if (heldFeel[i])
        {
            heldFeel[i] = false;
            chordRelease(track, i);
        }
        if (heldRecording[i])
        {
            liveRecordOff(track, heldNotes[i], heldCount[i]);
            heldRecording[i] = false;
            markChanged();
        }
    }
    auditionOff(track);
}

// Shift + top button: the tools
void cPianoRoll::topTool(int button)
{
    Sequencer::strPattern* p = current();
    switch (button)
    {
        case kTopNotesChords:
            s_noteMode = !s_noteMode;
            chordSlot = -1;
            inversion = 0;
            g_shiftLatched = false; // back to playing
            mtPopups.show(0, s_noteMode ? "Top row: notes" : "Top row: chords", 1);
            break;
        case kTopSelectAll: utility(kToolSelectAll); return;
        case kTopOctDown: utility(kToolOctDown); return;
        case kTopOctUp: utility(kToolOctUp); return;
        case kTopLegato: utility(kToolLegato); return;
        case kTopDouble: utility(kToolDouble); return;
        case kTopGhosts: utility(kToolGhosts); return;
        case kTopPLock:
        {
            // the selected notes' steps get what is changed in the synth editor
            const int part = automation::trackSynthPart(track);
            if (part < 0)
            {
                mtPopups.show(0, "P-lock: synth tracks only", 1);
                break;
            }
            g_plock = PLockSession();
            g_plock.steps = trackSteps(p, track);
            const int count = noteCount(p, track);
            for (int i = 0; i < count; i++)
            {
                const Note n = getNote(p, track, i);
                if (!(n.flags & kNoteFlagSelected))
                    continue;
                g_plock.notes++;
                const int first = n.start / kTicksPerStep;
                const int last = (n.start + (n.length > 0 ? n.length - 1 : 0)) / kTicksPerStep;
                for (int st = first; st <= last && st < g_plock.steps && st < 128; st++)
                    g_plock.bits[st >> 3] |= (uint8_t)(1u << (st & 7));
            }
            if (g_plock.notes == 0)
            {
                g_plock = PLockSession();
                mtPopups.show(0, "P-lock: select notes first (Insert / Sel all)", 2);
                break;
            }
            g_plock.active = true;
            g_plock.track = track;
            g_plock.pattern = mtProject.values.actualPattern;
            g_plock.part = part;
            g_shiftLatched = false;
            releaseAllButtons();
            openSoundParameters(this, track);
            return;
        }
        default: return;
    }
    refreshView();
}

void cPianoRoll::utility(int button)
{
    Sequencer::strPattern* p = current();
    switch (button)
    {
        case 2:
            // ghost notes: see the other melodic tracks (view only)
            s_otherTracks = !s_otherTracks;
            mtPopups.show(0, s_otherTracks ? "Ghost notes ON" : "Ghost notes OFF", 1);
            break;
        case kToolOctDown:
        case kToolOctUp:
        case kToolSemiUp:
        case kToolSemiDown:
        {
            const int shift = button == kToolOctDown ? -12 : (button == kToolOctUp ? 12 : (button == kToolSemiUp ? 1 : -1));
            beginEdit(kEditTool);
            transposeNotes(p, track, shift);
            markChanged();
            break;
        }
        case 4:
        {
            // select every note; the d-pad then moves them all
            int count = noteCount(p, track);
            for (int i = 0; i < count; i++)
            {
                Note n = getNote(p, track, i);
                n.flags |= kNoteFlagSelected;
                setNote(p, track, i, n);
            }
            mode = count > 0 ? Mode::Move : Mode::Idle;
            break;
        }
        case 5:
            beginEdit(kEditTool);
            reverseNotes(p, track);
            markChanged();
            mtPopups.show(0, "Reversed", 1);
            break;
        case 6:
            beginEdit(kEditTool);
            if (duplicateTrack(p, track))
            {
                markChanged();
                mtPopups.show(0, "Track doubled", 1);
            }
            else
            {
                mtPopups.show(0, "Can't double: max 128 steps / 251 notes", 2);
            }
            break;
        case 7:
            beginEdit(kEditTool);
            legatoNotes(p, track);
            markChanged();
            mtPopups.show(0, "Legato", 1);
            break;
        default: return;
    }
    refreshView();
}

// Copy: the selected notes, or the note(s) under the cursor.
// Shift + Copy: paste them with the first note at the cursor.
void cPianoRoll::copyOrPaste()
{
    Sequencer::strPattern* p = current();
    if (shiftActive())
    {
        if (!hasClipboard())
        {
            mtPopups.show(0, "Copy some notes first", 1);
            return;
        }
        beginEdit(kEditTool);
        int n = pasteNotes(p, track, view.cursorTick);
        markChanged();
        char msg[32];
        snprintf(msg, sizeof(msg), "Pasted %d notes", n);
        mtPopups.show(0, msg, 1);
        refreshView();
        return;
    }
    int targets[kMaxNotes];
    int n = collectTargets(targets, kMaxNotes);
    if (n == 0)
    {
        mtPopups.show(0, "Nothing to copy here", 1);
        return;
    }
    copyNotes(p, track, targets, n);
    char msg[32];
    snprintf(msg, sizeof(msg), "Copied %d notes", n);
    mtPopups.show(0, msg, 1);
}

void cPianoRoll::openTrackPage()
{
    uint32_t options = cGibGobPages::makeOptions(cGibGobPages::kPageTrack, cGibGobPages::kFromPianoRoll, track);
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobPages, options);
}

// Shift + FX2: the chord page (the 8 top-row chords and how they are played)
void cPianoRoll::openChordPage()
{
    releaseAllButtons();
    uint32_t options = cGibGobPages::makeOptions(cGibGobPages::kPagePalette, cGibGobPages::kFromPianoRoll, track);
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobPages, options);
}

// ---------------------------------------------------------------------------
// menus: Quantize (Shift+Note), Acid (Shift+Instr), Arp (Shift+FX1)

enum AcidRow
{
    kAcidStyle = 0,
    kAcidDensity,
    kAcidSlide,
    kAcidNotes,
    kAcidTracks, // "In use": which tracks the line listens to (Left/Right pick, +/- or Middle switch)
    kAcidAccent,
    kAcidEnvelope,
    kAcidApply,
    kAcidRowCount
};

enum ArpRow
{
    kArpRowMode = 0,
    kArpRowRate,
    kArpRowOctaves,
    kArpRowGate,
    kArpRowGoApe,
    kArpRowRhythm,
    kArpRowApeGate,
    kArpRowApeNotes,
    kArpRowCount
};

enum ImproRow
{
    kImproStyle = 0,
    kImproDensity,
    kImproRange,
    kImproOctave,
    kImproTake,
    kImproRowCount
};

static int s_menuRow = 0;

static uint32_t newSeed();

void cPianoRoll::openMenu(Menu m)
{
    if (mode != Mode::Idle)
    {
        clearSelection();
        mode = Mode::Idle;
    }
    releaseAllButtons();
    g_shiftLatched = false; // Shift did its job: opening the menu
    menu = m;
    s_menuRow = 0;
    if (m == Menu::Quantize)
    {
        s_menuRow = -1; // on the column titles
    }
    else if (m == Menu::Impro)
    {
        // the first take right away (the chords stay; the take is the selected notes)
        beginEdit(kEditTool);
        clearSelection();
        improSeed = newSeed();
        improTake(false);
    }
    else if (m == Menu::Arp)
    {
        arpBackup = getSettings(current(), track);
        if (arpBackup.arpMode == kArpOff)
        {
            // start from something you can hear
            TrackSettings s = arpBackup;
            s.arpMode = kArpUp;
            setSettings(current(), track, s);
        }
    }
    refreshView();
}

void cPianoRoll::closeMenu(bool apply)
{
    Sequencer::strPattern* p = current();
    Menu m = menu;
    menu = Menu::None;
    view.menu.active = false;
    view.picker.active = false;

    if (m == Menu::Impro)
    {
        if (apply)
        {
            clearSelection(); // kept: notes like the others now
            markChanged();
            mtPopups.show(0, "Impro kept", 1);
        }
        else
            improDrop();
    }
    if (m == Menu::Arp)
    {
        if (apply)
        {
            TrackSettings chosen = getSettings(p, track);
            setSettings(p, track, arpBackup); // undo goes back to before the menu
            beginEdit(kEditTool);
            setSettings(p, track, chosen);
            stopTrack(track);
            int written = renderArp(p, track);
            if (written > 0)
            {
                markChanged();
                char msg[40];
                snprintf(msg, sizeof(msg), "Arp applied: %d notes", written);
                mtPopups.show(0, msg, 1);
            }
            else
            {
                setSettings(p, track, arpBackup);
                mtPopups.show(0, "Nothing to apply: place notes for the arp first", 2);
            }
        }
        else
        {
            setSettings(p, track, arpBackup); // back: as it was before the menu
        }
    }
    refreshView();
}

void cPianoRoll::refreshMenu()
{
    PianoMenuView& m = view.menu;
    PickerView& pk = view.picker;
    m.active = false;
    pk.active = false;

    for (int i = 0; i < 8; i++)
    {
        view.bar.text[i] = "";
        view.bar.fill[i] = 0;
        view.bar.highlighted[i] = false;
    }
    view.bar.text[7] = "Back";

    if (menu == Menu::Picker)
    {
        pk.active = true;
        memcpy(pk.mask, pickerMask, sizeof(pk.mask));
        pk.cursor = clampInt(pk.cursor, 0, 127);
        if (pk.cursor < pk.firstPitch)
            pk.firstPitch = pk.cursor - pk.cursor % 12;
        if (pk.cursor >= pk.firstPitch + pk.keys)
            pk.firstPitch = (pk.cursor - pk.keys + 12) - (pk.cursor - pk.keys + 12) % 12;
        pk.firstPitch = clampInt(pk.firstPitch, 0, 128 - pk.keys);
        view.bar.text[6] = "Apply";
        view.bar.fill[6] = color::kNoteBtn;
        view.bar.highlighted[6] = true;
        return;
    }

    m.active = true;
    if (menu == Menu::Quantize)
    {
        m.cols = 2;
        m.rows = 1;
        snprintf(m.title, sizeof(m.title), "Edit  -  track %d", track + 1);
        m.toolCount = 9;
        for (int t = 0; t < 10; t++)
        {
            const int tool = kToolGrid[t / 5][t % 5];
            if (tool < 0)
                continue;
            snprintf(m.tool[t], sizeof(m.tool[t]), "%s", kToolNames[tool]);
            m.toolOn[t] = tool == kToolGhosts && s_otherTracks;
        }
        m.toolCursor = s_menuRow >= 1 ? (s_menuRow - 1) * 5 + s_toolCol : -1;
        snprintf(m.colTitle[0], sizeof(m.colTitle[0]), "Quantize");
        snprintf(m.colTitle[1], sizeof(m.colTitle[1]), "Humanize");
        for (int i = 0; i < 2; i++)
        {
            snprintf(m.row[i].label, sizeof(m.row[i].label), "Amount");
            snprintf(m.row[i].value, sizeof(m.row[i].value), "%d", quantAmount[i]);
            m.row[i].isAction = false;
        }
        m.colCursor = quantCol;
        m.cursor = s_menuRow < 0 ? -1 : (s_menuRow == 0 ? 0 : 99); // 99: in the tools
        m.accent = color::kNoteBtn;
        if (s_menuRow >= 1)
            snprintf(m.hint, sizeof(m.hint), "Middle: do it   Up: back to Quantize / Humanize");
        else
            snprintf(m.hint, sizeof(m.hint), "Left/Right: column  Down: amount, tools  7: Apply");
        view.bar.text[6] = "Apply";
        view.bar.fill[6] = color::kNoteBtn;
        view.bar.highlighted[6] = true;
    }
    else if (menu == Menu::Acid)
    {
        m.cols = 1;
        m.rows = kAcidRowCount;
        snprintf(m.title, sizeof(m.title), "Bassline  -  track %d", track + 1);
        static const char* const kLabels[kAcidRowCount] = { "Style", "Density", "Slide", "Notes", "Tracks",
                                                            "Accent", "Envelope", "Apply" };
        for (int r = 0; r < kAcidRowCount; r++)
        {
            snprintf(m.row[r].label, sizeof(m.row[r].label), "%s", kLabels[r]);
            m.row[r].isAction = (r == kAcidApply);
            m.row[r].value[0] = 0;
        }
        snprintf(m.row[kAcidStyle].value, 20, "%s", kBassStyleNames[acid.style % kBassStyleCount]);
        snprintf(m.row[kAcidDensity].value, 20, "%d", acid.density);
        snprintf(m.row[kAcidSlide].value, 20, "%d", acid.slide);
        if (acid.notes == AcidNotes::Pick)
            snprintf(m.row[kAcidNotes].value, 20, "Pick (%d)", acid.pickedCount);
        else
            snprintf(m.row[kAcidNotes].value, 20, "In use");
        // the tracks: a number = listened to, "-" = a melodic track left out, "." = not melodic
        {
            char* v = m.row[kAcidTracks].value;
            int len = 0;
            const bool here = s_menuRow == kAcidTracks;
            for (int u = 0; u < 8 && len < 17; u++)
            {
                const bool can = harmonySource(current(), track, u, 0xFF);
                const char c = !can ? '.' : ((acid.sources & (1u << u)) ? (char)('1' + u) : '-');
                if (here && u == s_toolCol)
                    len += snprintf(v + len, 20 - len, "[%c]", c);
                else
                    len += snprintf(v + len, 20 - len, u ? " %c" : "%c", c);
            }
            if (acid.notes == AcidNotes::Pick)
                snprintf(v, 20, "(Pick: not used)");
        }
        snprintf(m.row[kAcidAccent].value, 20, "%d", acid.accent);
        snprintf(m.row[kAcidEnvelope].value, 20, "%d", acid.envelope);
        snprintf(m.row[kAcidApply].value, 20, "Middle");
        m.cursor = clampInt(s_menuRow, 0, kAcidRowCount - 1);
        m.accent = color::kInstrBtn;
        if (m.cursor == kAcidNotes)
            snprintf(m.hint, sizeof(m.hint), "+/-: In use / Pick   Middle: pick notes");
        else if (m.cursor == kAcidTracks)
            snprintf(m.hint, sizeof(m.hint), "Left/Right: track   +/- or Middle: listen to it or not");
        else if (m.cursor == kAcidApply)
            snprintf(m.hint, sizeof(m.hint), "Middle: generate (replaces this track's notes)");
        else if (m.cursor == kAcidStyle)
            snprintf(m.hint, sizeof(m.hint), "+/-: Acid Bounce Garage Jungle Hiphop House Dub");
        else
            snprintf(m.hint, sizeof(m.hint), "Up/Down: setting   +/-: change   7: OK");
        view.bar.text[6] = "OK";
        view.bar.fill[6] = color::kInstrBtn;
        view.bar.highlighted[6] = true;
    }
    else if (menu == Menu::Impro)
    {
        m.cols = 1;
        m.rows = kImproRowCount;
        snprintf(m.title, sizeof(m.title), "Impro  -  track %d", track + 1);
        static const char* const kLabels[kImproRowCount] = { "Style", "Notes", "Range", "Octave", "New take" };
        for (int r = 0; r < kImproRowCount; r++)
        {
            snprintf(m.row[r].label, sizeof(m.row[r].label), "%s", kLabels[r]);
            m.row[r].isAction = (r == kImproTake);
            m.row[r].value[0] = 0;
        }
        snprintf(m.row[kImproStyle].value, 20, "%s", impro::kStyleNames[improOpts.style % impro::kStyleCount]);
        snprintf(m.row[kImproDensity].value, 20, "%d", improOpts.density);
        snprintf(m.row[kImproRange].value, 20, "%d oct", improOpts.range);
        snprintf(m.row[kImproOctave].value, 20, "%+d", improOpts.octave);
        snprintf(m.row[kImproTake].value, 20, "Middle");
        m.cursor = clampInt(s_menuRow, 0, kImproRowCount - 1);
        m.accent = color::kFx2Btn;
        snprintf(m.hint, sizeof(m.hint), "Plays live. Middle: new take  7: Keep  8: Back");
        view.bar.text[5] = "Take";
        view.bar.fill[5] = color::kFx2Btn;
        view.bar.highlighted[5] = true;
        view.bar.text[6] = "Keep";
        view.bar.fill[6] = color::kNoteBtn;
        view.bar.highlighted[6] = true;
    }
    else if (menu == Menu::Arp)
    {
        TrackSettings s = getSettings(current(), track);
        m.cols = 1;
        m.rows = kArpRowCount;
        snprintf(m.title, sizeof(m.title), "Arp  -  track %d", track + 1);
        static const char* const kLabels[kArpRowCount] = { "Arp",    "Rate",        "Octaves",     "Gate",
                                                           "Go Ape", "Ape: rhythm", "Ape: gate", "Ape: notes" };
        for (int r = 0; r < kArpRowCount; r++)
        {
            snprintf(m.row[r].label, sizeof(m.row[r].label), "%s", kLabels[r]);
            m.row[r].isAction = (r == kArpRowGoApe);
        }
        snprintf(m.row[kArpRowMode].value, 20, "%s", kArpModeNames[s.arpMode]);
        snprintf(m.row[kArpRowRate].value, 20, "%s", kArpRateNames[s.arpRate]);
        snprintf(m.row[kArpRowOctaves].value, 20, "%d", s.arpOctaves);
        snprintf(m.row[kArpRowGate].value, 20, "%d%%", s.arpGate);
        snprintf(m.row[kArpRowGoApe].value, 20, "%s", (s.apeOn && s.apeSeed) ? "On  (Middle: new)" : "Middle: go");
        snprintf(m.row[kArpRowRhythm].value, 20, "%d", s.apeRhythm);
        snprintf(m.row[kArpRowApeGate].value, 20, "%d", s.apeGate);
        snprintf(m.row[kArpRowApeNotes].value, 20, "%d", s.apeNotes);
        m.cursor = clampInt(s_menuRow, 0, kArpRowCount - 1);
        m.accent = color::kFx1Btn;
        snprintf(m.hint, sizeof(m.hint), "Plays live. 7: Apply as notes  6: Keep arp  8: Back");
        view.bar.text[0] = "Go Ape";
        view.bar.fill[0] = color::kFx1Btn;
        view.bar.highlighted[0] = s.apeOn && s.apeSeed;
        view.bar.text[4] = (s.apeOn && s.apeSeed) ? "Ape off" : "";
        view.bar.text[5] = "Keep";
        view.bar.text[6] = "Apply";
        view.bar.fill[6] = color::kNoteBtn;
        view.bar.highlighted[6] = true;
    }
}

void cPianoRoll::menuMove(int dCol, int dRow)
{
    switch (menu)
    {
        case Menu::Quantize:
            if (dCol != 0)
            {
                if (s_menuRow >= 1)
                    s_toolCol = clampInt(s_toolCol + dCol, 0, s_menuRow == 2 ? 3 : 4);
                else
                    quantCol = clampInt(quantCol + dCol, 0, 1);
            }
            if (dRow != 0)
            {
                s_menuRow = clampInt(s_menuRow + dRow, -1, 2);
                if (s_menuRow == 2 && s_toolCol > 3)
                    s_toolCol = 3;
            }
            break;
        case Menu::Acid:
            s_menuRow = clampInt(s_menuRow + dRow, 0, kAcidRowCount - 1);
            if (s_menuRow == kAcidTracks)
            {
                // the track cursor: on a track the line can listen to
                const int dir = dCol < 0 ? -1 : 1;
                int u = clampInt(s_toolCol, 0, 7);
                if (dCol != 0 || !harmonySource(current(), track, u, 0xFF))
                    for (int k = 0; k < 8; k++)
                    {
                        const int next = (u + (dCol != 0 || k > 0 ? dir : 0) + 8) % 8;
                        u = next;
                        if (harmonySource(current(), track, u, 0xFF))
                            break;
                    }
                s_toolCol = u;
            }
            break;
        case Menu::Arp: s_menuRow = clampInt(s_menuRow + dRow, 0, kArpRowCount - 1); break;
        case Menu::Impro: s_menuRow = clampInt(s_menuRow + dRow, 0, kImproRowCount - 1); break;
        case Menu::Picker:
        {
            PickerView& pk = view.picker;
            pk.cursor = clampInt(pk.cursor + dCol + dRow * 12, 0, 127);
            auditionOn(track, (uint8_t)pk.cursor, (uint8_t)velocity);
            auditionOffAt = (uint32_t)s_clock + 200;
            break;
        }
        default: break;
    }
    refreshView();
}

void cPianoRoll::menuChange(int delta, bool big)
{
    if (menu == Menu::Quantize)
    {
        if (s_menuRow == 0)
            quantAmount[quantCol] = clampInt(quantAmount[quantCol] + delta * (big ? 5 : 1), 1, 10);
    }
    else if (menu == Menu::Acid)
    {
        int step = big ? 5 : 1;
        switch (s_menuRow)
        {
            case kAcidStyle: acid.style = (uint8_t)((acid.style + (delta > 0 ? 1 : -1) + kBassStyleCount) % kBassStyleCount); break;
            case kAcidDensity: acid.density = (uint8_t)clampInt(acid.density + delta * step, 1, 10); break;
            case kAcidSlide: acid.slide = (uint8_t)clampInt(acid.slide + delta * step, 0, 10); break;
            case kAcidNotes: acid.notes = delta > 0 ? AcidNotes::Pick : AcidNotes::InUse; break;
            case kAcidTracks:
                if (harmonySource(current(), track, s_toolCol, 0xFF))
                    acid.sources ^= (uint8_t)(1u << s_toolCol);
                break;
            case kAcidAccent: acid.accent = (uint8_t)clampInt(acid.accent + delta * step, 0, 10); break;
            case kAcidEnvelope: acid.envelope = (uint8_t)clampInt(acid.envelope + delta * step, 0, 10); break;
            default: break;
        }
    }
    else if (menu == Menu::Impro)
    {
        impro::Options& o = improOpts;
        switch (s_menuRow)
        {
            case kImproStyle: o.style = (uint8_t)((o.style + delta + impro::kStyleCount) % impro::kStyleCount); break;
            case kImproDensity: o.density = (uint8_t)clampInt(o.density + delta * (big ? 3 : 1), 1, 10); break;
            case kImproRange: o.range = (uint8_t)clampInt(o.range + delta, 1, 3); break;
            case kImproOctave: o.octave = (int8_t)clampInt(o.octave + delta, -2, 2); break;
            default: return;
        }
        improTake(false); // the same take, played the new way
    }
    else if (menu == Menu::Arp)
    {
        Sequencer::strPattern* p = current();
        TrackSettings s = getSettings(p, track);
        int step = big ? 10 : 5;
        switch (s_menuRow)
        {
            case kArpRowMode: s.arpMode = (uint8_t)clampInt(s.arpMode + delta, 1, kArpModeCount - 1); break;
            case kArpRowRate: s.arpRate = (uint8_t)clampInt(s.arpRate + delta, 0, kArpRateCount - 1); break;
            case kArpRowOctaves: s.arpOctaves = (uint8_t)clampInt(s.arpOctaves + delta, 1, 4); break;
            case kArpRowGate: s.arpGate = (uint8_t)clampInt(s.arpGate + delta * step, 10, 100); break;
            case kArpRowRhythm: s.apeRhythm = (uint8_t)clampInt(s.apeRhythm + delta * step, 0, 100); break;
            case kArpRowApeGate: s.apeGate = (uint8_t)clampInt(s.apeGate + delta * step, 0, 100); break;
            case kArpRowApeNotes: s.apeNotes = (uint8_t)clampInt(s.apeNotes + delta * step, 0, 100); break;
            default: return;
        }
        setSettings(p, track, s); // heard right away; Back restores the old settings
    }
    refreshView();
}

static uint32_t newSeed()
{
    uint32_t s = random32() ^ ((uint32_t)s_clock * 2654435761u);
    return s == 0 ? 1 : s;
}

void cPianoRoll::menuMiddle()
{
    if (menu == Menu::Quantize && s_menuRow >= 1)
    {
        const int tool = kToolGrid[s_menuRow - 1][clampInt(s_toolCol, 0, 4)];
        if (tool < 0)
            return;
        if (tool == kToolSelectAll)
            menu = Menu::None; // the d-pad moves the notes now
        utility(tool);
        return;
    }
    if (menu == Menu::Acid)
    {
        if (s_menuRow == kAcidTracks)
        {
            menuChange(1, false); // Middle switches the track too
            return;
        }
        if (s_menuRow == kAcidNotes)
        {
            // open the note picker on the notes picked so far
            memset(pickerMask, 0, sizeof(pickerMask));
            for (int i = 0; i < acid.pickedCount; i++)
                pickerMask[acid.picked[i] >> 3] |= (uint8_t)(1u << (acid.picked[i] & 7));
            view.picker.cursor = acid.pickedCount ? acid.picked[0] : getSettings(current(), track).baseNote - 24;
            view.picker.firstPitch = view.picker.cursor - view.picker.cursor % 12;
            menu = Menu::Picker;
            refreshView();
            return;
        }
        if (s_menuRow == kAcidApply)
        {
            if (acid.notes == AcidNotes::Pick && acid.pickedCount == 0)
            {
                mtPopups.show(0, "Pick some notes first (Notes row, Middle)", 2);
                return;
            }
            beginEdit(kEditTool);
            stopTrack(track);
            generateBassline(current(), track, acid);
            markChanged();
            menu = Menu::None;
            char text[40];
            snprintf(text, sizeof(text), "%s bassline generated", kBassStyleNames[acid.style % kBassStyleCount]);
            mtPopups.show(0, text, 1);
            refreshView();
        }
        return;
    }
    if (menu == Menu::Impro)
    {
        improTake(true); // Middle on any row: a new take
        return;
    }
    if (menu == Menu::Arp && s_menuRow == kArpRowGoApe)
    {
        Sequencer::strPattern* p = current();
        TrackSettings s = getSettings(p, track);
        s.apeOn = true;
        s.apeSeed = newSeed(); // a new random sequence every press
        setSettings(p, track, s);
        refreshView();
        return;
    }
    if (menu == Menu::Picker)
    {
        pickerToggle();
    }
}

void cPianoRoll::pickerToggle()
{
    int pitch = view.picker.cursor;
    uint8_t bit = (uint8_t)(1u << (pitch & 7));
    int count = 0;
    for (int b = 0; b < 16; b++)
        for (int k = 0; k < 8; k++)
            count += (pickerMask[b] >> k) & 1;
    if (pickerMask[pitch >> 3] & bit)
    {
        pickerMask[pitch >> 3] &= (uint8_t)~bit;
    }
    else if (count < (int)sizeof(acid.picked))
    {
        pickerMask[pitch >> 3] |= bit;
        auditionOn(track, (uint8_t)pitch, (uint8_t)velocity);
        auditionOffAt = (uint32_t)s_clock + 300;
    }
    else
    {
        mtPopups.show(0, "24 notes at most", 1);
    }
    refreshView();
}

void cPianoRoll::menuTopButton(int button)
{
    if (button == 7)
    {
        // Back: leave without applying
        if (menu == Menu::Picker)
        {
            menu = Menu::Acid;
            refreshView();
            return;
        }
        closeMenu(false);
        return;
    }

    switch (menu)
    {
        case Menu::Picker:
            if (button == 6)
            {
                acid.pickedCount = 0;
                for (int pitch = 0; pitch < 128 && acid.pickedCount < sizeof(acid.picked); pitch++)
                    if (pickerMask[pitch >> 3] & (1u << (pitch & 7)))
                        acid.picked[acid.pickedCount++] = (uint8_t)pitch;
                acid.notes = AcidNotes::Pick;
                menu = Menu::Acid;
                refreshView();
            }
            break;
        case Menu::Quantize:
            if (button == 6)
            {
                beginEdit(kEditTool);
                if (quantCol == 0)
                    quantizeTrack(current(), track, quantAmount[0]);
                else
                    humanizeTrack(current(), track, quantAmount[1]);
                markChanged();
                mtPopups.show(0, quantCol == 0 ? "Quantized" : "Humanized", 1);
                closeMenu(false);
            }
            break;
        case Menu::Arp:
            if (button == 0)
            {
                s_menuRow = kArpRowGoApe;
                menuMiddle();
            }
            else if (button == 4)
            {
                Sequencer::strPattern* p = current();
                TrackSettings s = getSettings(p, track);
                s.apeOn = false;
                setSettings(p, track, s);
                refreshView();
            }
            else if (button == 5)
            {
                // keep the live arp as it is, without turning it into notes
                TrackSettings chosen = getSettings(current(), track);
                setSettings(current(), track, arpBackup);
                beginEdit(kEditTool);
                setSettings(current(), track, chosen);
                markChanged();
                menu = Menu::None;
                refreshView();
            }
            else if (button == 6)
            {
                closeMenu(true);
            }
            break;
        case Menu::Impro:
            if (button == 5)
                improTake(true);
            else if (button == 6)
                closeMenu(true);
            break;
        case Menu::Acid:
            if (button == 6)
            {
                // OK: generate (as the Apply row does), wherever the cursor is
                s_menuRow = kAcidApply;
                menuMiddle();
            }
            break;
        default: break;
    }
}


// ---------------------------------------------------------------------------
// Impro (Shift + FX2): a line over the track's chords. The take is the selected notes: a new take
// or a changed setting takes them out and writes the next. Its buffers: the free end of the sample
// memory (nothing loads while the menu is open).
void cPianoRoll::improDrop()
{
    Sequencer::strPattern* p = current();
    for (int i = noteCount(p, track) - 1; i >= 0; i--)
        if (getNote(p, track, i).flags & kNoteFlagSelected)
            removeNote(p, track, i);
}

void cPianoRoll::improTake(bool fresh)
{
    constexpr int kHarmonyMax = 256, kOutMax = 256;
    const uint32_t used = mtProject.used_memory + 64 * 1024;
    if (used + (kHarmonyMax + kOutMax) * sizeof(Note) + 64 >= EDIT_BUFF_OFFSET)
    {
        mtPopups.show(0, "Impro: the sample memory is full", 2);
        return;
    }
    uintptr_t a = reinterpret_cast<uintptr_t>(reinterpret_cast<uint8_t*>(externalRamSampleMemory) + used);
    a = (a + 7u) & ~(uintptr_t)7u;
    Note* harmony = reinterpret_cast<Note*>(a);
    Note* line = harmony + kHarmonyMax;

    if (fresh)
        improSeed = newSeed();
    Sequencer::strPattern* p = current();
    stopTrack(track);
    improDrop();
    // the chords: this track's notes, or (none) the other melodic tracks'
    int hn = 0;
    for (int i = 0, n = noteCount(p, track); i < n && hn < kHarmonyMax; i++)
        harmony[hn++] = getNote(p, track, i);
    if (hn == 0)
        for (int t = 0; t < 8; t++)
            if (t != track && isMelodic(p, t))
                for (int i = 0, n = noteCount(p, t); i < n && hn < kHarmonyMax; i++)
                    harmony[hn++] = getNote(p, t, i);
    const int room = kMaxNotes - noteCount(p, track);
    const int n = impro::improvise(harmony, hn, trackSteps(p, track), improOpts, improSeed, line,
                                   room < kOutMax ? room : kOutMax);
    int added = 0;
    for (int i = 0; i < n; i++)
    {
        Note x = line[i];
        x.flags |= kNoteFlagSelected;
        if (addNote(p, track, x) < 0)
            break;
        added++;
    }
    markChanged();
    if (added == 0)
        mtPopups.show(0, "Impro: no room for more notes on this track", 2);
    refreshView();
}

// ---------------------------------------------------------------------------
// button handlers

static bool pressOrRepeat(uint8_t s)
{
    return s == buttonPress || s == buttonHold;
}

static bool inMenu()
{
    return PR->menu != cPianoRoll::Menu::None;
}

// a whistle take is being recorded: most buttons wait
static bool taking()
{
    return PR->whistle == cPianoRoll::Whistle::Taking;
}

static void functPlay(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (taking())
    {
        // stop: the take ends with what was whistled so far
        sequencer.stop();
        return;
    }
    if (sequencer.getSeqState() == Sequencer::SEQ_STATE_STOP && !sequencer.isCountingIn())
    {
        // armed: the count-in, also with Shift toggled (chords are recorded from the Shift view)
        if (shiftActive() && !inMenu() && !g_recArmed)
            sequencer.playSong();
        else
            playFromStop();
    }
    else
    {
        PR->releaseAllButtons();
        sequencer.stop();
        setRecArmed(false); // stopping ends live recording
    }
    PR->refreshView();
}

static void functRec(uint8_t state)
{
    if (inMenu())
        return;
    if (taking())
        return;
    if (state == buttonRelease && PR->whistle == cPianoRoll::Whistle::Preview)
        PR->keepIfPreview(); // a tap (live rec) keeps the take; held 1 s: again (update)
    RecAction a = recButton(state);
    if (a == RecAction::Undo)
    {
        PR->releaseAllButtons();
        PR->mode = cPianoRoll::Mode::Idle;
        undoEdit();
    }
    if (a != RecAction::None)
        PR->refreshView();
}

static void functUp(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (PR->autoMode)
    {
        if (PR->autoPicking())
            PR->autoPickMove(-1);
        else
            PR->autoLane(-1);
        return;
    }
    if (inMenu())
        PR->menuMove(0, PR->menu == cPianoRoll::Menu::Picker ? 1 : -1);
    else if (!PR->retuneHeld(1))
        PR->pressUp();
}
static void functDown(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (PR->autoMode)
    {
        if (PR->autoPicking())
            PR->autoPickMove(1);
        else
            PR->autoLane(1);
        return;
    }
    if (inMenu())
        PR->menuMove(0, PR->menu == cPianoRoll::Menu::Picker ? -1 : 1);
    else if (!PR->retuneHeld(-1))
        PR->pressDown();
}
static void functLeft(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (PR->autoMode)
    {
        if (!PR->autoPicking())
            PR->autoMove(-1);
        return;
    }
    if (inMenu())
        PR->menuMove(-1, 0);
    else
        PR->pressLeft();
}
static void functRight(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (PR->autoMode)
    {
        if (!PR->autoPicking())
            PR->autoMove(1);
        return;
    }
    if (inMenu())
        PR->menuMove(1, 0);
    else
        PR->pressRight();
}

static void functMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (taking())
        return;
    if (PR->autoMode)
    {
        if (state == buttonPress)
        {
            if (PR->autoPicking())
                PR->autoPick();
            else
                PR->autoMiddle();
        }
        return;
    }
    if (PR->whistle == cPianoRoll::Whistle::Preview && !inMenu())
    {
        if (state == buttonPress)
            PR->keepWhistle();
        return;
    }
    if (inMenu())
    {
        if (state == buttonPress)
            PR->menuMiddle();
        return;
    }
    if (state == buttonPress)
    {
        if (shiftActive())
        {
            PR->autoAudition = !PR->autoAudition;
            mtPopups.show(0, PR->autoAudition ? "Auto audition ON" : "Auto audition OFF", 1);
            PR->refreshView();
            return;
        }
        PR->auditionOffAt = 0;
        if (PR->assignSliceToHeld())
            return;
        PR->pressMiddle();
    }
    else if (state == buttonRelease)
    {
        bool anyHeld = false;
        for (int i = 0; i < 8; i++)
            anyHeld = anyHeld || PR->held[i];
        if (!anyHeld && PR->auditionOffAt == 0)
            auditionOff(PR->track);
    }
}

static void functDelete(uint8_t state)
{
    if (state != buttonPress || inMenu())
        return;
    if (PR->autoMode)
    {
        if (!PR->autoPicking())
            PR->autoDelete();
        return;
    }
    if (taking())
    {
        whistlerec::cancel(); // no take
        sequencer.stop();
        PR->whistle = cPianoRoll::Whistle::None;
        mtPopups.show(0, "Whistle take cancelled", 1);
        PR->refreshView();
        return;
    }
    if (PR->whistle == cPianoRoll::Whistle::Preview)
    {
        PR->dropWhistle();
        return;
    }
    PR->pressDelete();
}

static void functInsert(uint8_t state)
{
    if (state != buttonPress || inMenu() || taking() || PR->autoMode)
        return;
    if (PR->whistle == cPianoRoll::Whistle::Preview && !shiftActive())
    {
        PR->wSlides = !PR->wSlides; // the take's glides as slides, or not
        PR->applyWhistle();
        return;
    }
    PR->keepIfPreview();
    if (shiftActive())
        PR->toggleSlide();
    else
        PR->pressInsert();
}

static void functShift(uint8_t state)
{
    if (shiftButton(state))
        PR->toggleShift();
}

static void functEncoder(int16_t value)
{
    // the Mini's big +/- send +/-10, the small ones +/-1
    bool big = value >= 10 || value <= -10;
    int dir = value > 0 ? 1 : -1;
    if (taking())
        return;
    if (PR->autoMode)
    {
        if (PR->autoPicking())
            PR->autoPickMove(dir * (big ? 3 * kAutoPickRows : kAutoPickRows));
        else
            PR->autoChange(dir, big);
        return;
    }
    if (PR->whistle == cPianoRoll::Whistle::Preview && !PR->paramHeld && !big)
        PR->keepIfPreview(); // note length: an edit
    if (inMenu())
    {
        PR->menuChange(dir, big);
        return;
    }
    if (PR->retuneHeld(big ? dir * 12 : dir))
        return; // a held top button: its note (big: an octave)
    if (PR->paramHeld)
        PR->changeParam(value); // the held coloured button's value
    else if (big && PR->selectionCount() > 0)
        PR->changeLengthBars(dir); // notes selected: big +/- = their length in bars
    else if (big)
        PR->changeZoom(-dir); // big + = zoom in (fewer squares), big - = zoom out
    else
        PR->changeLength(dir); // small +/-: note length
}

static void functTopRow(uint8_t button, uint8_t state)
{
    int idx = button - interfaceButton0;
    if (topRowBounce(idx, state))
        return; // the contact bouncing as the button is let go
    if (taking())
        return;
    if (PR->autoMode)
    {
        if (state == buttonPress)
            PR->autoTop(idx);
        return;
    }
    if (state == buttonPress)
        PR->keepIfPreview();
    if (inMenu())
    {
        if (state == buttonPress)
            PR->menuTopButton(idx);
        return;
    }
    if (state == buttonPress)
        PR->topButton(idx, true);
    else if (state == buttonRelease)
        PR->topButton(idx, false);
}

static void functParamButton(uint8_t button, uint8_t state)
{
    // the coloured buttons work while held: hold one + press +/- to change it
    if (state == buttonRelease)
    {
        if (PR->paramHeld)
        {
            PR->paramHeld = false;
            PR->refreshView();
        }
        return;
    }
    if (state != buttonPress || inMenu() || taking() || PR->autoMode)
        return;
    if (shiftActive())
    {
        PR->keepIfPreview();
        if (button == interfaceButtonNote)
            PR->openMenu(cPianoRoll::Menu::Quantize);
        else if (button == interfaceButtonInstr)
            PR->openMenu(cPianoRoll::Menu::Acid);
        else if (button == physFx1Button())
            PR->openMenu(cPianoRoll::Menu::Arp);
        else if (button == physFx2Button() && !PR->padsMode())
            PR->openMenu(cPianoRoll::Menu::Impro);
        return;
    }
    if (button == interfaceButtonNote)
        PR->param = cPianoRoll::kParamProb;
    else if (button == interfaceButtonInstr)
        PR->param = cPianoRoll::kParamVelocity;
    else if (button == physFx1Button())
        PR->param = cPianoRoll::kParamNudge;
    else if (button == physFx2Button())
        PR->param = cPianoRoll::kParamInversion;
    else
        return;
    PR->paramHeld = true;
    PR->refreshView();
}

static void functPattern(uint8_t state)
{
    if (state != buttonPress)
        return;
    int t = PR->track;
    mtInterface.deactivateModule(PR);
    mtInterface.activateModule(&gibgobHome, homeOptions(t));
}

static void functSwitchModule(uint8_t button)
{
    PR->eventFunct(eventSwitchModule, PR, &button, 0);
}

static void functMenu(uint8_t state)
{
    if (taking())
        return; // a whistle take: no menu
    if (state == buttonPress && !inMenu() && !mtMenuPopup.isPopupVisible() && (shiftActive() || PR->view.help.active))
    {
        // the automation view has its own list
        PR->view.help.lines = PR->autoMode ? kHelpAutomation : kHelpPianoRoll;
        PR->view.help.count = PR->autoMode ? (int)(sizeof(kHelpAutomation) / sizeof(kHelpAutomation[0]))
                                           : (int)(sizeof(kHelpPianoRoll) / sizeof(kHelpPianoRoll[0]));
        toggleHelp(PR->view.help, PR->ip);
        PR->refreshView();
        return;
    }
    if (PR->view.help.active)
        return;
    if (mtMenuPopup.isPopupVisible() || inMenu())
    {
        // the menu is open (or a piano roll menu): Menu works as it always does
        PR->menuDown = false;
        if (state == buttonPress)
            mtMenuPopup.showModulePopup(PR);
        else if (state == buttonRelease)
            mtMenuPopup.hideModulePopup(PR);
        return;
    }
    // a tap opens the menu (on release); held 0.5 s it switches the automation view (update)
    if (state == buttonPress)
    {
        PR->menuDown = true;
        PR->menuHoldDone = false;
        PR->menuDownAt = (uint32_t)s_clock;
    }
    else if (state == buttonRelease)
    {
        const bool tap = PR->menuDown && !PR->menuHoldDone;
        PR->menuDown = false;
        if (tap)
        {
            mtMenuPopup.showModulePopup(PR);
            mtMenuPopup.hideModulePopup(PR);
        }
    }
}

static void functCopy(uint8_t state)
{
    if (state == buttonPress && !inMenu() && !taking() && !PR->autoMode)
    {
        PR->keepIfPreview();
        PR->copyOrPaste();
    }
}

static void functParams(uint8_t state)
{
    if (state == buttonPress && !inMenu())
        openSoundParameters(PR, PR->track);
}
