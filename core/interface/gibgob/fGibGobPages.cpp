// GibGob OS - settings pages: track settings and the chord palette
// Every shortcut is listed in gibgobHelp.h (Shift + Menu shows them).

#include "gibgob/gibgobPages.h"

#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "fileBrowser/GlobalFileBrowser.h"
#include "fileManager.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/gibgobChords.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobSample.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobLibrary.h"
#include "gibgob/gibgobUi.h"
#include "gibgob/pianoRoll.h"
#include "instrumentEditor/instrumentEditor.h"
#include "gibgob/gibgobChordList.h"
#include "mtAudioEngine.h"
#include "gibgob/TrackKind.h"
#include "gibgob/perc/PercDevice.h"
#include "mtStructs.h"

#include "cr_section_macros.h"

#include <new>
#include <stdio.h>
#include <string.h>

cGibGobPages gibgobPages;
static cGibGobPages* GP = &gibgobPages;
static elapsedMillis s_clock;
static uint32_t s_auditionOffAt = 0;
// after dark: the top button whose note is being recorded (reset in start())
__NOINIT(EXTERNAL_RAM) static int8_t s_nightRecorded;
__NOINIT(EXTERNAL_RAM) static uint8_t s_nightNote;
// the Chord Canopy's chord list (Insert)
static bool s_listOpen = false;
static int s_listIndex = 0;
static int s_listKey = 0;

// a sample import started from the track page
static bool s_importPending = false;
static bool s_inputsBlocked = false;
static int s_importTrack = 0;
static int s_importSlot = 0;

// what the library asked for when it handed back to this page
static std::string s_queuedImport;
static bool s_queuedFolders = false;

static void importFile(const std::string& fullPath);

using namespace gibgob;

// the track settings' tiles, in screen order (2 columns: left, right)
enum TrackRow
{
    kRowName = 0,
    kRowType,
    kRowSound,
    kRowEdit, // the track's sound page (button 2)
    kRowBaseNote,
    kRowLength,
    kRowVolume,
    kRowMute,
    kTrackRowCount
};
static constexpr int kTrackNameMax = 12;

// renaming with the on-screen keyboard
static bool s_naming = false;
static void startNaming();
static void finishNaming(bool save);
static void setNamingFunct();

enum EditKind
{
    kEditType = 40,
    kEditSound,
    kEditBase,
    kEditLength,
    kEditPalette,
    kEditRecord,
};

static char s_barText[8][16];

// the Chord Canopy (the chord page): one chord at a time, then how it is played
enum CanopyField : uint8_t
{
    kFieldRoot = 0,
    kFieldType,
    kFieldInversion,
    kFieldVoicing,
    kFieldStrumSpeed,
    kFieldStrumDir,
    kFieldArpMode,
    kFieldArpRate,
    kFieldArpOctaves,
    kFieldArpGate,
    kFieldHumTime,
    kFieldHumVel,
};
static const char* const kStrumDirNames[kStrumDirCount] = { "Up", "Down", "Alt" };
static const char* const kFeelNames[kFeelModeCount] = { "Chord", "Strum", "Arp", "Human" };
static const uint32_t kFeelColors[kFeelModeCount] = { color::kNoteBtn, color::kInstrBtn, color::kFx1Btn, color::kFx2Btn };

// the values shown for a way of playing: the chord's four, then the mode's
static int canopyFields(int mode, uint8_t* ids)
{
    int n = 0;
    ids[n++] = kFieldRoot;
    ids[n++] = kFieldType;
    ids[n++] = kFieldInversion;
    ids[n++] = kFieldVoicing;
    if (mode == kFeelStrum)
    {
        ids[n++] = kFieldStrumSpeed;
        ids[n++] = kFieldStrumDir;
    }
    else if (mode == kFeelArp)
    {
        ids[n++] = kFieldArpMode;
        ids[n++] = kFieldArpRate;
        ids[n++] = kFieldArpOctaves;
        ids[n++] = kFieldArpGate;
    }
    else if (mode == kFeelHuman)
    {
        ids[n++] = kFieldHumTime;
        ids[n++] = kFieldHumVel;
    }
    return n;
}

// the page's picture data lives in external RAM (the fast RAM is full)
alignas(CanopyView) __NOINIT(EXTERNAL_RAM) static uint8_t s_canopyMem[sizeof(CanopyView)];
static CanopyView* s_canopy = nullptr;
__NOINIT(EXTERNAL_RAM) alignas(8) static uint8_t s_cardMem[sizeof(TrackCardView)];
static TrackCardView* s_card = nullptr;
static TrackCardView& card()
{
    if (s_card == nullptr)
        s_card = new (s_cardMem) TrackCardView();
    return *s_card;
}

static void setTile(TrackCardView::Tile& t, const char* label, const char* value, const char* hint, int fill, bool action)
{
    snprintf(t.label, sizeof(t.label), "%s", label);
    snprintf(t.value, sizeof(t.value), "%s", value);
    snprintf(t.hint, sizeof(t.hint), "%s", hint);
    t.fill = (int8_t)fill;
    t.action = action;
}

static CanopyView& canopy()
{
    if (s_canopy == nullptr)
        s_canopy = new (s_canopyMem) CanopyView();
    return *s_canopy;
}

static void functColour(uint8_t button, uint8_t state);

static void functPlay(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functMiddle(uint8_t state);
static void functShift(uint8_t state);
static void functTopRow(uint8_t button, uint8_t state);
static void functEncoder(int16_t value);
static void functInsert(uint8_t state);
static void functPattern(uint8_t state);
static void functParams(uint8_t state);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);

static int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void markChanged()
{
    newFileManager.setActualPatternStructChanged();
}

static bool soundUsable(int instr)
{
    if (isSampleInstrument(instr))
        return mtProject.instrument[instr].isActive == 1;
    return isSynthInstrument(instr);
}

static void auditionBriefly(int track, const uint8_t* notes, int count)
{
    auditionChord(track, notes, count, 100);
    s_auditionOffAt = (uint32_t)s_clock + 350;
}

// the track's synth plays a whole chord from one note (Harmonkey): its canopy is the one after dark
static bool nightCanopy(int track)
{
    return g_chordSynth != nullptr && g_chordSynth(getSound(current(), track)) == kChordSynthLocks;
}

// a chord on the canopy page, briefly: after dark one note carries it (the synth's oscillators play it)
static void canopyAudition(int track, const uint8_t* notes, int count)
{
    if (count > 1 && nightCanopy(track))
    {
        auditionLocked(track, notes, count, 100);
        s_auditionOffAt = (uint32_t)s_clock + 350;
        return;
    }
    auditionBriefly(track, notes, count);
}

// ---------------------------------------------------------------------------
void cGibGobPages::initDisplayControls()
{
    strControlProperties prop;
    prop.x = 0;
    prop.y = kScreenTop;
    prop.w = kScreenW;
    prop.h = kScreenH;
    prop.style = controlStyleShow;
    prop.data = &view;
    table = display.createControl<TableControl>(&prop);
}

void cGibGobPages::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    view.help.active = false;
    s_nightRecorded = -1;
    page = ((options >> 8) & 0xF) == kPagePalette ? kPagePalette : kPageTrack;
    uint32_t o = (options >> 4) & 0xF;
    origin = o == kFromPianoRoll          ? kFromPianoRoll
             : o == kFromInstrumentEditor ? kFromInstrumentEditor
             : o == kFromDrums            ? kFromDrums
             : o == kFromSample           ? kFromSample
                                          : kFromHome;
    track = (int)(options & 7);
    row = 0;
    col = page == kPagePalette ? 0 : 1;
    auditioning = false;
    s_auditionOffAt = 0;

    songTimer.hide();
    snprintf(titleText, sizeof(titleText), page != kPagePalette ? "Track settings"
                                           : (nightCanopy(track) ? "Chord Canopy after dark" : "Chord Canopy"));
    titleBar->show();
    titleBar->setTitle(titleText);

    setDefaultScreenFunct();
    refresh();
    display.synchronizeRefresh();
}

void cGibGobPages::stop()
{
    if (s_naming)
    {
        keyboardManager.deactivateKeyboard();
        s_naming = false;
    }
    for (int b = 0; b < 8; b++)
        chordRelease(track, b); // a chord still held stops
    auditionOff(track);
    auditioning = false;
    s_auditionOffAt = 0;
    s_listOpen = false;
    moduleRefresh = 0;
}

void cGibGobPages::setDefaultScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();

    ip->setButtonObj(interfaceButtonPlay, functPlay);
    ip->setButtonObj(interfaceButtonUp, functUp);
    ip->setButtonObj(interfaceButtonDown, functDown);
    ip->setButtonObj(interfaceButtonLeft, functLeft);
    ip->setButtonObj(interfaceButtonRight, functRight);
    ip->setButtonObj(interfaceButtonMiniMiddle, functMiddle);
    ip->setButtonObj(interfaceButtonShift, functShift);
    ip->setButtonObj(interfaceButtonMiniMenu, functMenu);

    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, functTopRow);

    ip->setButtonObj(interfaceButtonPattern, functPattern);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonParams, functParams);

    ip->setPotObj(interfacePot0, functEncoder, false);

    // the Chord Canopy: Note / Instr / FX1 / FX2 choose how chords are played
    if (page == kPagePalette)
    {
        ip->setButtonObj(interfaceButtonNote, functColour);
        ip->setButtonObj(interfaceButtonInstr, functColour);
        ip->setButtonObj(physFx1Button(), functColour);
        ip->setButtonObj(physFx2Button(), functColour);
        ip->setButtonObj(interfaceButtonInsert, functInsert); // the chord list
    }
}

void cGibGobPages::setFeelMode(int mode)
{
    Sequencer::strPattern* p = current();
    TrackSettings s = getSettings(p, track);
    if (s.feel.mode == mode)
        return;
    for (int b = 0; b < 8; b++)
        chordRelease(track, b); // a held chord stops; the next one plays the new way
    s.feel.mode = (uint8_t)mode;
    if (mode == kFeelHuman && s.feel.humTime == 0 && s.feel.humVel == 0)
    {
        s.feel.humTime = 2; // something to hear straight away
        s.feel.humVel = 2;
    }
    beginEdit(kEditPalette);
    setSettings(p, track, s);
    markChanged();
    uint8_t ids[CanopyView::kMaxFields];
    const int n = canopyFields(mode, ids);
    col = mode == kFeelChord ? clampInt(col, 0, 3) : (n > 4 ? 4 : n - 1); // onto the mode's first value
    refresh();
}

static void functColour(uint8_t button, uint8_t state)
{
    if (state != buttonPress || GP->page != cGibGobPages::kPagePalette || GP->view.help.active)
        return;
    if (nightCanopy(GP->track))
        return; // after dark: one note plays the chord, no strum / arp / humanize
    if (button == interfaceButtonNote)
        GP->setFeelMode(kFeelChord);
    else if (button == interfaceButtonInstr)
        GP->setFeelMode(kFeelStrum);
    else if (button == physFx1Button())
        GP->setFeelMode(kFeelArp);
    else if (button == physFx2Button())
        GP->setFeelMode(kFeelHuman);
}

void cGibGobPages::switchPage(Page newPage)
{
    auditionOff(track);
    s_listOpen = false;
    page = newPage;
    row = 0;
    col = page == kPagePalette ? 0 : 1;
    setDefaultScreenFunct();
    refresh();
}

// ---------------------------------------------------------------------------
void cGibGobPages::refresh()
{
    const Sequencer::strPattern* p = current();
    view.shift = shiftActive();
    view.mode[0] = 0;
    if (page == kPagePalette)
    {
        view.help.title = "Chord Canopy - shortcuts";
        view.help.lines = kHelpPalette;
        view.help.count = (int)(sizeof(kHelpPalette) / sizeof(kHelpPalette[0]));
    }
    else
    {
        view.help.title = "Track settings - shortcuts";
        view.help.lines = kHelpTrackPage;
        view.help.count = (int)(sizeof(kHelpTrackPage) / sizeof(kHelpTrackPage[0]));
    }

    if (page == kPageTrack)
    {
        view.canopy = nullptr;
        TrackCardView& c = card();
        view.card = &c;
        const TrackSettings s = getSettings(p, track);
        const TrackKind kind = trackKind(p, track);
        const bool bongo = kind == TrackKind::Bongo;
        row = clampInt(row, 0, kTrackRowCount - 1);
        c.cursor = row;
        c.track = track;
        trackDisplayName(track, c.name, sizeof(c.name));
        snprintf(c.kind, sizeof(c.kind), "%s", kTrackKindNames[(int)kind]);
        c.color = kind == TrackKind::Drum      ? color::kDrum
                  : kind == TrackKind::Bongo   ? color::kBongo
                  : kind == TrackKind::Slice   ? color::kSlice
                  : kind == TrackKind::Stretch ? color::kStretch
                                               : color::kMelodic;
        c.muted = mtProject.values.trackMute[track] != 0;
        char name[24];
        if (bongo)
            snprintf(name, sizeof(name), "%s", perc::sound(track).name);
        else
            gibgobSoundName(getSound(p, track), name, sizeof(name));
        char v[24];
        setTile(c.tiles[kRowName], "Name", c.name, "Middle: rename", -1, true);
        setTile(c.tiles[kRowType], "Track type", c.kind, "+/-: Drum, BONOBONGO, Slice, Stretch, Melodic", -1, false);
        setTile(c.tiles[kRowSound], bongo ? "Drum synth" : "Sound", name,
                bongo ? "Middle: its sound" : "+/-: the next one   Middle: the library", -1, true);
        setTile(c.tiles[kRowEdit], "Edit the sound", bongo ? "BONOBONGO" : (isSampleInstrument(getSound(p, track)) ? "Sample overview" : "Synth"),
                "Middle (or button 2): open it", -1, true);
        setTile(c.tiles[kRowBaseNote], "Base note", mtNotes[s.baseNote], "+/-: a note   big +/-: an octave", -1, false);
        snprintf(v, sizeof(v), "%d steps", trackSteps(p, track));
        setTile(c.tiles[kRowLength], "Length", v, "+/-: a step   big +/-: 16, 32, 48, 64, 128",
                trackSteps(p, track) * 100 / kMaxTrackSteps, false);
        snprintf(v, sizeof(v), "%d", mtProject.values.trackVolume[track]);
        setTile(c.tiles[kRowVolume], "Track volume", v, "+/-: 1   big +/-: 10", mtProject.values.trackVolume[track], false);
        setTile(c.tiles[kRowMute], "Mute", c.muted ? "Muted" : "Playing", "+/- or Middle: mute / unmute", -1, false);

        if (s_importPending)
        {
            snprintf(view.mode, sizeof(view.mode), "LOADING");
            view.modeColor = color::kInstrBtn;
        }
        snprintf(view.title, sizeof(view.title), "%s", c.tiles[row].hint);
        if (s_naming)
        {
            snprintf(view.title, sizeof(view.title), "Rename track %d", track + 1);
            static const char* const kKeys[8] = { "Enter", "", "", "", "", "", "Cancel", "Save" };
            for (int i = 0; i < 8; i++)
            {
                view.bar.text[i] = kKeys[i];
                view.bar.fill[i] = 0;
                view.bar.highlighted[i] = false;
            }
            view.keyboard = true;
            display.refreshControl(table);
            return;
        }
        view.keyboard = false;

        // bottom bar: the 8 tracks
        for (int i = 0; i < 8; i++)
        {
            trackDisplayName(i, s_barText[i], 11);
            view.bar.text[i] = s_barText[i];
            const TrackKind k = trackKind(p, i);
            view.bar.fill[i] = k == TrackKind::Drum      ? color::kDrum
                               : k == TrackKind::Bongo   ? color::kBongo
                               : k == TrackKind::Slice   ? color::kSlice
                               : k == TrackKind::Stretch ? color::kStretch
                                                         : color::kMelodic;
            view.bar.highlighted[i] = (i == track);
        }
    }
    else
    {
        // the Chord Canopy: the chord of top `row` in the piano roll
        CanopyView& v = canopy();
        view.canopy = &v;
        view.card = nullptr;
        const TrackSettings s = getSettings(p, track);
        const ChordFeel& f = s.feel;
        row = clampInt(row, 0, 7);
        uint8_t ids[CanopyView::kMaxFields];
        const bool night = nightCanopy(track);
        v.night = night;
        // after dark there is no strum / arp / humanize: one note plays the chord
        v.fieldCount = canopyFields(night ? (int)kFeelChord : f.mode, ids);
        col = clampInt(col, 0, v.fieldCount - 1);
        v.cursor = col;
        v.mode = night ? (int)kFeelChord : f.mode;
        v.shift = view.shift;
        v.chordIndex = row;

        const PaletteChord c = getPaletteChord(p, row);
        paletteChordName(c, v.chordName, sizeof(v.chordName));
        v.noteCount = buildPaletteChord(c, v.notes, CanopyView::kMaxNotes);
        v.soundingCount = auditionSounding(track, v.sounding, CanopyView::kMaxNotes);
        if (night)
            snprintf(v.title, sizeof(v.title), s_listOpen ? "Track %d after dark  Insert: close" : "Track %d after dark  Insert: list",
                     track + 1);
        else
            snprintf(v.title, sizeof(v.title), s_listOpen ? "Track %d   Insert: close the list" : "Track %d   Insert: Chord list",
                     track + 1);
        v.listOpen = s_listOpen;
        if (s_listOpen)
        {
            static const char* const kKeys[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
            const int total = chordListTotal();
            v.listCount = total;
            s_listIndex = clampInt(s_listIndex, 0, total - 1);
            v.listIndex = s_listIndex;
            snprintf(v.listKey, sizeof(v.listKey), "%s", kKeys[s_listKey % 12]);
            // a window of rows around the highlighted one
            const int rows = CanopyView::kListRows;
            int first = clampInt(s_listIndex - rows / 2, 0, total > rows ? total - rows : 0);
            v.listShown = 0;
            for (int i = first; i < total && v.listShown < rows; i++)
            {
                CanopyView::ListRow& r = v.listRows[v.listShown];
                chordListRow(i, s_listKey, r.style, r.name, sizeof(r.name), r.chords, sizeof(r.chords));
                if (i == s_listIndex)
                    v.listCursor = v.listShown;
                v.listShown++;
            }
        }

        // the four ways of playing on the coloured buttons
        for (int m = 0; m < kFeelModeCount; m++)
        {
            snprintf(v.params[m].label, sizeof(v.params[m].label), "%s", kFeelNames[m]);
            v.params[m].color = kFeelColors[m];
        }
        snprintf(v.params[kFeelChord].value, sizeof(v.params[0].value), "all");
        snprintf(v.params[kFeelStrum].value, sizeof(v.params[0].value), "%d", f.strum);
        snprintf(v.params[kFeelArp].value, sizeof(v.params[0].value), "%s", kArpRateNames[clampInt(s.arpRate, 0, kArpRateCount - 1)]);
        snprintf(v.params[kFeelHuman].value, sizeof(v.params[0].value), "%d/%d", f.humTime, f.humVel);
        if (night)
        {
            // after dark the coloured buttons have nothing to choose: what one note does instead
            static const char* const kNightLabels[4] = { "One note", "Voices", "Oscs", "List" };
            for (int m = 0; m < 4; m++)
                snprintf(v.params[m].label, sizeof(v.params[m].label), "%s", kNightLabels[m]);
            snprintf(v.params[0].value, sizeof(v.params[0].value), "chord");
            snprintf(v.params[1].value, sizeof(v.params[0].value), "1");
            snprintf(v.params[2].value, sizeof(v.params[0].value), "%d", v.noteCount);
            snprintf(v.params[3].value, sizeof(v.params[0].value), "Insert");
        }

        for (int i = 0; i < v.fieldCount; i++)
        {
            CanopyView::Field& fd = v.fields[i];
            fd.meter = 0;
            fd.meterMax = 0;
            fd.color = i < 4 ? (night ? 0xEFFF7A : 0xFFC83A) : kFeelColors[f.mode];
            const int n = chordNoteCount(c.type, c.voicing) > 0 ? chordNoteCount(c.type, c.voicing) : 1;
            const bool j6 = isJ6ChordType(c.type);
            switch (ids[i])
            {
                case kFieldRoot: snprintf(fd.label, 10, "Root"); snprintf(fd.value, 12, "%s", mtNotes[c.root]); break;
                case kFieldType: snprintf(fd.label, 10, "Type"); paletteChordLabel(c, fd.value, 12); break;
                case kFieldInversion: snprintf(fd.label, 10, "Inversion"); snprintf(fd.value, 12, "%d", c.inversion % n); break;
                case kFieldVoicing:
                    snprintf(fd.label, 10, "Voicing");
                    if (j6)
                        snprintf(fd.value, 12, "J-6 %d", c.type - kChordJ6Base + 1);
                    else
                        snprintf(fd.value, 12, "%s", kVoicingNames[c.voicing < kVoicingCount ? c.voicing : 0]);
                    break;
                case kFieldStrumSpeed:
                    snprintf(fd.label, 10, "Speed");
                    snprintf(fd.value, 12, "%d", f.strum);
                    fd.meter = (f.strum + 1) / 2;
                    fd.meterMax = 5;
                    break;
                case kFieldStrumDir: snprintf(fd.label, 10, "Direction"); snprintf(fd.value, 12, "%s", kStrumDirNames[f.strumDir % kStrumDirCount]); break;
                case kFieldArpMode: snprintf(fd.label, 10, "Mode"); snprintf(fd.value, 12, "%s", kArpModeNames[clampInt(f.arpMode, 1, kArpModeCount - 1)]); break;
                case kFieldArpRate: snprintf(fd.label, 10, "Rate"); snprintf(fd.value, 12, "%s", kArpRateNames[clampInt(s.arpRate, 0, kArpRateCount - 1)]); break;
                case kFieldArpOctaves:
                    snprintf(fd.label, 10, "Octaves");
                    snprintf(fd.value, 12, "%d", s.arpOctaves);
                    fd.meter = s.arpOctaves;
                    fd.meterMax = 4;
                    break;
                case kFieldArpGate: snprintf(fd.label, 10, "Gate"); snprintf(fd.value, 12, "%d%%", s.arpGate); break;
                case kFieldHumTime:
                    snprintf(fd.label, 10, "Time");
                    snprintf(fd.value, 12, "%d", f.humTime);
                    fd.meter = f.humTime;
                    fd.meterMax = kHumanMax;
                    break;
                default:
                    snprintf(fd.label, 10, "Velocity");
                    snprintf(fd.value, 12, "%d", f.humVel);
                    fd.meter = f.humVel;
                    fd.meterMax = kHumanMax;
                    break;
            }
        }

        // bottom bar: the 8 chords
        for (int r = 0; r < 8; r++)
        {
            paletteChordName(getPaletteChord(p, r), s_barText[r], sizeof(s_barText[r]));
            v.bar.text[r] = s_barText[r];
            v.bar.fill[r] = 0x2A7340;
            v.bar.highlighted[r] = (r == row);
        }
    }

    display.refreshControl(table);
}

void cGibGobPages::update()
{
    // the library handed back with something to do (done here, not in start())
    if (!s_queuedImport.empty() && page == kPageTrack && !s_importPending)
    {
        const std::string path = s_queuedImport;
        s_queuedImport.clear();
        prepareImport();
        importFile(path);
        refresh();
    }
    else if (s_queuedFolders && page == kPageTrack)
    {
        s_queuedFolders = false;
        loadSample();
        return;
    }

    if (page == kPagePalette && s_canopy != nullptr && view.canopy != nullptr)
    {
        uint8_t now[CanopyView::kMaxNotes];
        const int n = auditionSounding(track, now, CanopyView::kMaxNotes);
        if (n != s_canopy->soundingCount || memcmp(now, s_canopy->sounding, (size_t)n) != 0)
            refresh(); // a note started or stopped: light its fruit
    }

    if (s_auditionOffAt != 0 && (uint32_t)s_clock >= s_auditionOffAt)
    {
        s_auditionOffAt = 0;
        if (!auditioning)
            auditionOff(track);
    }

    if (s_importPending)
    {
        if (!s_inputsBlocked)
        {
            ip->blockAllInputs(); // nothing may touch sample memory while it loads
            s_inputsBlocked = true;
            refresh();
        }
        uint8_t status = newFileManager.getStatus();
        if (status == fmImportSamplesEnd)
        {
            newFileManager.clearStatus();
            ip->unblockAllInputs();
            s_inputsBlocked = false;
            s_importPending = false;

            strInstrument& instr = mtProject.instrument[s_importSlot];
            instr.startPoint = 0;
            instr.loopPoint1 = 1;
            instr.loopPoint2 = MAX_16BIT - 1;
            instr.endPoint = MAX_16BIT;

            Sequencer::strPattern* p = current();
            stopTrack(s_importTrack);
            setSound(p, s_importTrack, (uint8_t)s_importSlot);
            markChanged();
            newFileManager.setProjectStructChanged();
            mtPopups.show(0, "Sample loaded onto the track", 1);
            refresh();
        }
        else if (status == fmImportSamplesError)
        {
            newFileManager.clearStatus();
            ip->unblockAllInputs();
            s_inputsBlocked = false;
            s_importPending = false;
            mtPopups.show(0, "Could not load that sample", 2);
            refresh();
        }
    }
}

// ---------------------------------------------------------------------------
// a file picked in the library or the folder browser: load it onto the track
static void importFile(const std::string& fullPath)
{
    auto slashPos = fullPath.find_last_of('/');
    std::string dirStr = (slashPos != std::string::npos && slashPos > 0) ? fullPath.substr(0, slashPos) : "";
    std::string fileStr = (slashPos != std::string::npos) ? fullPath.substr(slashPos + 1) : fullPath;
    auto dotPos = fileStr.find_last_of('.');
    if (dotPos != std::string::npos)
        fileStr = fileStr.substr(0, dotPos);

    char dirBuf[kMaxFilePathLen + 1]{};
    char nameBuf[kMaxFileNameLen + 1]{};
    strncpy(dirBuf, dirStr.c_str(), kMaxFilePathLen);
    strncpy(nameBuf, fileStr.c_str(), kMaxFileNameLen);

    newFileManager.flushWorkspaceSave();
    if (newFileManager.importSampleToProject(dirBuf, nameBuf, (uint8_t)s_importSlot))
        s_importPending = true;
    else
        mtPopups.show(0, "Can't load: file too long or sample memory full", 2);
}

void cGibGobPages::queueImport(const char* fullPath)
{
    s_queuedImport = fullPath != nullptr ? fullPath : "";
    s_queuedFolders = false;
}

void cGibGobPages::queueFolderBrowser()
{
    s_queuedImport.clear();
    s_queuedFolders = true;
}

void cGibGobPages::prepareImport()
{
    Sequencer::strPattern* p = current();
    // the track's own sample slot; a synth track gets the slot with its number
    uint8_t sound = getSound(p, track);
    s_importSlot = isSampleInstrument(sound) ? sound : track;
    s_importTrack = track;
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP)
        sequencer.stop(); // sample memory moves around while loading
    auditionOff(track);
}

void cGibGobPages::openLibrary()
{
    if (s_importPending)
        return;
    auditionOff(track);
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobLibrary, cGibGobLibrary::makeOptions(track, origin));
}

void cGibGobPages::loadSample()
{
    if (s_importPending)
        return;
    prepareImport();

    GlobalFileBrowserConfig cfg;
    cfg.mode = GlobalFileBrowserConfig::Mode::kLoadWav;
    char title[40];
    snprintf(title, sizeof(title), "Load sample onto track %d", track + 1);
    cfg.title = title;
    cfg.contextKey = "gibgob_track_wav";
    cfg.initialDirectory = "/Instruments";
    cfg.rememberLastPath = false; // always start in /Instruments
    cfg.extensionFilter = ".wav";
    cfg.returnModule = this;
    cfg.returnModuleOptions = makeOptions(kPageTrack, origin, track);
    cfg.onConfirm = [](const std::string& fullPath) { importFile(fullPath); };

    openGlobalFileBrowser(cfg);
}

// the chord list: open it (the key of chord 1) or close it
void cGibGobPages::toggleChordList()
{
    if (page != kPagePalette)
        return;
    s_listOpen = !s_listOpen;
    if (s_listOpen)
        s_listKey = getPaletteChord(current(), 0).root % 12;
    refresh();
}

// the first chord of the highlighted progression, briefly
void cGibGobPages::auditionListChord()
{
    PaletteChord pc[kPaletteSize];
    uint8_t slots[kPaletteSize];
    chordListPalette(s_listIndex, s_listKey, pc, slots);
    uint8_t notes[kMaxChordNotes];
    const int n = buildPaletteChord(pc[0], notes, kMaxChordNotes);
    if (n > 0)
        canopyAudition(track, notes, n);
}

// the highlighted progression into chords 1-8 (Shift + Rec undoes it)
void cGibGobPages::loadChordList()
{
    Sequencer::strPattern* p = current();
    PaletteChord pc[kPaletteSize];
    uint8_t slots[kPaletteSize];
    const int count = chordListPalette(s_listIndex, s_listKey, pc, slots);
    beginEdit(kEditPalette);
    for (int i = 0; i < count; i++)
        setPaletteChord(p, slots[i], pc[slots[i]]);
    markChanged();
    s_listOpen = false;
    row = 0;
    uint8_t notes[kMaxChordNotes];
    const int n = buildPaletteChord(pc[0], notes, kMaxChordNotes);
    if (n > 0)
        canopyAudition(track, notes, n);
    refresh();
}

void cGibGobPages::pressMiddle()
{
    if (page == kPagePalette && s_listOpen)
    {
        loadChordList();
        return;
    }
    if (page != kPageTrack)
        return;
    switch (row)
    {
        case kRowName: startNaming(); break;
        case kRowSound:
            if (perc::playsPerc(track))
                openSoundParameters(this, track); // BONOBONGO: its drum synth
            else
                openLibrary();
            break;
        case kRowEdit: openSoundParameters(this, track); break;
        case kRowMute: changeValue(1, false); break;
        default: break;
    }
}

// ---------------------------------------------------------------------------
// renaming

static void namingEnter()
{
    GP->keyboardManager.confirmKey();
}
static void namingLeft()
{
    GP->keyboardManager.makeMove('a');
}
static void namingRight()
{
    GP->keyboardManager.makeMove('d');
}
static void namingUp()
{
    GP->keyboardManager.makeMove('w');
}
static void namingDown()
{
    GP->keyboardManager.makeMove('s');
}
static void namingBackspace()
{
    GP->keyboardManager.makeBackspace();
}
static void namingCancel()
{
    finishNaming(false);
}
static void namingSave()
{
    finishNaming(true);
}

static void setNamingFunct()
{
    InputProcessor* ip = GP->ip;
    ip->clearAllButtons();
    ip->clearAllPots();
    ip->setButtonObj(interfaceButtonLeft, buttonPress, namingLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, namingRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, namingUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, namingDown);
    ip->setButtonObj(interfaceButton0, buttonPress, namingEnter);
    ip->setButtonObj(interfaceButtonMiniMiddle, buttonPress, namingEnter);
    ip->setButtonObj(interfaceButtonInsert, buttonPress, namingEnter);
    ip->setButtonObj(interfaceButtonDelete, buttonPress, namingBackspace);
    ip->setButtonObj(interfaceButton6, buttonPress, namingCancel);
    ip->setButtonObj(interfaceButton7, buttonPress, namingSave);
}

static void startNaming()
{
    char name[kTrackNameMax + 8];
    trackDisplayName(GP->track, name, sizeof(name));
    name[kTrackNameMax] = 0;
    GP->keyboardManager.fillName(name);
    GP->keyboardManager.activateKeyboard(kTrackNameMax);
    s_naming = true;
    setNamingFunct();
    GP->refresh();
}

static void finishNaming(bool save)
{
    if (save)
    {
        int t = GP->track;
        const char* name = GP->keyboardManager.getName();
        if (name == nullptr || name[0] == 0)
            snprintf(mtProject.values.TrackNames[t], sizeof(mtProject.values.TrackNames[t]), "Track %d", t + 1);
        else
            snprintf(mtProject.values.TrackNames[t], sizeof(mtProject.values.TrackNames[t]), "%.12s", name);
        newFileManager.setProjectStructChanged();
    }
    GP->keyboardManager.deactivateKeyboard();
    s_naming = false;
    GP->setDefaultScreenFunct();
    GP->refresh();
}

void cGibGobPages::moveCursor(int dCol, int dRow)
{
    if (page == kPageTrack)
    {
        // the tiles: 2 columns
        int c = row % 2, r = row / 2;
        c = clampInt(c + dCol, 0, 1);
        r = clampInt(r + dRow, 0, kTrackRowCount / 2 - 1);
        row = r * 2 + c;
    }
    else
    {
        if (s_listOpen)
        {
            // the list: Up/Down a progression, Left/Right the key
            if (dRow != 0)
            {
                s_listIndex = clampInt(s_listIndex + dRow, 0, chordListTotal() - 1);
                auditionListChord();
            }
            if (dCol != 0)
            {
                s_listKey = ((s_listKey + dCol) % 12 + 12) % 12;
                auditionListChord();
            }
            refresh();
            return;
        }
        uint8_t ids[CanopyView::kMaxFields];
        const int n = canopyFields(nightCanopy(track) ? (int)kFeelChord : getSettings(current(), track).feel.mode, ids);
        row = clampInt(row + dRow, 0, 7); // Up/Down: the previous / next chord
        col = clampInt(col + dCol, 0, n - 1);
    }
    refresh();
}

void cGibGobPages::changeValue(int delta, bool big)
{
    Sequencer::strPattern* p = current();

    if (page == kPagePalette && s_listOpen)
    {
        s_listIndex = clampInt(s_listIndex + delta * (big ? 4 : 1), 0, chordListTotal() - 1);
        auditionListChord();
        refresh();
        return;
    }
    if (page == kPagePalette)
    {
        TrackSettings s = getSettings(p, track);
        ChordFeel& f = s.feel;
        PaletteChord c = getPaletteChord(p, row);
        uint8_t ids[CanopyView::kMaxFields];
        const int n = canopyFields(nightCanopy(track) ? (int)kFeelChord : f.mode, ids);
        const int field = ids[clampInt(col, 0, n - 1)];
        auto wrap = [](int v, int count) { return ((v % count) + count) % count; };
        beginEdit(kEditPalette);
        if (field <= kFieldVoicing)
        {
            switch (field)
            {
                case kFieldRoot: c.root = (uint8_t)clampInt(c.root + delta * (big ? 12 : 1), 0, 127); break;
                case kFieldType:
                    // a J-6 chord: +/- leaves the set for the chord types (from the start of the pool)
                    if (isJ6ChordType(c.type))
                    {
                        c.type = (uint8_t)(delta > 0 ? 0 : kChordTypeCount - 1);
                        c.voicing = kVoicingClose;
                        c.inversion = 0;
                    }
                    else
                        c.type = (uint8_t)wrap(c.type + delta * (big ? 4 : 1), kChordTypeCount);
                    break;
                case kFieldInversion:
                {
                    const int count = chordNoteCount(c.type, c.voicing);
                    c.inversion = (uint8_t)wrap(c.inversion + delta, count > 0 ? count : 1);
                    break;
                }
                default:
                    // a J-6 chord's voicing is the listed one (its voicing field holds the key)
                    if (!isJ6ChordType(c.type))
                        c.voicing = (uint8_t)wrap(c.voicing + delta, kVoicingCount);
                    break;
            }
            {
                const int count = chordNoteCount(c.type, c.voicing);
                c.inversion = (uint8_t)(c.inversion % (count > 0 ? count : 1));
            }
            setPaletteChord(p, row, c);
            uint8_t notes[kMaxChordNotes];
            const int count = buildPaletteChord(c, notes, kMaxChordNotes);
            if (count > 0)
                canopyAudition(track, notes, count);
        }
        else
        {
            switch (field)
            {
                case kFieldStrumSpeed: f.strum = (uint8_t)clampInt(f.strum + delta * (big ? 5 : 1), 1, kStrumMax); break;
                case kFieldStrumDir: f.strumDir = (uint8_t)wrap(f.strumDir + delta, kStrumDirCount); break;
                case kFieldArpMode: f.arpMode = (uint8_t)(wrap(f.arpMode - 1 + delta, kArpModeCount - 1) + 1); break;
                case kFieldArpRate: s.arpRate = (uint8_t)clampInt(s.arpRate + delta, 0, kArpRateCount - 1); break;
                case kFieldArpOctaves: s.arpOctaves = (uint8_t)clampInt(s.arpOctaves + delta, 1, 4); break;
                case kFieldArpGate: s.arpGate = (uint8_t)clampInt(s.arpGate + delta * (big ? 25 : 5), 10, 100); break;
                case kFieldHumTime: f.humTime = (uint8_t)clampInt(f.humTime + delta, 0, kHumanMax); break;
                default: f.humVel = (uint8_t)clampInt(f.humVel + delta, 0, kHumanMax); break;
            }
            setSettings(p, track, s);
        }
        markChanged();
        refresh();
        return;
    }

    switch (row)
    {
        case kRowType:
        {
            // the next / previous kind it can be (Slice and Stretch need a sample)
            const TrackKind next = nextKind(p, track, delta > 0 ? 1 : -1);
            if (!setTrackKind(p, track, next))
            {
                mtPopups.show(0, "The sample is too big for that type", 2);
                return;
            }
            newFileManager.setProjectStructChanged();
            break;
        }
        case kRowVolume:
        {
            uint8_t& vol = mtProject.values.trackVolume[track];
            vol = (uint8_t)clampInt(vol + delta * (big ? 10 : 1), TRACK_VOLUME_MIN, TRACK_VOLUME_MAX);
            engine.refreshTrackVolume();
            newFileManager.setProjectStructChanged();
            refresh();
            return;
        }
        case kRowMute:
        {
            uint8_t& m = mtProject.values.trackMute[track];
            m = m ? 0 : 1;
            engine.muteTrack((uint8_t)track, m);
            if (m)
                stopTrack(track);
            newFileManager.setProjectStructChanged();
            refresh();
            return;
        }
        case kRowSound:
        {
            if (perc::playsPerc(track))
            {
                mtPopups.show(0, "BONOBONGO: Middle opens its drum synth", 1);
                return;
            }
            int instr = getSound(p, track);
            for (int tries = 0; tries < kTotalInstrumentsCount; tries++)
            {
                instr = (instr + (delta > 0 ? 1 : -1) + kTotalInstrumentsCount) % kTotalInstrumentsCount;
                if (soundUsable(instr))
                    break;
            }
            if (!soundUsable(instr))
            {
                mtPopups.show(0, "No sounds loaded yet: press Middle to load one", 2);
                return;
            }
            beginEdit(kEditSound);
            auditionOff(track);
            stopTrack(track);
            setSound(p, track, (uint8_t)instr);
            break;
        }
        case kRowBaseNote:
        {
            beginEdit(kEditBase);
            TrackSettings s = getSettings(p, track);
            s.baseNote = (uint8_t)clampInt(s.baseNote + delta * (big ? 12 : 1), 0, 127);
            setSettings(p, track, s);
            uint8_t note = s.baseNote;
            auditionBriefly(track, &note, 1);
            break;
        }
        case kRowLength:
        {
            beginEdit(kEditLength);
            int steps = trackSteps(p, track);
            setTrackSteps(p, track, big ? snapLength(steps, delta) : steps + delta);
            break;
        }
        default: return;
    }
    markChanged();
    refresh();
}

void cGibGobPages::goBack()
{
    int t = track;
    if (origin == kFromInstrumentEditor)
    {
        backToInstrumentEditor();
        return;
    }
    mtInterface.deactivateModule(this);
    if (origin == kFromPianoRoll)
        mtInterface.activateModule(&pianoRoll, (uint32_t)t);
    else if (origin == kFromSample)
        mtInterface.activateModule(&gibgobSample, (uint32_t)t);
    else
        mtInterface.activateModule(&gibgobHome, homeOptions(t));
}

void cGibGobPages::backToInstrumentEditor()
{
    // a sample track: its sample overview (synths and MIDI: their own pages)
    if (isSampleInstrument(mtProject.values.lastUsedInstrument))
    {
        mtInterface.deactivateModule(this);
        mtInterface.activateModule(&gibgobSample, (uint32_t)track);
        return;
    }
    // the first synth-parameters page for the instrument being edited
#if GUI_HANDLE_SYNTH
    if (mtProject.values.lastUsedInstrument >= SYNTH_INSTRUMENTS_START_IDX)
        instrumentEditor.mode = mtInstEditModeSynth;
    else
#endif
      if (mtProject.values.lastUsedInstrument >= MIDI_INSTRUMENTS_START_IDX)
        instrumentEditor.mode = mtInstEditModeMidi;
    else
        instrumentEditor.mode = mtInstEditModeParams;
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&instrumentEditor, 0);
}

void cGibGobPages::topButton(int button, bool pressed)
{
    Sequencer::strPattern* p = current();

    if (page == kPagePalette)
    {
        if (!pressed)
        {
            auditioning = false;
            if (s_nightRecorded == button)
            {
                // after dark: the recorded note ends where the button let go
                liveRecordOff(track, &s_nightNote, 1);
                s_nightRecorded = -1;
                markChanged();
            }
            if (chordHeld(track))
            {
                chordRelease(track, button);
                if (g_recArmed && sequencer.isPlay())
                    markChanged();
            }
            if (s_auditionOffAt == 0 && !chordHeld(track))
                auditionOff(track);
            return;
        }
        // the chord of Shift + this button in the piano roll, played with the track's feel
        row = clampInt(button, 0, 7); // the Canopy shows this chord
        PaletteChord c = getPaletteChord(p, row);
        uint8_t notes[kMaxChordNotes];
        int n = buildPaletteChord(c, notes, kMaxChordNotes);
        if (n > 0 && nightCanopy(track))
        {
            // after dark: ONE note, the chord's lowest, carrying the chord (recorded that way too)
            uint8_t low = notes[0];
            for (int i = 1; i < n; i++)
                low = notes[i] < low ? notes[i] : low;
            s_auditionOffAt = 0;
            auditioning = true;
            auditionOff(track);
            g_liveChordSlot = row + 1;
            auditionChord(track, &low, 1, 100);
            if (g_recArmed && sequencer.isPlay())
            {
                beginEdit(kEditRecord);
                if (liveRecordOn(track, &low, 1, 100, true))
                {
                    s_nightRecorded = (int8_t)button;
                    s_nightNote = low;
                }
            }
            g_liveChordSlot = 0;
            refresh();
            return;
        }
        if (n > 0)
        {
            s_auditionOffAt = 0;
            auditioning = true;
            auditionOff(track);
            chordPress(track, button, notes, n, 100);
        }
        refresh();
        return;
    }

    if (!pressed)
        return;
    auditionOff(track);
    track = clampInt(button, 0, kTracks - 1);
    refresh();
}

// ---------------------------------------------------------------------------
static bool pressOrRepeat(uint8_t s)
{
    return s == buttonPress || s == buttonHold;
}

static void functPlay(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (sequencer.getSeqState() == Sequencer::SEQ_STATE_STOP)
    {
        if (shiftActive() && !g_recArmed)
            sequencer.playSong();
        else
            playFromStop();
    }
    else
    {
        sequencer.stop();
    }
}

static void functUp(uint8_t s)
{
    if (pressOrRepeat(s))
        GP->moveCursor(0, -1);
}
static void functDown(uint8_t s)
{
    if (pressOrRepeat(s))
        GP->moveCursor(0, 1);
}
static void functLeft(uint8_t s)
{
    if (pressOrRepeat(s))
        GP->moveCursor(-1, 0);
}
static void functRight(uint8_t s)
{
    if (pressOrRepeat(s))
        GP->moveCursor(1, 0);
}

static void functMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (state == buttonPress)
        GP->pressMiddle();
}

static void functShift(uint8_t state)
{
    if (shiftButton(state))
        GP->refresh();
}

static void functTopRow(uint8_t button, uint8_t state)
{
    int idx = button - interfaceButton0;
    if (topRowBounce(idx, state))
        return; // the contact bouncing as the button is let go
    if (idx < 0 || idx > 7)
        return;
    if (state == buttonPress)
        GP->topButton(idx, true);
    else if (state == buttonRelease)
        GP->topButton(idx, false);
}

static void functInsert(uint8_t state)
{
    if (state == buttonPress)
        GP->toggleChordList();
}

static void functEncoder(int16_t value)
{
    bool big = value >= 10 || value <= -10;
    GP->changeValue(value > 0 ? 1 : -1, big);
}

static void functPattern(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (GP->origin == cGibGobPages::kFromInstrumentEditor)
    {
        // Pattern from the synth pages goes to the main sequencer
        int t = GP->track;
        mtInterface.deactivateModule(GP);
        mtInterface.activateModule(&gibgobHome, homeOptions(t));
        return;
    }
    GP->goBack();
}

static void functParams(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (GP->page == cGibGobPages::kPagePalette && GP->origin == cGibGobPages::kFromInstrumentEditor)
        GP->backToInstrumentEditor(); // button 2 cycles the sound pages
    else
        openSoundParameters(GP, GP->track);
}

static void functSwitchModule(uint8_t button)
{
    GP->eventFunct(eventSwitchModule, GP, &button, 0);
}

static void functMenu(uint8_t state)
{
    if (state == buttonPress && !mtMenuPopup.isPopupVisible() && (shiftActive() || GP->view.help.active))
    {
        toggleHelp(GP->view.help, GP->ip);
        GP->refresh();
        return;
    }
    if (GP->view.help.active)
        return;
    if (state == buttonPress)
        mtMenuPopup.showModulePopup(GP);
    else if (state == buttonRelease)
        mtMenuPopup.hideModulePopup(GP);
}
