// GibGob OS - main sequencer: every track as a wavy row (MainSeqControl). Drum and BONOBONGO
// tracks are sequenced step by step here, Melodic, Slice and Stretch tracks open their piano roll.
// Every shortcut is listed in gibgobHelp.h (Shift + Menu shows them).

#include "gibgob/gibgobHome.h"

#include "Platform.h"
#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "fileManager.h"
#include "gibgob/Master.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/Perform.h"
#include "gibgob/PerformControl.h"
#include "gibgob/Library.h"
#include "gibgob/Starter.h"
#include "TrackerImpl.h"
#include "mtSliceManager.h"
#include "gibgob/TrackKind.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobPages.h"
#include "gibgob/gibgobSong.h"
#include "gibgob/gibgobUi.h"
#include "gibgob/perc/PercDevice.h"
#include "gibgob/pianoRoll.h"
#include "AudioProfile.h"
#include "mtAudioEngine.h"
#include "mtStructs.h"

#include <new>
#include <stdio.h>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif

cGibGobHome gibgobHome;
static cGibGobHome* GH = &gibgobHome;
static elapsedMillis s_clock;
__BSS(SRAM_OC) static uint32_t s_cpuShownAt; // the help window's CPU figures, last shown

using namespace gibgob;

static void functPlay(uint8_t state);
static void functRec(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functMiddle(uint8_t state);
static void functInsert(uint8_t state);
static void functDelete(uint8_t state);
static void functCopy(uint8_t state);
static void functShift(uint8_t state);
static void functTopRow(uint8_t button, uint8_t state);
static void functParamButton(uint8_t button, uint8_t state);
static void functEncoder(int16_t value);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);
static void functParams(uint8_t state);
static void functPattern(uint8_t state);

namespace
{
enum EditKind
{
    kEditStep = 1,
    kEditParam,
    kEditLength,
    kEditClear,
    kEditFill,
    kEditPaste,
    kEditSound,
    kEditDuplicate,
    kEditRecord,
};
constexpr int kSteps = MainSeqView::kSteps;
constexpr uint32_t kSoloHoldMs = 400; // hold Insert this long on a name: solo

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void markChanged()
{
    newFileManager.setActualPatternStructChanged();
}

bool soundUsable(int instr)
{
    if (isSampleInstrument(instr))
        return mtProject.instrument[instr].isActive == 1;
    return isSynthInstrument(instr);
}

constexpr int kStepClipNotes = 8;

// a page of 16 steps on the clipboard (Copy / Shift + Copy on the track's name)
struct PageClip
{
    bool full;
    bool has[kSteps];
    Note note[kSteps]; // start = offset from its step + one step
    StepFx fx[kSteps];
};
__NOINIT(EXTERNAL_RAM) PageClip s_clip;
bool s_clipReady = false;

// one step on the clipboard (Copy on a step / Shift + Copy on a step)
struct StepClip
{
    bool full;
    int count;
    Note note[kStepClipNotes]; // start = offset from its step + one step
    StepFx fx;
};
__NOINIT(EXTERNAL_RAM) StepClip s_stepClip;

__NOINIT(EXTERNAL_RAM) alignas(8) uint8_t s_viewMemory[sizeof(MainSeqView)];
__NOINIT(EXTERNAL_RAM) char s_barText[8][16];

uint32_t kindColor(TrackKind k)
{
    switch (k)
    {
        case TrackKind::Drum: return color::kDrum;
        case TrackKind::Bongo: return color::kBongo;
        case TrackKind::Slice: return color::kSlice;
        case TrackKind::Stretch: return color::kStretch;
        default: return color::kMelodic;
    }
}

const char* kindTag(TrackKind k)
{
    switch (k)
    {
        case TrackKind::Drum: return "DRUM";
        case TrackKind::Bongo: return "BONOBONGO";
        case TrackKind::Slice: return "SLICE";
        case TrackKind::Stretch: return "STRETCH";
        default: return "MELODIC";
    }
}

// a BONOBONGO track's steps hold parameter locks, a sample track's step effects: each sees only its own
StepFx stepFxFor(const Sequencer::strPattern* p, int t, int step)
{
    const bool locks = perc::playsPerc(t);
    const StepFx fx = getStepFx(p, t, step);
    if ((fx.set == kStepFxSetLocks) == locks)
        return fx;
    return StepFx{ { 0, 0 }, { 0, 0 }, (uint8_t)(locks ? kStepFxSetLocks : kStepFxSetSample) };
}

// the locks this voice type has, in list order (index 0: off)
int lockList(int type, uint8_t* kinds)
{
    int n = 0;
    kinds[n++] = perc::kLockOff;
    for (int k = 1; k < perc::kLockKinds; k++)
        if (perc::lockUsed(k, type))
            kinds[n++] = (uint8_t)k;
    return n;
}

// a step's slot as "Dec 34" / "Rvb 70"
void stepFxText(int t, const StepFx& fx, int k, char* out, int len)
{
    char val[12];
    if (fx.set == kStepFxSetLocks)
    {
        const int type = perc::sound(t).type;
        perc::lockText(fx.kind[k], type, fx.value[k], val, sizeof(val));
        snprintf(out, (size_t)len, "%s %s", perc::lockShort(fx.kind[k], type), val);
        return;
    }
    stepFxValueText(fx.kind[k], fx.value[k], val, sizeof(val));
    if (fx.kind[k] == kStepFxReverse)
        snprintf(out, (size_t)len, "%s", kStepFxShort[fx.kind[k]]);
    else
        snprintf(out, (size_t)len, "%s %s", kStepFxShort[fx.kind[k]], val);
}

// the first top button held (its track's kind changes with +/- and Up / Down)
int heldTrack()
{
    for (int t = 0; t < kTracks; t++)
        if (GH->held[t])
            return t;
    return -1;
}
} // namespace

// ---------------------------------------------------------------------------
void gibgobSoundName(uint8_t instrument, char* out, int outLen)
{
    if (outLen <= 0)
        return;
    if (instrument >= kTotalInstrumentsCount)
    {
        snprintf(out, (size_t)outLen, "?");
    }
    else if (isSampleInstrument(instrument))
    {
        const strInstrument& in = mtProject.instrument[instrument];
        if (in.isActive && in.sample.file_name[0])
        {
            // file name without its extension
            int n = 0;
            while (n < outLen - 1 && n < 31 && in.sample.file_name[n] && in.sample.file_name[n] != '.')
            {
                out[n] = in.sample.file_name[n];
                n++;
            }
            out[n] = 0;
        }
        else
        {
            snprintf(out, (size_t)outLen, "empty %d", instrument + 1);
        }
    }
    else if (isSynthInstrument(instrument))
    {
        snprintf(out, (size_t)outLen, "Synth %d", instrumentIdxToMidiChannel(instrument));
    }
    else
    {
        snprintf(out, (size_t)outLen, "MIDI %d", instrumentIdxToMidiChannel(instrument));
    }
    out[outLen - 1] = 0;
}

// ---------------------------------------------------------------------------
void cGibGobHome::initDisplayControls()
{
    if (view == nullptr)
        view = new (s_viewMemory) MainSeqView();
    barText = s_barText;
    strControlProperties prop;
    prop.x = 0;
    prop.y = 0;
    prop.w = kScreenW;
    prop.h = 480;
    prop.style = controlStyleShow;
    prop.data = view;
    control = display.createControl<MainSeqControl>(&prop);
}

void cGibGobHome::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    perform::loadSaved();
    if (!s_clipReady)
    {
        memset(&s_clip, 0, sizeof(s_clip));
        memset(&s_stepClip, 0, sizeof(s_stepClip));
        s_clipReady = true;
    }
    if ((options & 0x100) && (int)(options & 7) != sel)
    {
        // another track: its first step (the same track, e.g. back from its piano roll: stay put)
        sel = (int)(options & 7);
        cursor = 0;
        onName = false;
    }
    view->help.active = false;
    audioprof::enable(false);
    view->help.title = "Main sequencer - shortcuts";
    view->help.lines = kHelpMain;
    view->help.count = (int)(sizeof(kHelpMain) / sizeof(kHelpMain[0]));
    view->welcome.active = false;
    param = kParamNone;
    insertDown = insertUsed = false;
    g_fillActive = false;
    // button 1 may still be held from the press that opened this screen
    patternHeld = mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonPattern);
    patternUsed = patternHeld; // (its release doesn't open the song again)
    for (int i = 0; i < 8; i++)
    {
        held[i] = heldRecording[i] = heldUsed[i] = perfHeld[i] = false;
        lastPlay[i] = -2;
    }
    lastPattern = -1;

    songTimer.show();
    titleBar->show();
    titleBar->setTitle("GibGob OS");

    setDefaultScreenFunct();
    if (takeWelcome())
        openWelcome();
    refresh();
    display.synchronizeRefresh();
}

void cGibGobHome::stop()
{
    shakeBack(false); // not kept: the track's own sample again (the slot stays in the pool)
    releaseAllButtons();
    g_fillActive = false;
    auditionOff(sel);
    moduleRefresh = 0;
}

void cGibGobHome::setDefaultScreenFunct()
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
    ip->setButtonObj(interfaceButtonInsert, functInsert);
    ip->setButtonObj(interfaceButtonDelete, functDelete);
    ip->setButtonObj(interfaceButtonCopy, functCopy);
    ip->setButtonObj(interfaceButtonShift, functShift);
    ip->setButtonObj(interfaceButtonMiniMenu, functMenu);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, functTopRow);
    ip->setButtonObj(interfaceButtonNote, functParamButton);
    ip->setButtonObj(interfaceButtonInstr, functParamButton);
    ip->setButtonObj(interfaceButtonFx1, functParamButton);
    ip->setButtonObj(interfaceButtonFx2, functParamButton);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonPattern, functPattern);
    ip->setButtonObj(interfaceButtonParams, functParams);
    ip->setPotObj(interfacePot0, functEncoder, false);
}

// ---------------------------------------------------------------------------
// welcome window of a new project: pick the tempo you're feeling
static void functWelcomeLeft(uint8_t state)
{
    if (state == buttonPress)
        GH->welcomeMove(-1);
}
static void functWelcomeRight(uint8_t state)
{
    if (state == buttonPress)
        GH->welcomeMove(1);
}
static void functWelcomeMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (state == buttonPress)
        GH->welcomeChoose();
}

void cGibGobHome::openWelcome()
{
    view->welcome.active = true;
    view->welcome.choice = 0;
    ip->clearAllButtons();
    ip->clearAllPots();
    ip->setButtonObj(interfaceButtonLeft, functWelcomeLeft);
    ip->setButtonObj(interfaceButtonRight, functWelcomeRight);
    ip->setButtonObj(interfaceButtonMiniMiddle, functWelcomeMiddle);
}

void cGibGobHome::welcomeMove(int d)
{
    view->welcome.choice = clampInt(view->welcome.choice + d, 0, kWelcomeChoices - 1);
    refresh();
}

void cGibGobHome::welcomeChoose()
{
    mtProject.values.globalTempo = (float)kWelcomeBpm[view->welcome.choice];
    // the glue preset follows the genre (Hip hop / Garage / Jungle); the glue stays off
    {
        master::Settings ms = master::songSettings();
        ms.glueStyle = (uint8_t)(view->welcome.choice == 0   ? master::kGlueHipHop
                                 : view->welcome.choice == 1 ? master::kGlueGarage
                                                             : master::kGlueJungle);
        master::setSongSettings(ms);
    }
    newFileManager.setProjectStructChanged();
    view->welcome.active = false;
    setDefaultScreenFunct();
    startStarter(view->welcome.choice);
    refresh();
}


// ---------------------------------------------------------------------------
// genre starters (Starter.h): after the welcome window's tempo, tracks 1-4 get their sounds
namespace
{
namespace lib = gibgob::library;
namespace st = gibgob::starter;

struct StarterJob
{
    int track;
    char path[st::kPathMax];
    bool slice; // the Think break: a Slice track, 8 even slices
};
constexpr int kStarterJobs = 4;
__BSS(SRAM_OC) StarterJob s_jobs[kStarterJobs]; // (kept while the samples load)
// the rest only while picking, borrowed from the free end of the sample memory (a new project's is empty)
constexpr int kWalkNames = 512, kWalkStack = 96, kWalkNameMax = 120;
struct StarterScratch
{
    st::Picker picker;
    st::ShakePicker shake;
    char readBuf[4096];
    char lineBuf[320];
    char walkNames[24 * 1024]; // the folder walk (no library index yet)
    char* walkList[kWalkNames];
    char walkStack[kWalkStack][st::kPathMax];
};
StarterScratch* X = nullptr;
#define s_picker (X->picker)
#define s_readBuf (X->readBuf)
#define s_lineBuf (X->lineBuf)
#define s_walkNames (X->walkNames)
#define s_walkList (X->walkList)
#define s_walkStack (X->walkStack)

bool borrowScratch()
{
    const uint32_t used = mtProject.used_memory + 64 * 1024;
    if (used + sizeof(StarterScratch) + 64 >= EDIT_BUFF_OFFSET)
        return false;
    uintptr_t a = reinterpret_cast<uintptr_t>(reinterpret_cast<uint8_t*>(externalRamSampleMemory) + used);
    a = (a + 7u) & ~(uintptr_t)7u;
    X = reinterpret_cast<StarterScratch*>(a);
    return true;
}
int s_jobCount = 0;
int s_jobAt = 0;
bool s_jobLoading = false;
int s_jobsLoaded = 0;

FileSystem* starterFs()
{
    return TrackerImpl::getInstance()->getPlatform()->getFileSystem();
}

// who the samples go to: the starter's picker, or Shake the Tree's two passes
enum OfferMode : uint8_t
{
    kOfferStarter = 0,
    kOfferShakeLearn,
    kOfferShake
};
OfferMode s_offerMode = kOfferStarter;

void offerAny(const char* path, int g, int c, int k)
{
    switch (s_offerMode)
    {
        case kOfferShakeLearn: X->shake.learn(path, g, c, k); break;
        case kOfferShake: X->shake.offer(path, g, c, k); break;
        default: s_picker.offer(path, g, c, k); break;
    }
}

void offerLine(const char* line)
{
    int g, c, k;
    const char* path;
    if (st::parseIndexLine(line, g, c, k, path))
        offerAny(path, g, c, k);
}

// the library's index: every sample it knows, with what was set on the Mini (false: there is none)
bool offerIndex()
{
    FileSystem* fs = starterFs();
    const char* kIndex = "/GibGob/library.idx";
    if (fs == nullptr || !fs->exists(kIndex))
        return false;
    auto [ok, fh] = fs->openFile(kIndex, FileSystem::kRead);
    if (!ok || fh == nullptr)
        return false;
    int l = 0, lines = 0;
    for (;;)
    {
        const int32_t got = fs->readFile(s_readBuf, sizeof(s_readBuf), fh);
        if (got <= 0)
            break;
        for (int32_t i = 0; i < got; i++)
        {
            const char ch = s_readBuf[i];
            if (ch == '\n' || ch == '\r')
            {
                s_lineBuf[l] = 0;
                if (l > 0)
                {
                    offerLine(s_lineBuf);
                    lines++;
                }
                l = 0;
            }
            else if (l < (int)sizeof(s_lineBuf) - 1)
                s_lineBuf[l++] = ch;
        }
    }
    s_lineBuf[l] = 0;
    if (l > 0)
        offerLine(s_lineBuf);
    fs->closeFile(fh);
    return lines > 1; // more than its header
}

bool isWavName(const char* n)
{
    const size_t l = strlen(n);
    return l > 4 && strcasecmp(n + l - 4, ".wav") == 0 && n[0] != '.';
}

// no index yet: the library's folders, walked (the genre and category guessed from the names)
void offerFolders()
{
    FileSystem* fs = starterFs();
    if (fs == nullptr)
        return;
    int stackN = 0;
    for (int r = 0; r < lib::kRootCount && stackN < kWalkStack; r++)
        if (fs->exists(lib::kRoots[r]))
            snprintf(s_walkStack[stackN++], st::kPathMax, "%s", lib::kRoots[r]);
    const int room = (int)sizeof(s_walkNames) - kWalkNames - 16; // (the lister writes a byte more a name)
    int dirs = 0;
    while (stackN > 0 && dirs < 400)
    {
        char dir[st::kPathMax];
        snprintf(dir, sizeof(dir), "%s", s_walkStack[--stackN]);
        dirs++;
        int count = kWalkNames;
        fs->listDirContents(dir, FileSystem::kFiles, [](const char* n) { return isWavName(n); }, s_walkNames, room,
                            kWalkNameMax, count, s_walkList);
        char path[st::kPathMax + kWalkNameMax];
        for (int i = 0; i < count; i++)
        {
            snprintf(path, sizeof(path), "%s%s", dir, s_walkList[i]);
            offerAny(path, lib::Index::guessGenre(path), lib::Index::guessCategory(path),
                     lib::Index::guessKind(path, lib::kLengthUnread));
        }
        count = kWalkNames;
        fs->listDirContents(dir, FileSystem::kFolders, nullptr, s_walkNames, room, kWalkNameMax, count, s_walkList);
        for (int i = 0; i < count && stackN < kWalkStack; i++)
            if (strlen(dir) + strlen(s_walkList[i]) < (size_t)st::kPathMax)
                snprintf(s_walkStack[stackN++], st::kPathMax, "%s%s", dir, s_walkList[i]);
    }
}

void addJob(int track, const char* path, bool slice)
{
    if (path == nullptr || s_jobCount >= kStarterJobs)
        return;
    StarterJob& j = s_jobs[s_jobCount++];
    j.track = track;
    j.slice = slice;
    snprintf(j.path, sizeof(j.path), "%s", path);
}

// the next sample onto its track (false: it could not start)
bool startJob()
{
    const StarterJob& j = s_jobs[s_jobAt];
    char dir[kMaxFilePathLen + 1]{};
    char name[kMaxFileNameLen + 1]{};
    const char* slash = strrchr(j.path, '/');
    const char* file = slash != nullptr ? slash + 1 : j.path;
    if (slash != nullptr && slash > j.path)
        snprintf(dir, sizeof(dir), "%.*s", (int)(slash - j.path), j.path);
    snprintf(name, sizeof(name), "%s", file);
    if (char* dot = strrchr(name, '.'))
        *dot = 0;
    newFileManager.flushWorkspaceSave();
    return newFileManager.importSampleToProject(dir, name, (uint8_t)j.track);
}

// a sample has loaded: the track plays it (a Think break as 8 even slices)
void jobDone()
{
    const StarterJob& j = s_jobs[s_jobAt];
    strInstrument& in = mtProject.instrument[j.track];
    in.startPoint = 0;
    in.loopPoint1 = 1;
    in.loopPoint2 = MAX_16BIT - 1;
    in.endPoint = MAX_16BIT;
    Sequencer::strPattern* p = current();
    stopTrack(j.track);
    setSound(p, j.track, (uint8_t)j.track);
    if (j.slice)
    {
        in.sliceNumber = 8;
        in.selectedSlice = 0;
        for (int k = 0; k < 8; k++)
            in.slices[k] = (uint16_t)((uint32_t)MAX_16BIT * (uint32_t)k / 8u);
        setTrackKind(p, j.track, TrackKind::Slice);
    }
    else
        setTrackKind(p, j.track, TrackKind::Drum);
    newFileManager.setInstrumentStructChanged((uint8_t)j.track);
    newFileManager.setActualPatternStructChanged();
    newFileManager.setProjectStructChanged();
    s_jobsLoaded++;
}
} // namespace

bool cGibGobHome::starterBusy() const
{
    return s_jobLoading;
}

// ---------------------------------------------------------------------------
// Shake the Tree (Shift held + Down on a drum track): another sample like the one it plays,
// loaded into a free pool slot after every used one (nothing in the sample memory moves, so the
// beat plays on), the track switched to it. Again: another one, in the same slot. Middle keeps
// it; Shift held + Up, another track or leaving the screen: back to the sample it had.
namespace
{
struct ShakeState
{
    bool on;       // a shaken sample is on the track, not kept yet
    bool loading;
    bool deleting; // the preview slot going back out
    int track;
    int slot;      // the preview's pool slot
    uint8_t orig;  // the sound the track had
    char path[st::kPathMax];
};
__BSS(SRAM_OC) ShakeState s_shake;

// the free slot after every used one (-1: none); the preview's own slot counts as free
int shakeSlot()
{
    int top = -1;
    for (int k = 0; k < kSampleInstrumentsCount; k++)
        if (mtProject.instrument[k].isActive == 1 && !(s_shake.on && k == s_shake.slot))
            top = k;
    if (s_shake.on && s_shake.slot > top)
        return s_shake.slot;
    return top + 1 < kSampleInstrumentsCount ? top + 1 : -1;
}

const char* fileNameOf(const char* path)
{
    const char* sl = strrchr(path, '/');
    return sl ? sl + 1 : path;
}
} // namespace

bool cGibGobHome::shakeBusy() const
{
    return s_shake.loading || s_shake.deleting;
}

void cGibGobHome::shakeStart()
{
    if (shakeBusy() || starterBusy())
        return;
    Sequencer::strPattern* p = current();
    const TrackKind k = trackKind(p, sel);
    if (k != TrackKind::Drum || perc::playsPerc(sel))
    {
        mtPopups.show(0, "Shake the Tree: on a drum track with a sample", 2);
        return;
    }
    if (s_shake.on && s_shake.track != sel)
        shakeBack(true);
    const uint8_t sound = s_shake.on ? s_shake.orig : getSound(p, sel);
    if (!isSampleInstrument(sound) || mtProject.instrument[sound].isActive != 1)
    {
        mtPopups.show(0, "Shake the Tree: load a sample on the track first", 2);
        return;
    }
    const int slot = shakeSlot();
    if (slot < 0)
    {
        mtPopups.show(0, "Shake the Tree: the pool is full", 2);
        return;
    }
    if (!borrowScratch())
    {
        mtPopups.show(0, "Shake the Tree: sample memory is full", 2);
        return;
    }
    // what the track plays, then a random one like it
    const uint32_t seed = (uint32_t)s_clock * 2654435761u ^ (uint32_t)(sel * 977 + 1);
    X->shake.begin(mtProject.instrument[sound].sample.file_name, seed);
    s_offerMode = kOfferShakeLearn;
    const bool indexed = offerIndex();
    s_offerMode = kOfferShake;
    if (indexed)
        offerIndex();
    else
        offerFolders();
    s_offerMode = kOfferStarter;
    const char* pick = X->shake.pick();
    if (pick == nullptr)
    {
        mtPopups.show(0, "Shake the Tree: no other samples like it", 2);
        return;
    }
    snprintf(s_shake.path, sizeof(s_shake.path), "%s", pick);
    char dir[kMaxFilePathLen + 1]{};
    char name[kMaxFileNameLen + 1]{};
    const char* slash = strrchr(s_shake.path, '/');
    if (slash != nullptr && slash > s_shake.path)
        snprintf(dir, sizeof(dir), "%.*s", (int)(slash - s_shake.path), s_shake.path);
    snprintf(name, sizeof(name), "%s", fileNameOf(s_shake.path));
    if (char* dot = strrchr(name, '.'))
        *dot = 0;
    if (!s_shake.on)
    {
        s_shake.orig = sound;
        s_shake.track = sel;
    }
    s_shake.slot = slot;
    // the track plays its own sample while the preview slot fills
    stopTrack(sel);
    setSound(p, sel, s_shake.orig);
    newFileManager.flushWorkspaceSave();
    if (!newFileManager.importSampleToProject(dir, name, (uint8_t)slot))
    {
        mtPopups.show(0, "Shake the Tree: can't load that one (too long?)", 2);
        s_shake.on = false;
        return;
    }
    s_shake.on = true;
    s_shake.loading = true;
    ip->blockAllInputs(); // (the beat plays on)
    refresh();
}

void cGibGobHome::shakeKeep()
{
    if (!s_shake.on || shakeBusy())
        return;
    s_shake.on = false;
    char msg[64];
    snprintf(msg, sizeof(msg), "Kept: %.40s", fileNameOf(s_shake.path));
    mtPopups.show(0, msg, 1);
    refresh();
}

// back to the track's own sample; `removeSlot`: the preview slot goes back out of the pool
void cGibGobHome::shakeBack(bool removeSlot)
{
    if (!s_shake.on || shakeBusy())
        return;
    Sequencer::strPattern* p = current();
    stopTrack(s_shake.track);
    setSound(p, s_shake.track, s_shake.orig);
    markChanged();
    s_shake.on = false;
    if (removeSlot && mtProject.instrument[s_shake.slot].isActive == 1)
    {
        newFileManager.flushWorkspaceSave();
        if (newFileManager.deleteInstruments((uint8_t)s_shake.slot, (uint8_t)s_shake.slot))
        {
            s_shake.deleting = true;
            ip->blockAllInputs();
        }
    }
    refresh();
}

bool cGibGobHome::shakePoll()
{
    if (!shakeBusy())
        return false;
    const uint8_t status = newFileManager.getStatus();
    if (s_shake.loading)
    {
        if (status != fmImportSamplesEnd && status != fmImportSamplesError)
            return false;
        newFileManager.clearStatus();
        s_shake.loading = false;
        ip->unblockAllInputs();
        if (status == fmImportSamplesEnd)
        {
            strInstrument& in = mtProject.instrument[s_shake.slot];
            in.startPoint = 0;
            in.loopPoint1 = 1;
            in.loopPoint2 = MAX_16BIT - 1;
            in.endPoint = MAX_16BIT;
            Sequencer::strPattern* p = current();
            stopTrack(s_shake.track);
            setSound(p, s_shake.track, (uint8_t)s_shake.slot);
            markChanged();
            newFileManager.setInstrumentStructChanged((uint8_t)s_shake.slot);
            newFileManager.setProjectStructChanged();
            char msg[72];
            snprintf(msg, sizeof(msg), "%.36s - Middle: keep  Shift+Up: back", fileNameOf(s_shake.path));
            mtPopups.show(0, msg, 1);
        }
        else
        {
            s_shake.on = false;
            mtPopups.show(0, "Shake the Tree: could not load it", 2);
        }
        return true;
    }
    if (status != fmDeleteInstrumentsEnd && status != fmDeleteInstrumentsError)
        return false;
    newFileManager.clearStatus();
    s_shake.deleting = false;
    ip->unblockAllInputs();
    newFileManager.setProjectStructChanged();
    mtPopups.show(0, "Back to the track's own sample", 1);
    return true;
}

bool cGibGobHome::shaking(int track) const
{
    return s_shake.on && s_shake.track == track;
}

void cGibGobHome::startStarter(int choice)
{
    s_jobCount = 0;
    s_jobAt = 0;
    s_jobsLoaded = 0;
    const uint32_t seed = (uint32_t)s_clock * 2654435761u ^ (uint32_t)mtProject.values.globalTempo;
    Sequencer::strPattern* p = current();
    static const st::Role kRoles[4] = { st::kKick, st::kSnare, st::kClap, st::kHat };
    if (choice == st::kGarage)
    {
        // four BONOBONGO tracks: a kick, snare, clap and hat from the kits
        uint32_t rng = seed ? seed : 1u;
        for (int t = 0; t < 4; t++)
        {
            setTrackKind(p, t, TrackKind::Bongo);
            perc::Sound snd;
            st::bongoSound(kRoles[t], rng, snd);
            perc::setSound(t, snd);
        }
        perc::markChanged();
        newFileManager.setActualPatternStructChanged();
        return;
    }
    if (!borrowScratch())
        return;
    mtPopups.show(0, choice == st::kJungle ? "Finding a Think break..." : "Picking hip hop drums...", 1);
    s_picker.begin(choice == st::kJungle ? lib::kGenreJungle : lib::kGenreHiphop, seed);
    if (!offerIndex())
        offerFolders();
    if (choice == st::kJungle)
        addJob(0, s_picker.pick(st::kThink), true);
    else
        for (int t = 0; t < 4; t++)
            addJob(t, s_picker.pick(kRoles[t]), false);
    X = nullptr; // the samples load over it
    if (s_jobCount == 0)
    {
        mtPopups.show(0, choice == st::kJungle ? "No Think break found in the library" : "No drum samples found", 2);
        return;
    }
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP)
        sequencer.stop(); // sample memory moves around while loading
    if (startJob())
    {
        s_jobLoading = true;
        ip->blockAllInputs(); // nothing may touch sample memory while it loads
    }
}

// the loads, one after another (from update)
bool cGibGobHome::starterPoll()
{
    if (!s_jobLoading)
        return false;
    const uint8_t status = newFileManager.getStatus();
    if (status != fmImportSamplesEnd && status != fmImportSamplesError)
        return false;
    newFileManager.clearStatus();
    if (status == fmImportSamplesEnd)
        jobDone();
    while (++s_jobAt < s_jobCount)
        if (startJob())
            return true;
    s_jobLoading = false;
    ip->unblockAllInputs();
    char msg[48];
    if (s_jobCount == 1)
        snprintf(msg, sizeof(msg), s_jobsLoaded ? "Think break on track 1: 8 slices" : "Could not load the break");
    else
        snprintf(msg, sizeof(msg), "%d drum samples on tracks 1-4", s_jobsLoaded);
    mtPopups.show(0, msg, s_jobsLoaded ? 1 : 2);
    return true;
}
// ---------------------------------------------------------------------------
bool cGibGobHome::stepTrack() const
{
    return kindHasSteps(trackKind(current(), sel));
}

int cGibGobHome::page() const
{
    return cursor / kSteps;
}

// notes that belong to a step (within half a step of it)
int cGibGobHome::stepNotes(int t, int step, int* out, int maxOut)
{
    const Sequencer::strPattern* p = current();
    const int trackTicks = trackSteps(p, t) * kTicksPerStep;
    const int count = noteCount(p, t);
    int n = 0;
    for (int i = 0; i < count && n < maxOut; i++)
        if (belongsToStep(getNote(p, t, i).start, step, trackTicks))
            out[n++] = i;
    return n;
}

void cGibGobHome::update()
{
    perform::uiTick();
    // the help window's CPU figures, twice a second
    if (view->help.active && audioprof::enabled() && (uint32_t)s_clock - s_cpuShownAt >= 500)
    {
        s_cpuShownAt = (uint32_t)s_clock;
        audioprof::refresh();
        display.refreshControl(control);
    }
    if (starterPoll())
        refresh();
    if (shakePoll())
        refresh();
    if (shakeBusy())
        return;
    if (starterBusy())
        return;
    bool changed = recPoll();
    if (takeWhistleRequest())
    {
        // Rec held 1 s: a whistle take on this track, in its piano roll
        const TrackKind k = trackKind(current(), sel);
        if (k == TrackKind::Melodic || k == TrackKind::Stretch)
        {
            mtInterface.deactivateModule(this);
            pianoRoll.view.cursorTick = 0;
            mtInterface.activateModule(&pianoRoll, (uint32_t)sel | cPianoRoll::kOptionWhistle);
            return;
        }
        mtPopups.show(0, "Whistle: stand on a melodic track", 2);
    }
    if (auditionOffAt != 0 && (uint32_t)s_clock >= auditionOffAt)
    {
        auditionOffAt = 0;
        if (!held[sel])
            auditionOff(sel);
    }
    const bool steps = stepTrack() && !onName;
    // on a step, Insert held while playing plays the fill; on a name or notes, held: solo
    const bool fill = insertDown && steps && sequencer.isPlay();
    if (fill != g_fillActive)
    {
        g_fillActive = fill;
        changed = true;
    }
    if (insertDown && !insertUsed && !steps && (uint32_t)s_clock - insertAt >= kSoloHoldMs)
    {
        insertUsed = true;
        toggleSolo(sel);
    }
    const bool shiftNow = shiftActive();
    if (shiftNow != lastShift)
    {
        lastShift = shiftNow;
        param = kParamNone; // Shift changes what the coloured buttons do
        changed = true;
    }
    // redraw when something moved: a playhead, a light, an effect
    uint8_t sounding = 0, active = 0;
    for (int t = 0; t < kTracks; t++)
    {
        const int ph = playheadTick(t);
        const int st = ph < 0 ? -1 : ph / kTicksPerStep;
        if (st != lastPlay[t])
        {
            lastPlay[t] = st;
            changed = true;
        }
        if (isSounding(t))
            sounding |= (uint8_t)(1u << t);
    }
    for (int i = 0; i < 8; i++)
        if (perform::isHeld(i) || perform::engine().cellActive(i))
            active |= (uint8_t)(1u << i);
    if (changed || sounding != lastSounding || active != lastPerfActive || lastPattern != mtProject.values.actualPattern)
        refresh();
}

void cGibGobHome::refresh()
{
    Sequencer::strPattern* p = current();
    MainSeqView& v = *view;
    if (lastPattern != mtProject.values.actualPattern)
    {
        lastPattern = mtProject.values.actualPattern;
        adoptDefaults(p);
        if (perc::migratePattern(p)) // (a project from before BONOBONGO was a track type)
            markChanged();
    }
    sel = clampInt(sel, 0, kTracks - 1);
    const int selSteps = trackSteps(p, sel);
    cursor = clampInt(cursor, 0, selSteps - 1);
    const int first = page() * kSteps;
    const bool shift = shiftActive();
    v.shift = shift;
    v.fillOn = g_fillActive;
    v.sel = sel;
    v.cursor = onName ? -1 : cursor - first;
    v.firstStep = first;

    // ---- the rows ----
    uint8_t sounding = 0;
    for (int t = 0; t < kTracks; t++)
    {
        MainSeqRow& r = v.rows[t];
        const TrackKind kind = trackKind(p, t);
        char name[12];
        trackDisplayName(t, name, sizeof(name));
        snprintf(r.name, sizeof(r.name), "%s", kind == TrackKind::Bongo ? perc::sound(t).name : name);
        snprintf(r.tag, sizeof(r.tag), "%s", kindTag(kind));
        r.color = kindColor(kind);
        r.steps = kindHasSteps(kind);
        r.muted = mtProject.values.trackMute[t] != 0;
        r.soloed = soloTrack == t;
        r.sounding = isSounding(t);
        if (r.sounding)
            sounding |= (uint8_t)(1u << t);
        const int len = trackSteps(p, t);
        const int pages = (len + kSteps - 1) / kSteps;
        const int ph = playheadTick(t);
        const int playStep = ph < 0 ? -1 : (ph / kTicksPerStep) % len;
        // the selected track shows the cursor's page; the others the page they play (stopped: the same page)
        const int rowFirst = t == sel ? first : (playStep >= 0 ? (playStep / kSteps) * kSteps : (page() % pages) * kSteps);
        r.play = (int8_t)(playStep >= rowFirst && playStep < rowFirst + kSteps ? playStep - rowFirst : -1);
        r.exists = 0;
        for (int s = 0; s < kSteps; s++)
            if (rowFirst + s < len)
                r.exists |= (uint16_t)(1u << s);
        r.hit = r.fillOnly = r.noFill = 0;
        r.noteCount = 0;
        const int count = noteCount(p, t);
        const int trackTicks = len * kTicksPerStep;
        if (r.steps)
        {
            for (int i = 0; i < count; i++)
            {
                const Note n = getNote(p, t, i);
                const int step = ((n.start + kTicksPerStep / 2) / kTicksPerStep) % len;
                if (step < rowFirst || step >= rowFirst + kSteps || !belongsToStep(n.start, step, trackTicks))
                    continue;
                const uint16_t bit = (uint16_t)(1u << (step - rowFirst));
                if (r.hit & bit)
                    continue; // (the first note of the step tells its fill mark)
                r.hit |= bit;
                const int f = noteFill(n);
                if (f > 0)
                    r.fillOnly |= bit;
                else if (f < 0)
                    r.noFill |= bit;
            }
        }
        else
        {
            // the notes on the page, a quarter step at a time; high notes higher
            int lo = 127, hi = 0;
            for (int i = 0; i < count; i++)
            {
                const int pitch = getNote(p, t, i).pitch;
                lo = pitch < lo ? pitch : lo;
                hi = pitch > hi ? pitch : hi;
            }
            if (count == 0)
                lo = hi = 60;
            if (hi - lo < 12)
            {
                const int mid = (lo + hi) / 2;
                lo = clampInt(mid - 6, 0, 115);
                hi = lo + 12;
            }
            r.pitchLo = (uint8_t)lo;
            r.pitchHi = (uint8_t)hi;
            const int from = rowFirst * kTicksPerStep, to = (rowFirst + kSteps) * kTicksPerStep;
            for (int i = 0; i < count && r.noteCount < MainSeqRow::kMaxNotes; i++)
            {
                const Note n = getNote(p, t, i);
                const int a = n.start, b = n.start + (n.length > 0 ? n.length : 1);
                if (b <= from || a >= to)
                    continue;
                const int q0 = clampInt((a - from) / (kTicksPerStep / 4), 0, 63);
                const int q1 = clampInt((b - from + kTicksPerStep / 4 - 1) / (kTicksPerStep / 4), q0 + 1, 64);
                r.noteFrom[r.noteCount] = (uint8_t)q0;
                r.noteTo[r.noteCount] = (uint8_t)q1;
                r.notePitch[r.noteCount] = n.pitch;
                r.noteCount++;
            }
        }
    }
    lastSounding = sounding;

    // ---- the info strip: pattern, track, step, page; the coloured buttons' values ----
    const TrackKind selKind = trackKind(p, sel);
    const bool steps = kindHasSteps(selKind);
    const int pages = (selSteps + kSteps - 1) / kSteps;
    char nameBuf[12];
    trackDisplayName(sel, nameBuf, sizeof(nameBuf));
    // (the length is the Note box's value: no step count here, it ran into the boxes)
    // a pattern queued (Shift + Left / Right while playing): "Pat 1>2"
    char patBuf[12];
    const int queued = sequencer.sequencialSwitch_GetNext();
    if (queued > 0 && queued != mtProject.values.actualPattern)
        snprintf(patBuf, sizeof(patBuf), "%d>%d", mtProject.values.actualPattern, queued);
    else
        snprintf(patBuf, sizeof(patBuf), "%d", mtProject.values.actualPattern);
    if (onName || pages <= 1)
        snprintf(v.title, sizeof(v.title), "Pat %s   %d %s", patBuf, sel + 1, nameBuf);
    else
        snprintf(v.title, sizeof(v.title), "Pat %s   %d %s   page %d/%d", patBuf, sel + 1, nameBuf, page() + 1,
                 pages);
    snprintf(v.mode, sizeof(v.mode), "%s", recModeText());
    v.modeColor = color::kRec;
    for (int k = 0; k < 4; k++)
        v.cloudLabel[k][0] = v.cloudValue[k][0] = 0;
    int idx[kMaxNotes];
    const bool stepCtx = steps && !onName;
    v.fxMark = 0;
    v.fxList = -1;
    for (int s = 0; s < kSteps; s++)
        v.lockTop[s][0][0] = v.lockTop[s][1][0] = v.lockBot[s][0][0] = v.lockBot[s][1][0] = 0;
    for (int k = 0; k < 2; k++)
        v.labelTop[k][0] = v.labelBot[k][0] = 0;
    if (stepCtx)
    {
        const int t = sel;
        const TrackSettings settings = getSettings(p, t);
        const bool steps2 = drumStepsOn(p, t);
        const bool lockTrack = perc::playsPerc(t);
        snprintf(v.labelTop[0], sizeof(v.labelTop[0]), "%s", shift ? "ratchet" : "prob");
        snprintf(v.labelTop[1], sizeof(v.labelTop[1]), "%s", shift ? "sample" : "vel");
        snprintf(v.labelBot[0], sizeof(v.labelBot[0]), "%s", shift ? (lockTrack ? "lock1" : "fx1") : "nudge");
        snprintf(v.labelBot[1], sizeof(v.labelBot[1]), "%s", shift ? (lockTrack ? "lock2" : "fx2") : "pitch");
        // each step's values that differ from plain (and with Shift its ratchet, sample, effects)
        for (int s = 0; s < kSteps; s++)
        {
            const int step = first + s;
            if (step >= selSteps)
                continue;
            const StepFx sfx = stepFxFor(p, t, step);
            if (sfx.kind[0] || sfx.kind[1])
                v.fxMark |= (uint16_t)(1u << s);
            if (stepNotes(t, step, idx, 1) == 0)
                continue;
            const Note n = getNote(p, t, idx[0]);
            if (shift)
            {
                for (int k = 0; k < 2; k++)
                    if (sfx.kind[k] != kStepFxOff)
                        snprintf(v.lockBot[s][k], sizeof(v.lockBot[s][k]), "%s",
                                 sfx.set == kStepFxSetLocks ? perc::lockShort(sfx.kind[k], perc::sound(t).type)
                                                            : kStepFxShort[sfx.kind[k]]);
                if (!steps2)
                    continue;
                const int hits = kRatchetHits[noteRatchet(n)];
                const int span = clampInt((n.length + kTicksPerStep / 2) / kTicksPerStep, 1, 8);
                if (hits > 1)
                    snprintf(v.lockTop[s][0], sizeof(v.lockTop[s][0]), span > 1 ? "x%d/%d" : "x%d", hits, span);
                if (noteSample(n) > 0 && altSample(p, t, noteSample(n)) >= 0)
                    snprintf(v.lockTop[s][1], sizeof(v.lockTop[s][1]), "S%d", noteSample(n));
                continue;
            }
            if (noteCond(n) >= 0)
                snprintf(v.lockTop[s][0], sizeof(v.lockTop[s][0]), "%d:%d", kCondA[noteCond(n)], kCondB[noteCond(n)]);
            else if (n.chance() < 100)
                snprintf(v.lockTop[s][0], sizeof(v.lockTop[s][0]), "%d%%", n.chance());
            if (n.velocity != 100)
                snprintf(v.lockTop[s][1], sizeof(v.lockTop[s][1]), "%d", n.velocity);
            const int nud = stepOffset(n.start, step, selSteps * kTicksPerStep);
            if (nud != 0)
                snprintf(v.lockBot[s][0], sizeof(v.lockBot[s][0]), "%+d", nud);
            if (n.pitch != settings.baseNote)
                snprintf(v.lockBot[s][1], sizeof(v.lockBot[s][1]), "%+d", (int)n.pitch - (int)settings.baseNote);
        }
        static const char* const kNames[4] = { "prob", "vel", "nudge", "pitch" };
        static const char* const kShiftNames[4] = { "ratchet", "sample", "fx1", "fx2" };
        for (int k = 0; k < 4; k++)
        {
            snprintf(v.cloudLabel[k], sizeof(v.cloudLabel[k]), "%s",
                     shift ? (lockTrack && k >= 2 ? (k == 2 ? "lock1" : "lock2") : kShiftNames[k]) : kNames[k]);
            snprintf(v.cloudValue[k], sizeof(v.cloudValue[k]), "-");
        }
        if (stepNotes(t, cursor, idx, 1) > 0)
        {
            const Note n = getNote(p, t, idx[0]);
            if (shift)
            {
                const int hits = steps2 ? kRatchetHits[noteRatchet(n)] : 1;
                const int span = clampInt((n.length + kTicksPerStep / 2) / kTicksPerStep, 1, 8);
                if (hits > 1)
                    snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "x%d %dst", hits, span);
                else
                    snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "off");
                const int k = steps2 ? noteSample(n) : 0;
                const int ins = k > 0 && altSample(p, t, k) >= 0 ? altSample(p, t, k) : getSound(p, t);
                char nm[20];
                gibgobSoundName((uint8_t)ins, nm, sizeof(nm));
                snprintf(v.cloudValue[1], sizeof(v.cloudValue[1]), "%.9s", nm);
                const StepFx fx = stepFxFor(p, t, cursor);
                for (int k2 = 0; k2 < 2; k2++)
                    if (fx.kind[k2] != kStepFxOff)
                        stepFxText(t, fx, k2, v.cloudValue[2 + k2], sizeof(v.cloudValue[2 + k2]));
            }
            else
            {
                const int f = noteFill(n);
                if (f != 0)
                    snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "%s", f > 0 ? "FILL" : "NO FILL");
                else if (noteCond(n) >= 0)
                    snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "%d:%d", kCondA[noteCond(n)], kCondB[noteCond(n)]);
                else
                    snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "%d%%", n.chance());
                snprintf(v.cloudValue[1], sizeof(v.cloudValue[1]), "%d", n.velocity);
                snprintf(v.cloudValue[2], sizeof(v.cloudValue[2]), "%+d",
                         stepOffset(n.start, cursor, selSteps * kTicksPerStep));
                snprintf(v.cloudValue[3], sizeof(v.cloudValue[3]), "%s", mtNotes[clampInt(n.pitch, 0, 127)]);
            }
        }
        // Shift + FX1 / FX2 held: the effect (BONOBONGO: lock) list
        if (param == kParamFx1 || param == kParamFx2)
        {
            const int k = param == kParamFx1 ? 0 : 1;
            v.fxList = 2 + k;
            const StepFx fx = stepFxFor(p, t, cursor);
            if (fx.set == kStepFxSetLocks)
            {
                const int type = perc::sound(t).type;
                uint8_t kinds[perc::kLockKinds];
                v.fxCount = lockList(type, kinds);
                v.fxCount = v.fxCount > MainSeqView::kFxListMax ? MainSeqView::kFxListMax : v.fxCount;
                v.fxSel = 0;
                for (int i = 0; i < v.fxCount; i++)
                {
                    v.fxNames[i] = perc::lockName(kinds[i], type);
                    if (kinds[i] == fx.kind[k])
                        v.fxSel = i;
                }
            }
            else
            {
                v.fxCount = kStepFxCount > MainSeqView::kFxListMax ? MainSeqView::kFxListMax : kStepFxCount;
                for (int i = 0; i < v.fxCount; i++)
                    v.fxNames[i] = kStepFxNames[i];
                v.fxSel = fx.kind[k];
            }
        }
        v.cloudLit = (param == kParamProb || param == kParamRatchet)     ? 0
                     : (param == kParamStepVel || param == kParamSample) ? 1
                     : (param == kParamNudge || param == kParamFx1)      ? 2
                     : (param == kParamStepPitch || param == kParamFx2)  ? 3
                                                                         : -1;
    }
    else
    {
        // the track: its length, the top row's velocity, its sound, its note (Shift: the pattern's)
        if (shift)
        {
            snprintf(v.cloudLabel[0], sizeof(v.cloudLabel[0]), "All len");
            snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "%d", patternSteps(p));
            snprintf(v.cloudLabel[2], sizeof(v.cloudLabel[2]), "BPM");
            snprintf(v.cloudValue[2], sizeof(v.cloudValue[2]), "%d", (int)(mtProject.values.globalTempo + 0.5f));
            snprintf(v.cloudLabel[3], sizeof(v.cloudLabel[3]), "Swing");
            snprintf(v.cloudValue[3], sizeof(v.cloudValue[3]), "%d%%", patternSwing(p));
        }
        else
        {
            char sound[12];
            gibgobSoundName(getSound(p, sel), sound, sizeof(sound));
            snprintf(v.cloudLabel[0], sizeof(v.cloudLabel[0]), "Len");
            snprintf(v.cloudValue[0], sizeof(v.cloudValue[0]), "%d", selSteps);
            snprintf(v.cloudLabel[1], sizeof(v.cloudLabel[1]), "Vel");
            snprintf(v.cloudValue[1], sizeof(v.cloudValue[1]), "%d", velocity);
            snprintf(v.cloudLabel[2], sizeof(v.cloudLabel[2]), "Snd");
            snprintf(v.cloudValue[2], sizeof(v.cloudValue[2]), "%.7s",
                     selKind == TrackKind::Bongo ? perc::sound(sel).name : sound);
            snprintf(v.cloudLabel[3], sizeof(v.cloudLabel[3]), "Note");
            snprintf(v.cloudValue[3], sizeof(v.cloudValue[3]), "%s", mtNotes[clampInt(laneNote(p, sel), 0, 127)]);
        }
        v.cloudLit = (param == kParamLength || param == kParamAllLength) ? 0
                     : param == kParamVelocity                          ? 1
                     : (param == kParamSound || param == kParamTempo)   ? 2
                     : (param == kParamPitch || param == kParamSwing)   ? 3
                                                                        : -1;
    }

    // ---- the button bar: the tracks (Shift: the CHIMP OUT effects) ----
    uint8_t active = 0;
    for (int i = 0; i < 8; i++)
    {
        const bool on = perform::isHeld(i) || perform::engine().cellActive(i);
        if (on)
            active |= (uint8_t)(1u << i);
        if (shift)
        {
            const perform::Cell cell = perform::getLiveCell(i);
            performBarLabel(cell.fx, cell.p, barText[i], sizeof(s_barText[i]));
            v.bar.fill[i] = cell.fx == perform::kFxOff ? 0x3C3C42 : performFxColor(cell.fx);
            v.bar.highlighted[i] = on;
        }
        else
        {
            snprintf(barText[i], sizeof(s_barText[i]), "%.10s", v.rows[i].name);
            v.bar.fill[i] = v.rows[i].muted ? 0x3C3C42 : v.rows[i].color;
            v.bar.highlighted[i] = (v.rows[i].sounding && !v.rows[i].muted) || held[i];
        }
        v.bar.text[i] = barText[i];
    }
    lastPerfActive = active;
    display.refreshControl(control);
}

// ---------------------------------------------------------------------------
// actions
void cGibGobHome::selectTrack(int delta)
{
    const int next = clampInt(sel + delta, 0, kTracks - 1);
    if (next == sel)
        return;
    if (shaking(sel))
        shakeBack(true); // moved on without keeping it
    auditionOff(sel);
    sel = next;
    // the same step if the track has it
    cursor = clampInt(cursor, 0, trackSteps(current(), sel) - 1);
    if (param != kParamNone)
        param = kParamNone; // (step and track values are different buttons)
    refresh();
}

void cGibGobHome::moveCursor(int delta)
{
    // Left from step 1: onto the track name (Middle there: its settings)
    if (onName)
    {
        if (delta > 0)
        {
            onName = false;
            cursor = 0;
        }
        refresh();
        return;
    }
    if (delta == -1 && cursor == 0)
    {
        onName = true;
        param = kParamNone;
        refresh();
        return;
    }
    const int steps = trackSteps(current(), sel);
    cursor = clampInt(cursor + delta, 0, steps - 1);
    refresh();
}

void cGibGobHome::middle()
{
    if (shaking(sel))
    {
        shakeKeep();
        return;
    }
    if (onName)
        openTrackPage(); // the track's settings
    else if (stepTrack())
        toggleStep(cursor); // that hit on / off
    else
        openPianoRoll(); // the notes, at the cursor
}

void cGibGobHome::openPianoRoll()
{
    const int t = sel;
    mtInterface.deactivateModule(this);
    pianoRoll.view.cursorTick = cursor * kTicksPerStep;
    mtInterface.activateModule(&pianoRoll, (uint32_t)t);
}

void cGibGobHome::openTrackPage()
{
    const uint32_t options = cGibGobPages::makeOptions(cGibGobPages::kPageTrack, cGibGobPages::kFromHome, sel);
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobPages, options);
}

void cGibGobHome::openSong()
{
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobSong, homeOptions(sel));
}

void cGibGobHome::openClipLaunch()
{
    patternHeld = false;
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobSong, homeOptions(sel) | cGibGobSong::kOptLaunch);
}

void cGibGobHome::toggleStep(int step)
{
    const int t = sel;
    Sequencer::strPattern* p = current();
    const int steps = trackSteps(p, t);
    if (step < 0 || step >= steps)
        return;
    beginEdit(kEditStep);
    int idx[kMaxNotes];
    const int n = stepNotes(t, step, idx, kMaxNotes);
    if (n > 0)
    {
        for (int i = n - 1; i >= 0; i--)
            removeNote(p, t, idx[i]);
        setStepFx(p, t, step, StepFx{ { kStepFxOff, kStepFxOff }, { 0, 0 }, kStepFxSetSample }); // its effects go with it
    }
    else
    {
        const TrackSettings settings = getSettings(p, t);
        Note note{};
        note.start = (uint16_t)startFromOffset(step, 0, steps * kTicksPerStep);
        note.length = (uint16_t)kTicksPerStep;
        note.pitch = settings.baseNote;
        note.velocity = 100;
        if (addNote(p, t, note) < 0)
        {
            mtPopups.show(0, "Track is full (251 notes)", 1);
        }
        else if (!sequencer.isPlay())
        {
            auditionOn(t, note.pitch, note.velocity);
            auditionOffAt = (uint32_t)s_clock + 150;
        }
    }
    cursor = step;
    markChanged();
    refresh();
}

void cGibGobHome::deleteStep()
{
    const int t = sel;
    Sequencer::strPattern* p = current();
    int idx[kMaxNotes];
    const int n = stepNotes(t, cursor, idx, kMaxNotes);
    if (n == 0)
        return;
    beginEdit(kEditStep);
    for (int i = n - 1; i >= 0; i--)
        removeNote(p, t, idx[i]);
    setStepFx(p, t, cursor, StepFx{ { kStepFxOff, kStepFxOff }, { 0, 0 }, kStepFxSetSample });
    markChanged();
    refresh();
}

void cGibGobHome::clearTrack()
{
    beginEdit(kEditClear);
    stopTrack(sel);
    clearNotes(current(), sel);
    clearAllStepFx(current(), sel); // the steps' effects too
    markChanged();
    mtPopups.show(0, "Track cleared", 1);
    refresh();
}

void cGibGobHome::duplicate()
{
    Sequencer::strPattern* p = current();
    beginEdit(kEditDuplicate);
    if (duplicateTrack(p, sel))
    {
        markChanged();
        char msg[40];
        snprintf(msg, sizeof(msg), "Track %d duplicated: %d steps", sel + 1, trackSteps(p, sel));
        mtPopups.show(0, msg, 1);
    }
    else
    {
        mtPopups.show(0, "Can't duplicate: max 128 steps / 251 notes", 2);
    }
    refresh();
}

void cGibGobHome::toggleMute(int track)
{
    soloTrack = -1; // a mute by hand ends the solo (the mutes stay as they are now)
    mtProject.values.trackMute[track] = !mtProject.values.trackMute[track];
    engine.muteTrack((uint8_t)track, mtProject.values.trackMute[track]);
    if (mtProject.values.trackMute[track])
        stopTrack(track);
    newFileManager.setProjectStructChanged();
    refresh();
}

void cGibGobHome::toggleSolo(int track)
{
    if (soloTrack < 0)
    {
        // solo: every other track muted, their mutes remembered
        for (int t = 0; t < kTracks; t++)
            muteBeforeSolo[t] = mtProject.values.trackMute[t];
    }
    if (soloTrack == track)
    {
        // un-solo: the mutes as they were
        for (int t = 0; t < kTracks; t++)
        {
            mtProject.values.trackMute[t] = muteBeforeSolo[t];
            engine.muteTrack((uint8_t)t, muteBeforeSolo[t]);
            if (muteBeforeSolo[t])
                stopTrack(t);
        }
        soloTrack = -1;
    }
    else
    {
        for (int t = 0; t < kTracks; t++)
        {
            const uint8_t m = t == track ? 0 : 1;
            mtProject.values.trackMute[t] = m;
            engine.muteTrack((uint8_t)t, m);
            if (m)
                stopTrack(t);
        }
        soloTrack = track;
    }
    newFileManager.setProjectStructChanged();
    refresh();
}

// the held coloured button's value: a step's (on a step track's step) or the track's
void cGibGobHome::changeParam(int dir, bool big)
{
    if (param >= kParamLength && param <= kParamSwing)
    {
        changeTrackParam(dir, big);
        return;
    }
    const int t = sel;
    Sequencer::strPattern* p = current();
    int idx[kMaxNotes];
    const int n = stepNotes(t, cursor, idx, kMaxNotes);
    if (n == 0)
    {
        mtPopups.show(0, "No hit on this step (Middle adds one)", 1);
        return;
    }
    if (param == kParamRatchet || param == kParamSample)
    {
        changeDrumStep(t, idx, n, dir, big);
        return;
    }
    if (param == kParamFx1 || param == kParamFx2)
    {
        changeStepFx(dir, big);
        return;
    }
    const int trackTicks = trackSteps(p, t) * kTicksPerStep;
    beginEdit(kEditParam);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, t, idx[i]);
        switch (param)
        {
            case kParamProb:
            {
                // 0 .. 100 %, then on up the trig conditions 1:2, 2:2, 1:3 .. 8:8
                const int cond = noteCond(note);
                if (cond >= 0)
                {
                    const int next = cond + dir * (big ? 4 : 1);
                    if (next < 0)
                        note.setChance(100);
                    else
                        setNoteCond(note, next >= kCondCount ? kCondCount - 1 : next);
                }
                else if (dir > 0 && note.chance() >= 100 && noteFill(note) == 0)
                    setNoteCond(note, 0);
                else
                    note.setChance(note.chance() + dir * (big ? 25 : 5)); // ends a fill mark
                break;
            }
            case kParamStepVel: note.velocity = (uint8_t)clampInt(note.velocity + dir * (big ? 10 : 1), 1, 127); break;
            case kParamNudge:
            {
                // half a step early or late; step 1 may go early into the track's end
                const int off = clampInt(stepOffset(note.start, cursor, trackTicks) + dir * (big ? 6 : 1),
                                         -(kTicksPerStep / 2), kTicksPerStep / 2 - 1);
                note.start = (uint16_t)startFromOffset(cursor, off, trackTicks);
                break;
            }
            case kParamStepPitch: note.pitch = (uint8_t)clampInt(note.pitch + dir * (big ? 12 : 1), 0, 127); break;
            default: break;
        }
        setNote(p, t, idx[i], note);
    }
    if (param == kParamStepPitch && !sequencer.isPlay())
    {
        const Note note = getNote(p, t, idx[0]);
        auditionOn(t, note.pitch, note.velocity);
        auditionOffAt = (uint32_t)s_clock + 200;
    }
    markChanged();
    refresh();
}

// the track's values (on its name, or on a piano-roll track)
void cGibGobHome::changeTrackParam(int dir, bool big)
{
    Sequencer::strPattern* p = current();
    switch (param)
    {
        case kParamLength:
        {
            beginEdit(kEditLength);
            const int steps = trackSteps(p, sel);
            setTrackSteps(p, sel, big ? snapLength(steps, dir) : clampInt(steps + dir, 1, kMaxTrackSteps));
            markChanged();
            break;
        }
        case kParamAllLength:
        {
            const int steps = patternSteps(p);
            const int target = big ? snapLength(steps, dir) : clampInt(steps + dir, 1, kMaxTrackSteps);
            beginEdit(kEditLength);
            for (int t = 0; t < kTracks; t++)
                setTrackSteps(p, t, target);
            markChanged();
            break;
        }
        case kParamVelocity: velocity = clampInt(velocity + (big ? dir * 10 : dir), 1, 127); break;
        case kParamSound:
        {
            if (perc::playsPerc(sel))
            {
                mtPopups.show(0, "BONOBONGO: its sound on button 2", 1);
                return;
            }
            int instr = getSound(p, sel);
            for (int tries = 0; tries < kTotalInstrumentsCount; tries++)
            {
                instr = (instr + dir + kTotalInstrumentsCount) % kTotalInstrumentsCount;
                if (soundUsable(instr))
                    break;
            }
            if (!soundUsable(instr))
            {
                mtPopups.show(0, "No sounds loaded yet", 1);
                return;
            }
            beginEdit(kEditSound);
            auditionOff(sel);
            stopTrack(sel);
            setSound(p, sel, (uint8_t)instr);
            markChanged();
            break;
        }
        case kParamPitch:
        {
            beginEdit(kEditParam);
            TrackSettings s = getSettings(p, sel);
            s.baseNote = (uint8_t)clampInt(s.baseNote + (big ? dir * 12 : dir), 0, 127);
            setSettings(p, sel, s);
            markChanged();
            if (!sequencer.isPlay())
            {
                auditionOn(sel, s.baseNote, (uint8_t)velocity);
                auditionOffAt = (uint32_t)s_clock + 200;
            }
            break;
        }
        case kParamTempo:
        {
            if (!sequencer.isSetInternalClock())
            {
                mtPopups.show(0, "Tempo follows the external clock", 1);
                return;
            }
            float t = (float)(int)(mtProject.values.globalTempo + 0.5f) + (float)(big ? dir * 10 : dir);
            t = t < Sequencer::MIN_TEMPO ? Sequencer::MIN_TEMPO : (t > Sequencer::MAX_TEMPO ? Sequencer::MAX_TEMPO : t);
            mtProject.values.globalTempo = t;
            newFileManager.setProjectStructChanged();
            break;
        }
        case kParamSwing:
            beginEdit(kEditParam);
            setPatternSwing(p, patternSwing(p) + (big ? dir * 5 : dir));
            markChanged();
            break;
        default: return;
    }
    refresh();
}

// stopped: a BONOBONGO lock just changed plays the step's hit with it
void cGibGobHome::previewLocks(const StepFx& fx)
{
    const int t = sel;
    if (fx.set != kStepFxSetLocks || sequencer.isPlay())
        return;
    int idx[kMaxNotes];
    if (stepNotes(t, cursor, idx, 1) == 0)
        return;
    const Note n = getNote(current(), t, idx[0]);
    const uint8_t locks[4] = { fx.kind[0], fx.value[0], fx.kind[1], fx.value[1] };
    perc::play(t, n.velocity, 60 + (int)n.pitch - (int)laneNote(current(), t), locks);
}

// Shift + FX1 / FX2 held, +/-: how much of the step's effect (big: 10 at a time)
void cGibGobHome::changeStepFx(int dir, bool big)
{
    const int t = sel;
    Sequencer::strPattern* p = current();
    const int k = param == kParamFx1 ? 0 : 1;
    StepFx fx = stepFxFor(p, t, cursor);
    const bool locks = fx.set == kStepFxSetLocks;
    if (fx.kind[k] == kStepFxOff)
    {
        mtPopups.show(0, locks ? "Up/Down: pick a lock first" : "Up/Down: pick an effect first", 1);
        return;
    }
    const int lo = locks ? 0 : stepFxMin(fx.kind[k]);
    const int hi = locks ? perc::lockMax(fx.kind[k], perc::sound(t).type) : stepFxMax(fx.kind[k]);
    const int val = clampInt((int)fx.value[k] + dir * (big ? (locks ? 8 : 10) : 1), lo, hi);
    if (val == fx.value[k])
        return;
    beginEdit(kEditParam);
    enableDrumSteps(p, t); // (the step's effects play with the track's per-step data)
    fx.value[k] = (uint8_t)val;
    setStepFx(p, t, cursor, fx);
    markChanged();
    previewLocks(fx);
    refresh();
}

// Shift + FX1 / FX2 held, Up / Down: the effect on the step (BONOBONGO: the lock)
void cGibGobHome::pickStepFx(int dir)
{
    const int t = sel;
    if (onName || !stepTrack())
        return;
    Sequencer::strPattern* p = current();
    int idx[kMaxNotes];
    if (stepNotes(t, cursor, idx, 1) == 0)
    {
        mtPopups.show(0, "No hit on this step (Middle adds one)", 1);
        return;
    }
    const int k = param == kParamFx1 ? 0 : 1;
    StepFx fx = stepFxFor(p, t, cursor);
    int kind;
    if (fx.set == kStepFxSetLocks)
    {
        // the next lock its voice type has; a new lock starts where the sound has it
        const perc::Sound& snd = perc::sound(t);
        uint8_t kinds[perc::kLockKinds];
        const int n = lockList(snd.type, kinds);
        int at = 0;
        for (int i = 0; i < n; i++)
            if (kinds[i] == fx.kind[k])
                at = i;
        kind = kinds[clampInt(at + dir, 0, n - 1)];
        if (kind == fx.kind[k])
            return;
        fx.value[k] = kind == perc::kLockOff ? 0 : (uint8_t)perc::lockValueOf(kind, snd);
    }
    else
    {
        kind = clampInt((int)fx.kind[k] + dir, kStepFxOff, kStepFxCount - 1);
        if (kind == fx.kind[k])
            return;
        fx.value[k] = kind == kStepFxOff ? 0 : (uint8_t)stepFxDefault(kind);
    }
    beginEdit(kEditParam);
    enableDrumSteps(p, t);
    fx.kind[k] = (uint8_t)kind;
    setStepFx(p, t, cursor, fx);
    markChanged();
    previewLocks(fx);
    refresh();
}

// Shift + Note: the ratchet (small +/- its speed, big +/- how many steps it lasts);
// Shift + Instr: the step's sample (the track's own or up to 3 more)
void cGibGobHome::changeDrumStep(int t, const int* idx, int n, int dir, bool big)
{
    Sequencer::strPattern* p = current();
    const int trackTicks = trackSteps(p, t) * kTicksPerStep;
    Note first = getNote(p, t, idx[0]);
    if (param == kParamSample)
    {
        if (perc::playsPerc(t))
        {
            mtPopups.show(0, "BONOBONGO plays no samples", 1);
            return;
        }
        // the next loaded sample, from the one the step plays now
        const int k = noteSample(first);
        int ins = k > 0 && altSample(p, t, k) >= 0 ? altSample(p, t, k) : getSound(p, t);
        int found = -1;
        for (int tries = 1; tries <= 48 && found < 0; tries++)
        {
            const int c = ((ins + dir * tries) % 48 + 48) % 48;
            if (isSampleInstrument(c) && mtProject.instrument[c].isActive == 1)
                found = c;
        }
        if (found < 0)
            return;
        beginEdit(kEditParam);
        enableDrumSteps(p, t);
        const int slot = altSlotFor(p, t, (uint8_t)found);
        if (slot < 0)
        {
            mtPopups.show(0, "3 extra samples per track: all in use", 1);
            refresh();
            return;
        }
        for (int i = 0; i < n; i++)
        {
            Note note = getNote(p, t, idx[i]);
            setNoteSample(note, slot);
            setNote(p, t, idx[i], note);
        }
        if (!sequencer.isPlay())
        {
            auditionSample(t, (uint8_t)found, first.pitch, first.velocity);
            auditionOffAt = (uint32_t)s_clock + 200;
        }
    }
    else
    {
        beginEdit(kEditParam);
        enableDrumSteps(p, t);
        for (int i = 0; i < n; i++)
        {
            Note note = getNote(p, t, idx[i]);
            int r = noteRatchet(note);
            int span = clampInt((note.length + kTicksPerStep / 2) / kTicksPerStep, 1, 8);
            if (big)
                span = clampInt(span + dir, 1, 8); // its length in steps
            else
                r = clampInt(r + dir, 0, kRatchetCount - 1); // its speed
            if (r == 0)
                span = 1; // no ratchet: a plain hit
            span = clampInt(span, 1, trackTicks / kTicksPerStep - cursor); // not past the end of the track
            setNoteRatchet(note, r);
            note.length = (uint16_t)(span * kTicksPerStep);
            setNote(p, t, idx[i], note);
        }
    }
    markChanged();
    refresh();
}

// Insert + plus / minus: the step plays only in fills / is left out of fills
void cGibGobHome::markFill(int fill)
{
    const int t = sel;
    Sequencer::strPattern* p = current();
    int idx[kMaxNotes];
    const int n = stepNotes(t, cursor, idx, kMaxNotes);
    if (n == 0)
    {
        mtPopups.show(0, "No hit on this step (Middle adds one)", 1);
        return;
    }
    beginEdit(kEditFill);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, t, idx[i]);
        setNoteFill(note, fill);
        setNote(p, t, idx[i], note);
    }
    markChanged();
    refresh();
}

// Insert tapped on a marked step: the mark goes
void cGibGobHome::clearFillMark()
{
    const int t = sel;
    Sequencer::strPattern* p = current();
    int idx[kMaxNotes];
    const int n = stepNotes(t, cursor, idx, kMaxNotes);
    bool any = false;
    for (int i = 0; i < n; i++)
        any = any || noteFill(getNote(p, t, idx[i])) != 0;
    if (!any)
        return;
    beginEdit(kEditFill);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, t, idx[i]);
        if (noteFill(note) != 0)
        {
            setNoteFill(note, 0);
            setNote(p, t, idx[i], note);
        }
    }
    markChanged();
    refresh();
}

// Copy on a step: that step (its notes and its effects)
void cGibGobHome::copyStep()
{
    const int t = sel;
    const Sequencer::strPattern* p = current();
    const int steps = trackSteps(p, t);
    if (cursor < 0 || cursor >= steps)
        return;
    int idx[kStepClipNotes];
    const int n = stepNotes(t, cursor, idx, kStepClipNotes);
    for (int i = 0; i < n; i++)
    {
        Note note = getNote(p, t, idx[i]);
        note.start = (uint16_t)(stepOffset(note.start, cursor, steps * kTicksPerStep) + kTicksPerStep);
        note.flags &= (uint8_t)~kNoteFlagSelected;
        s_stepClip.note[i] = note;
    }
    s_stepClip.count = n;
    s_stepClip.fx = getStepFx(p, t, cursor);
    s_stepClip.full = true;
    char text[48];
    snprintf(text, sizeof(text), "Step %d copied (Shift + Copy: paste)", cursor + 1);
    mtPopups.show(0, text, 1);
}

// Shift + Copy on a step: the copied step onto this one
void cGibGobHome::pasteStep()
{
    const int t = sel;
    if (!s_stepClip.full)
    {
        mtPopups.show(0, "Nothing copied yet (Copy on a step)", 1);
        return;
    }
    Sequencer::strPattern* p = current();
    const int steps = trackSteps(p, t);
    if (cursor < 0 || cursor >= steps)
        return;
    beginEdit(kEditPaste);
    int idx[kMaxNotes];
    const int had = stepNotes(t, cursor, idx, kMaxNotes);
    for (int i = had - 1; i >= 0; i--)
        removeNote(p, t, idx[i]);
    bool full = false;
    for (int i = 0; i < s_stepClip.count; i++)
    {
        Note note = s_stepClip.note[i];
        note.start = (uint16_t)startFromOffset(cursor, (int)note.start - kTicksPerStep, steps * kTicksPerStep);
        if (addNote(p, t, note) < 0)
            full = true;
    }
    setStepFx(p, t, cursor, s_stepClip.fx);
    if (s_stepClip.fx.kind[0] || s_stepClip.fx.kind[1])
        enableDrumSteps(p, t);
    markChanged();
    char text[48];
    snprintf(text, sizeof(text), full ? "Track is full" : "Pasted on step %d", cursor + 1);
    mtPopups.show(0, text, 1);
    refresh();
}

// Copy on the track's name: the 16 steps on screen of the selected step track
void cGibGobHome::copyPage()
{
    const int t = sel;
    const Sequencer::strPattern* p = current();
    const int steps = trackSteps(p, t);
    const int first = page() * kSteps;
    int idx[kMaxNotes];
    for (int s = 0; s < kSteps; s++)
    {
        s_clip.has[s] = false;
        const int step = first + s;
        if (step < steps && stepNotes(t, step, idx, 1) > 0)
        {
            Note n = getNote(p, t, idx[0]);
            n.start = (uint16_t)(stepOffset(n.start, step, steps * kTicksPerStep) + kTicksPerStep);
            n.flags &= (uint8_t)~kNoteFlagSelected;
            s_clip.note[s] = n;
            s_clip.has[s] = true;
        }
        s_clip.fx[s] = step < steps ? getStepFx(p, t, step) : StepFx{ { kStepFxOff, kStepFxOff }, { 0, 0 }, kStepFxSetSample };
    }
    s_clip.full = true;
    mtPopups.show(0, "16 steps copied (Shift + Copy: paste)", 1);
}

// Shift + Copy: the copied steps over the 16 on screen (of any step track)
void cGibGobHome::pastePage()
{
    const int t = sel;
    if (!s_clip.full)
    {
        mtPopups.show(0, "Nothing copied yet (Copy)", 1);
        return;
    }
    Sequencer::strPattern* p = current();
    const int steps = trackSteps(p, t);
    const int first = page() * kSteps;
    beginEdit(kEditPaste);
    int idx[kMaxNotes];
    bool full = false;
    for (int s = 0; s < kSteps; s++)
    {
        const int step = first + s;
        if (step >= steps)
            break;
        const int n = stepNotes(t, step, idx, kMaxNotes);
        for (int i = n - 1; i >= 0; i--)
            removeNote(p, t, idx[i]);
        if (s_clip.has[s])
        {
            Note note = s_clip.note[s];
            note.start = (uint16_t)startFromOffset(step, (int)note.start - kTicksPerStep, steps * kTicksPerStep);
            if (addNote(p, t, note) < 0)
                full = true;
        }
        setStepFx(p, t, step, s_clip.fx[s]);
        if (s_clip.fx[s].kind[0] || s_clip.fx[s].kind[1])
            enableDrumSteps(p, t);
    }
    markChanged();
    mtPopups.show(0, full ? "Track is full: not every step pasted" : "16 steps pasted", 1);
    refresh();
}

// the next / previous pattern: playing, it comes in when the one playing ends (pressed again: the
// one after that); stopped, right away
void cGibGobHome::changePattern(int delta)
{
    patternUsed = true;
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP)
    {
        sequencer.instantSwitchCancel();
        sequencer.sequencialSwitch_changeNextPattern((int8_t)delta);
        if (sequencer.sequencialSwitch_GetNext() == mtProject.values.actualPattern)
            sequencer.sequencialSwitch_Reset(); // back to the one playing: nothing queued
        else
            sequencer.sequencialSwitch_SetReady();
        refresh();
        return;
    }
    const int target = clampInt(mtProject.values.actualPattern + delta, PATTERN_INDEX_MIN, PATTERN_INDEX_MAX);
    if (target == mtProject.values.actualPattern)
        return;
    releaseAllButtons();
    stopAll();
    // same sequence the stock pattern editor uses
    sequencer.sequencialSwitch_Reset();
    newFileManager.saveWorkspacePatternNow(mtProject.values.actualPattern);
    mtProject.values.actualPattern = (uint8_t)target;
    newFileManager.loadWorkspacePatternNow(mtProject.values.actualPattern);
    sequencer.switchRamPatternsNow();
    refresh();
}

// a top button held, +/- or Up / Down: its track is the next / previous kind
bool cGibGobHome::cycleKind(int dir)
{
    const int t = heldTrack();
    if (t < 0)
        return false;
    heldUsed[t] = true;
    auditionOff(t);
    if (heldRecording[t])
    {
        liveRecordOff(t, &heldPitch[t], 1);
        heldRecording[t] = false;
    }
    Sequencer::strPattern* p = current();
    const TrackKind was = trackKind(p, t);
    const TrackKind next = nextKind(p, t, dir);
    char msg[48];
    if (next == was)
        snprintf(msg, sizeof(msg), "Track %d: Slice and Stretch need a sample", t + 1);
    else if (!setTrackKind(p, t, next))
        snprintf(msg, sizeof(msg), "Track %d: the sample is too big for %s", t + 1, kTrackKindNames[(int)next]);
    else
    {
        snprintf(msg, sizeof(msg), "Track %d: %s", t + 1, kTrackKindNames[(int)next]);
        markChanged();
        newFileManager.setProjectStructChanged();
    }
    mtPopups.show(0, msg, 1);
    if (t == sel)
        param = kParamNone;
    refresh();
    return true;
}

void cGibGobHome::trackButton(int track, bool pressed)
{
    // Shift + top row: CHIMP OUT, held as long as the button is
    if (pressed && shiftActive())
    {
        perfHeld[track] = true;
        perform::press(track);
        refresh();
        return;
    }
    if (!pressed && perfHeld[track])
    {
        perfHeld[track] = false;
        perform::release(track);
        refresh();
        return;
    }
    if (!pressed)
    {
        if (!held[track])
            return;
        held[track] = false;
        heldUsed[track] = false;
        auditionOff(track);
        if (heldRecording[track])
        {
            liveRecordOff(track, &heldPitch[track], 1);
            heldRecording[track] = false;
            markChanged();
        }
        refresh();
        return;
    }

    // top row: play the track; with Rec on (and playing) it is recorded
    Sequencer::strPattern* p = current();
    uint8_t pitch = laneNote(p, track);
    held[track] = true;
    heldUsed[track] = false;
    heldPitch[track] = pitch;
    auditionOn(track, pitch, (uint8_t)velocity);

    if (g_recArmed && sequencer.isPlay())
    {
        // piano-roll tracks record how long the button is held, step tracks a hit
        const bool hold = !kindHasSteps(trackKind(p, track)) && !isSliceTrack(p, track);
        beginEdit(kEditRecord);
        if (liveRecordOn(track, &pitch, 1, (uint8_t)velocity, hold))
        {
            heldRecording[track] = hold;
            markChanged();
        }
        else
        {
            mtPopups.show(0, "Track is full (251 notes)", 1);
        }
    }
    refresh();
}

void cGibGobHome::releaseAllButtons()
{
    for (int t = 0; t < kTracks; t++)
    {
        if (perfHeld[t])
        {
            perfHeld[t] = false;
            perform::release(t);
        }
        if (!held[t])
            continue;
        held[t] = false;
        heldUsed[t] = false;
        auditionOff(t);
        if (heldRecording[t])
        {
            liveRecordOff(t, &heldPitch[t], 1);
            heldRecording[t] = false;
            markChanged();
        }
    }
}

// ---------------------------------------------------------------------------
// button handlers
static void functPlay(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (sequencer.getSeqState() == Sequencer::SEQ_STATE_STOP && !sequencer.isCountingIn())
    {
        if (shiftActive() && !g_recArmed) // armed: the count-in, Shift or not
            sequencer.playSong();
        else
            playFromStop();
    }
    else
    {
        GH->releaseAllButtons();
        sequencer.stop();
        setRecArmed(false); // stopping ends live recording
        perform::releaseAll();
    }
    GH->refresh();
}

static void functRec(uint8_t state)
{
    const RecAction a = recButton(state);
    if (a == RecAction::Undo)
    {
        GH->releaseAllButtons();
        undoEdit();
    }
    if (a != RecAction::None)
        GH->refresh();
}

// the D-pad: Up/Down pick a track, Left/Right a step. While a CHIMP OUT effect is held it twists it;
// while a top button is held Up / Down change its track's kind
static bool twisting(uint8_t state, int twist)
{
    if (!perform::anyHeld())
        return false;
    if (state == buttonPress && perform::twist(twist))
        GH->refresh();
    return true;
}
static bool pressOrRepeat(uint8_t s)
{
    return s == buttonPress || s == buttonHold;
}
static bool fxHeld()
{
    return GH->param == cGibGobHome::kParamFx1 || GH->param == cGibGobHome::kParamFx2;
}
static void functUp(uint8_t s)
{
    if (twisting(s, +1))
        return;
    if (shiftHeld() && GH->shaking(GH->sel))
    {
        if (s == buttonPress)
        {
            shiftUsed();
            GH->shakeBack(true); // Shake the Tree: back to the track's own sample
        }
        return;
    }
    if (heldTrack() >= 0)
    {
        if (s == buttonPress)
            GH->cycleKind(1);
        return;
    }
    if (fxHeld())
    {
        if (pressOrRepeat(s))
            GH->pickStepFx(-1); // up the list
        return;
    }
    if (pressOrRepeat(s))
        GH->selectTrack(-1);
}
static void functDown(uint8_t s)
{
    if (twisting(s, -1))
        return;
    if (shiftHeld() && heldTrack() < 0)
    {
        if (s == buttonPress)
        {
            shiftUsed();
            GH->shakeStart(); // Shake the Tree: another sample like it
        }
        return;
    }
    if (heldTrack() >= 0)
    {
        if (s == buttonPress)
            GH->cycleKind(-1);
        return;
    }
    if (fxHeld())
    {
        if (pressOrRepeat(s))
            GH->pickStepFx(1);
        return;
    }
    if (pressOrRepeat(s))
        GH->selectTrack(1);
}
// Shift (held, or on) + Left / Right: the previous / next pattern
static bool patternStep(uint8_t s, int dir)
{
    if (!shiftHeld() && !shiftActive())
        return false;
    if (s == buttonPress)
    {
        shiftUsed();
        GH->changePattern(dir);
    }
    return true;
}
static void functLeft(uint8_t s)
{
    if (twisting(s, -2) || patternStep(s, -1))
        return;
    if (pressOrRepeat(s))
        GH->moveCursor(-1);
}
static void functRight(uint8_t s)
{
    if (twisting(s, 2) || patternStep(s, 1))
        return;
    if (pressOrRepeat(s))
        GH->moveCursor(1);
}

static void functMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (state == buttonPress)
        GH->middle();
}

// Insert: on a step, held while playing = the fill, Insert + plus / minus marks the step, a tap
// clears its mark; on a name or a piano-roll track, tap = mute, hold = solo. Shift + Insert: duplicate
static void functInsert(uint8_t state)
{
    const bool steps = GH->stepTrack() && !GH->onName;
    if (state == buttonPress)
    {
        if (shiftActive())
        {
            GH->duplicate();
            return;
        }
        GH->insertDown = true;
        GH->insertUsed = false;
        GH->insertAt = (uint32_t)s_clock;
    }
    else if (state == buttonRelease && GH->insertDown)
    {
        GH->insertDown = false;
        const bool wasFill = g_fillActive;
        g_fillActive = false;
        if (!GH->insertUsed)
        {
            if (steps)
            {
                if (!wasFill)
                    GH->clearFillMark();
            }
            else
                GH->toggleMute(GH->sel);
        }
        GH->refresh();
    }
}

static void functDelete(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (shiftActive())
        GH->clearTrack();
    else if (GH->stepTrack() && !GH->onName)
        GH->deleteStep();
}

static void functCopy(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (!GH->stepTrack())
    {
        mtPopups.show(0, "Copy: notes are copied in the piano roll", 1);
        return;
    }
    if (GH->onName)
    {
        if (shiftActive())
            GH->pastePage();
        else
            GH->copyPage();
    }
    else if (shiftActive())
        GH->pasteStep();
    else
        GH->copyStep();
}

static void functShift(uint8_t state)
{
    if (shiftButton(state))
        GH->refresh();
}

static void functTopRow(uint8_t button, uint8_t state)
{
    const int idx = button - interfaceButton0;
    if (idx < 0 || idx >= kTracks)
        return;
    if (state == buttonPress)
        GH->trackButton(idx, true);
    else if (state == buttonRelease)
        GH->trackButton(idx, false);
}

// the coloured buttons work while held: hold one and press +/-. On a step track's step they change
// that step, otherwise the track
static void functParamButton(uint8_t button, uint8_t state)
{
    if (state == buttonRelease)
    {
        GH->param = cGibGobHome::kParamNone;
        GH->refresh();
        return;
    }
    if (state != buttonPress)
        return;
    const bool shift = shiftActive();
    const bool stepCtx = GH->stepTrack() && !GH->onName;
    const bool fx1 = button == physFx1Button();
    const bool fx2 = button == physFx2Button();
    if (!fx1 && !fx2 && button != interfaceButtonNote && button != interfaceButtonInstr)
        return;
    if (stepCtx)
    {
        if (shift)
            GH->param = button == interfaceButtonNote    ? cGibGobHome::kParamRatchet
                        : button == interfaceButtonInstr ? cGibGobHome::kParamSample
                        : fx1                            ? cGibGobHome::kParamFx1
                                                         : cGibGobHome::kParamFx2;
        else
            GH->param = button == interfaceButtonNote    ? cGibGobHome::kParamProb
                        : button == interfaceButtonInstr ? cGibGobHome::kParamStepVel
                        : fx1                            ? cGibGobHome::kParamNudge
                                                         : cGibGobHome::kParamStepPitch;
    }
    else if (shift)
        GH->param = button == interfaceButtonNote    ? cGibGobHome::kParamAllLength
                    : button == interfaceButtonInstr ? cGibGobHome::kParamNone
                    : fx1                            ? cGibGobHome::kParamTempo
                                                     : cGibGobHome::kParamSwing;
    else
        GH->param = button == interfaceButtonNote    ? cGibGobHome::kParamLength
                    : button == interfaceButtonInstr ? cGibGobHome::kParamVelocity
                    : fx1                            ? cGibGobHome::kParamSound
                                                     : cGibGobHome::kParamPitch;
    GH->refresh();
}

static void functEncoder(int16_t value)
{
    // holding a CHIMP OUT effect: +/- twist it
    if (perform::anyHeld())
    {
        if (perform::twist(perform::twistDir(value)))
            GH->refresh();
        return;
    }
    // the Mini's big +/- send +/-10, the small ones +/-1
    const bool big = value >= 10 || value <= -10;
    const int dir = value > 0 ? 1 : -1;
    // a top button held: its track's kind
    if (heldTrack() >= 0)
    {
        GH->cycleKind(dir);
        return;
    }
    // holding button 1: small +/- = next / previous pattern
    if (GH->patternHeld)
    {
        if (!big)
            GH->changePattern(dir);
        return;
    }
    const bool stepCtx = GH->stepTrack() && !GH->onName;
    if (GH->insertDown)
    {
        // on a step, Insert + plus: only in fills; Insert + minus: left out of fills
        GH->insertUsed = true;
        if (stepCtx)
            GH->markFill(dir);
        return;
    }
    if (GH->param != cGibGobHome::kParamNone)
    {
        GH->changeParam(dir, big);
        return;
    }
    // +/- alone only turns the page: the length changes with Note held (on the name or a notes row),
    // so playing with CHIMP OUT (Shift + top row, +/-) can never change it by accident
    if (!GH->onName)
        GH->moveCursor(dir * kSteps); // the next / previous 16 steps (big +/- too)
}

static void functSwitchModule(uint8_t button)
{
    GH->eventFunct(eventSwitchModule, GH, &button, 0);
}

static void functMenu(uint8_t state)
{
    if (state == buttonPress && !mtMenuPopup.isPopupVisible() && (shiftActive() || GH->view->help.active))
    {
        toggleHelp(GH->view->help, GH->ip);
        // the help window also shows where the audio time goes (measured while it is open)
        audioprof::enable(GH->view->help.active);
        GH->refresh();
        return;
    }
    if (GH->view->help.active)
        return;
    if (state == buttonPress)
        mtMenuPopup.showModulePopup(GH);
    else if (state == buttonRelease)
        mtMenuPopup.hideModulePopup(GH);
}

// button 1: a tap opens the song; held, small +/- change the pattern; Shift held + 1: clip launch
static void functPattern(uint8_t state)
{
    if (state == buttonPress && shiftHeld())
    {
        shiftUsed();
        GH->openClipLaunch();
        return;
    }
    if (state == buttonPress)
    {
        GH->patternHeld = true;
        GH->patternUsed = false;
    }
    else if (state == buttonRelease)
    {
        const bool open = GH->patternHeld && !GH->patternUsed;
        GH->patternHeld = false;
        if (open)
            GH->openSong();
    }
}

static void functParams(uint8_t state)
{
    if (state == buttonPress)
        openSoundParameters(GH, GH->sel);
}
