// GibGob OS - sample library / track assign (shortcuts: gibgobHelp.h, Shift + Menu)
//
// Everything it needs lives in the free end of the sample memory while it is
// open (the index can hold thousands of files); the index is kept on the card
// in /GibGob/library.idx so it opens at once, and the folders are scanned
// again in the background each time.

#include "gibgob/gibgobLibrary.h"

#include "Platform.h"
#include "TrackerImpl.h"
#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "elapsedMillis.h"
#include "fileManager.h"
#include "gibgob/Library.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobPages.h"
#include "gibgob/gibgobUi.h"
#include "gibgob/TrackKind.h"
#include "mtAudioEngine.h"
#include "mtStructs.h"

#include <new>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif

cGibGobLibrary gibgobLibrary;
static cGibGobLibrary* LB = &gibgobLibrary;

using namespace gibgob;
namespace lib = gibgob::library;

static void functPlay(uint8_t state);
static void functInsert(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functMiddle(uint8_t state);
static void functShift(uint8_t state);
static void functTopRow(uint8_t button, uint8_t state);
static void functColour(uint8_t button, uint8_t state);
static void functEncoder(int16_t value);
static void functPattern(uint8_t state);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);
static void functDelete(uint8_t state);

namespace
{
constexpr const char* kIndexFolder = "/GibGob";
constexpr const char* kIndexPath = "/GibGob/library.idx";
constexpr int kVisibleRows = 10;
constexpr int kPathMax = 160;
constexpr int kNameMax = 120;

// the small things: in the external memory (the fast memory is full)
struct Small
{
    TableView view;
    PoolPaneView poolPane; // the Sample pool's slots beside the list
    ParamBox params[4];
    char barText[8][16];
    lib::Index idx;
    // the big things: borrowed from the free end of the sample memory
    lib::Entry* entries;
    char* pool;
    uint16_t* list;
    char* io;
    uint32_t ioBytes;
    char* names;
    uint32_t namesBytes;
    char** nameList;
    int nameListMax;
    char (*stack)[kPathMax];
    int stackMax;
    int maxEntries;
    bool memoryOk;

    int shelf;
    int category;
    int kindFilter;        // Insert: all / one-shots / loops
    int measureAt;         // the background reading of lengths: where it goes on
    uint32_t nextMeasureAt;
    int measuredSinceShow;
    int listCount;
    int cursor;
    int top;
    int8_t held; // 1: Note (genre), 2: Instr (category)
    bool scanning;
    bool rootsListed;
    int stackN;
    int dirsSinceFilter;
    uint32_t previewAt; // when to play the sample under the cursor (0: no)
    bool previewing;
};
__NOINIT(EXTERNAL_RAM) alignas(8) uint8_t s_smallMemory[sizeof(Small)];
Small* S = nullptr;

// the Sample pool: the slot the next sample goes into, and a load under way (the library's memory
// is the samples' while it loads: the index is put away first and read again after)
int s_poolSlot = -1;
bool s_poolLoading = false;
bool s_poolSlotMoved = false; // FX1 held and +/- turned (a tap alone: favourite)
bool s_poolFocus = false;     // the D-pad is in the pool's slots (Right), else in the library (Left)
bool s_poolDeleting = false;  // a slot's sample being deleted (the sample memory moves)
__NOINIT(EXTERNAL_RAM) char s_poolPath[kPathMax + 1];

bool slotFilled(int slot)
{
    return mtProject.instrument[slot].isActive == 1;
}
// the first empty slot from `from` on (round), -1: none
int nextEmptySlot(int from)
{
    for (int k = 0; k < kSampleInstrumentsCount; k++)
    {
        const int slot = (from + k) % kSampleInstrumentsCount;
        if (!slotFilled(slot))
            return slot;
    }
    return -1;
}
elapsedMillis s_clock;

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

int cursorEntry()
{
    return S->listCount > 0 ? S->list[clampInt(S->cursor, 0, S->listCount - 1)] : -1;
}

FileSystem* fileSystem()
{
    return TrackerImpl::getInstance()->getPlatform()->getFileSystem();
}

// the free end of the sample memory, split up; false when there is too little
bool borrowMemory()
{
    const uint32_t margin = 64 * 1024;
    const uint32_t used = mtProject.used_memory + margin;
    // up to the sample editor's buffer at the very end (left alone)
    if (used + 4096 >= EDIT_BUFF_OFFSET)
        return false;
    uint32_t avail = EDIT_BUFF_OFFSET - used;
    uint8_t* base = reinterpret_cast<uint8_t*>(externalRamSampleMemory) + used;
    base = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(base) + 7u) & ~(uintptr_t)7u);
    avail -= 8;
    // a full size library, or half of it when the samples leave less room
    for (int scale = 1; scale <= 4; scale *= 2)
    {
        const int entries = 6000 / scale;
        // io holds the whole index file: every path (at most the pool) plus
        // "g;c;f;recent;len;" and a line end (at most 19) for each file
        const uint32_t pool = 393216u / scale, io = pool + entries * 22u + 64u, names = 32768u;
        const int nameListMax = 1024, stackMax = 256;
        const uint32_t need = entries * sizeof(lib::Entry) + pool + entries * sizeof(uint16_t) + io + names +
                              nameListMax * sizeof(char*) + stackMax * kPathMax + 64;
        if (need > avail)
            continue;
        uint8_t* p = base;
        auto take = [&p](uint32_t bytes)
        {
            uint8_t* r = p;
            p += (bytes + 7u) & ~7u;
            return r;
        };
        S->entries = reinterpret_cast<lib::Entry*>(take(entries * sizeof(lib::Entry)));
        S->pool = reinterpret_cast<char*>(take(pool));
        S->list = reinterpret_cast<uint16_t*>(take(entries * sizeof(uint16_t)));
        S->io = reinterpret_cast<char*>(take(io));
        S->ioBytes = io;
        S->names = reinterpret_cast<char*>(take(names));
        S->namesBytes = names;
        S->nameList = reinterpret_cast<char**>(take(nameListMax * sizeof(char*)));
        S->nameListMax = nameListMax;
        S->stack = reinterpret_cast<char (*)[kPathMax]>(take(stackMax * kPathMax));
        S->stackMax = stackMax;
        S->maxEntries = entries;
        S->idx.init(S->pool, pool, S->entries, entries);
        return true;
    }
    return false;
}

void loadIndex()
{
    FileSystem* fs = fileSystem();
    if (fs == nullptr || !fs->exists(kIndexPath))
        return;
    auto [ok, fh] = fs->openFile(kIndexPath, FileSystem::kRead);
    if (!ok || fh == nullptr)
        return;
    const int32_t got = fs->readFile(S->io, S->ioBytes - 1, fh);
    fs->closeFile(fh);
    if (got > 0)
        S->idx.load(S->io, got);
}

void saveIndex()
{
    if (!S->idx.dirty)
        return;
    FileSystem* fs = fileSystem();
    if (fs == nullptr || !fs->isSdCardInserted())
        return;
    if (!fs->exists(kIndexFolder))
        fs->mkdir(0, kIndexFolder);
    const int len = S->idx.save(S->io, (int)S->ioBytes, true);
    fs->remove(kIndexPath);
    auto [ok, fh] = fs->openFile(kIndexPath, FileSystem::kWriteCreateNew);
    if (!ok || fh == nullptr)
        return;
    const bool good = fs->writeFile(S->io, (size_t)len, fh) == len;
    fs->closeFile(fh);
    if (good)
        S->idx.dirty = false;
}

bool isWav(const char* name)
{
    const size_t l = strlen(name);
    return l > 4 && strcasecmp(name + l - 4, ".wav") == 0 && name[0] != '.';
}

bool isRoot(const char* folder) // without the leading '/'
{
    return strcasecmp(folder, "Instruments") == 0 || strcasecmp(folder, "Samples") == 0 ||
           strncasecmp(folder, "Recordings", 10) == 0;
}

// the card's lister writes one byte more than it counts for each folder name:
// it is given less than the buffer, so it can never run past it
int namesRoom()
{
    return (int)S->namesBytes - S->nameListMax - 16;
}

void push(const char* path)
{
    if (S->stackN < S->stackMax && strlen(path) < (size_t)kPathMax)
        snprintf(S->stack[S->stackN++], kPathMax, "%s", path);
}

// one step of the scan: the library folders at first, then one folder a step
void scanStep()
{
    FileSystem* fs = fileSystem();
    if (fs == nullptr || !fs->isSdCardInserted())
    {
        S->scanning = false;
        return;
    }
    int count = S->nameListMax;
    if (!S->rootsListed)
    {
        S->rootsListed = true;
        fs->listDirContents("/", FileSystem::kFolders, nullptr, S->names, namesRoom(), kNameMax, count,
                            S->nameList);
        for (int i = 0; i < count; i++)
            if (isRoot(S->nameList[i] + 1))
                push(S->nameList[i]); // "/Instruments"
        return;
    }
    if (S->stackN == 0)
    {
        // the files that are gone are dropped and the rest move up: stay on
        // the same sample (by its path)
        char keep[kPathMax] = { 0 };
        const int was = cursorEntry();
        if (was >= 0)
            snprintf(keep, sizeof(keep), "%s", S->idx.path(was));
        S->idx.endScan();
        S->scanning = false;
        S->listCount = 0;
        LB->refilter();
        const int now = keep[0] ? S->idx.find(keep) : -1;
        for (int k = 0; now >= 0 && k < S->listCount; k++)
            if (S->list[k] == now)
            {
                S->cursor = k;
                if (S->cursor < S->top || S->cursor >= S->top + kVisibleRows)
                    S->top = S->cursor > kVisibleRows / 2 ? S->cursor - kVisibleRows / 2 : 0;
                break;
            }
        saveIndex();
        return;
    }
    char dir[kPathMax];
    snprintf(dir, sizeof(dir), "%s", S->stack[--S->stackN]);
    char path[kPathMax + kNameMax];
    // its folders (names come with a leading '/')
    count = S->nameListMax;
    fs->listDirContents(dir, FileSystem::kFolders, nullptr, S->names, namesRoom(), kNameMax, count,
                        S->nameList);
    for (int i = count - 1; i >= 0; i--) // backwards: the stack gives them in order
    {
        snprintf(path, sizeof(path), "%s%s", dir, S->nameList[i]);
        push(path);
    }
    // its WAV files
    count = S->nameListMax;
    fs->listDirContents(dir, FileSystem::kFiles, [](const char* n) { return isWav(n); }, S->names,
                        namesRoom(), kNameMax, count, S->nameList);
    for (int i = 0; i < count; i++)
    {
        snprintf(path, sizeof(path), "%s/%s", dir, S->nameList[i]);
        if (strlen(path) < (size_t)kPathMax)
            S->idx.add(path);
    }
    if (++S->dirsSinceFilter >= 8)
    {
        S->dirsSinceFilter = 0;
        LB->refilter();
    }
}

constexpr float kPreviewTrim = 0.355f; // -9 dB

uint32_t le32(const uint8_t* b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

// a WAV's length from its header, in tenths of a second (kLengthBad if it can't be read)
uint32_t wavTenths(const char* path)
{
    FileSystem* fs = fileSystem();
    if (fs == nullptr)
        return lib::kLengthBad;
    auto [ok, fh] = fs->openFile(path, FileSystem::kRead);
    if (!ok || fh == nullptr)
        return lib::kLengthBad;
    uint8_t h[24];
    uint32_t result = lib::kLengthBad;
    const uint32_t fileSize = (uint32_t)fs->getFileSize(fh);
    auto tenthsOf = [](uint64_t bytes, uint32_t rate)
    {
        const uint64_t t = bytes * 10u / rate;
        return t >= lib::kLengthBad ? (uint32_t)lib::kLengthBad - 1 : (uint32_t)t;
    };
    if (fs->readFile(h, 12, fh) == 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0)
    {
        uint32_t pos = 12, byteRate = 0;
        for (int k = 0; k < 24; k++) // the chunks, up to "data"
        {
            if (!fs->seekFile(pos, fh) || fs->readFile(h, 8, fh) != 8)
                break;
            const uint32_t size = le32(h + 4);
            if (memcmp(h, "fmt ", 4) == 0)
            {
                if (fs->readFile(h, 16, fh) != 16)
                    break;
                byteRate = le32(h + 8);
            }
            else if (memcmp(h, "data", 4) == 0)
            {
                if (byteRate > 0)
                {
                    // a size of 0 or past the end (a recording cut short): what the file holds
                    uint32_t bytes = size;
                    if (fileSize > pos + 8 && (bytes == 0 || bytes > fileSize - pos - 8))
                        bytes = fileSize - pos - 8;
                    result = tenthsOf(bytes, byteRate);
                }
                break;
            }
            if (size > 0x7FFFFFFFu)
                break;
            pos += 8 + size + (size & 1u);
        }
        // no data chunk found: the rest of the file at the format's rate
        if (result == lib::kLengthBad && byteRate > 0 && fileSize > pos)
            result = tenthsOf(fileSize - 44u, byteRate);
    }
    // not a WAV header we understand: guess 16-bit stereo 44.1 kHz from the size
    if (result == lib::kLengthBad && fileSize > 44u)
        result = tenthsOf(fileSize - 44u, 176400u);
    fs->closeFile(fh);
    return result;
}

// lengths in the background, what is on screen first: a few milliseconds'
// worth each time (one file at a time while a preview streams from the card)
void measureStep()
{
    if ((uint32_t)s_clock < S->nextMeasureAt)
        return;
    const bool busy = S->previewing;
    S->nextMeasureAt = (uint32_t)s_clock + (busy ? 60u : 2u);
    const uint32_t until = (uint32_t)s_clock + 6u;
    for (int k = 0; k < (busy ? 1 : 24); k++)
    {
        int i = S->idx.nextUnmeasuredIn(S->shelf, S->category);
        if (i < 0)
            i = S->idx.nextUnmeasured(S->measureAt);
        if (i < 0)
            return;
        S->idx.setLength(i, wavTenths(S->idx.path(i)));
        S->measureAt = i + 1;
        S->measuredSinceShow++;
        if ((int32_t)((uint32_t)s_clock - until) >= 0)
            break;
    }
}

void stopPreview()
{
    S->previewAt = 0;
    if (S->previewing)
    {
        if (auto* sd = engine.getSdPlayer())
            sd->stop();
        S->previewing = false;
    }
}

} // namespace

// ---------------------------------------------------------------------------
void cGibGobLibrary::initDisplayControls()
{
    if (S == nullptr)
    {
        S = new (s_smallMemory) Small();
        memset(S->barText, 0, sizeof(S->barText));
        S->memoryOk = false;
    }
    strControlProperties prop;
    prop.x = 0;
    prop.y = kScreenTop;
    prop.w = kScreenW;
    prop.h = kScreenH;
    prop.style = controlStyleShow;
    prop.data = &S->view;
    table = display.createControl<TableControl>(&prop);
}

void cGibGobLibrary::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    track = (int)(options & 7);
    origin = (int)((options >> 4) & 0xF);
    TableView& v = S->view;
    v.help.active = false;
    v.help.title = "Sample library - shortcuts";
    v.help.lines = kHelpLibrary;
    v.help.count = (int)(sizeof(kHelpLibrary) / sizeof(kHelpLibrary[0]));
    v.params = S->params;

    S->held = 0;
    S->previewAt = 0;
    S->previewing = false;
    // previews straight from the card skip the tracks' mix: about 9 dB down
    // so they sit with what's playing
    engine.setPreviewTrim(kPreviewTrim);
    S->memoryOk = borrowMemory();
    S->listCount = 0;
    if (S->memoryOk)
    {
        S->shelf = clampInt(S->shelf, 0, lib::kShelfCount - 1);
        S->category = clampInt(S->category, 0, lib::kCatCount - 1);
        S->kindFilter = clampInt(S->kindFilter, 0, lib::kKindFilterCount - 1);
        S->measureAt = 0;
        S->nextMeasureAt = 0;
        S->measuredSinceShow = 0;
        loadIndex(); // what was there last time, at once
        S->idx.beginScan();
        S->scanning = true;
        S->rootsListed = false;
        S->stackN = 0;
        S->dirsSinceFilter = 0;
        refilter();
    }

    if (pool())
    {
        if (s_poolSlot < 0 || s_poolSlot >= kSampleInstrumentsCount || slotFilled(s_poolSlot))
        {
            const int e = nextEmptySlot(s_poolSlot < 0 ? 0 : s_poolSlot);
            s_poolSlot = e >= 0 ? e : (s_poolSlot < 0 ? 0 : s_poolSlot);
        }
        v.help.title = "Sample pool - shortcuts";
        v.help.lines = kHelpPool;
        v.help.count = (int)(sizeof(kHelpPool) / sizeof(kHelpPool[0]));
    }
    s_poolSlotMoved = false;
    s_poolFocus = false;

    songTimer.hide();
    snprintf(titleText, sizeof(titleText), pool() ? "Sample pool" : "Sample library");
    titleBar->show();
    titleBar->setTitle(titleText);

    setDefaultScreenFunct();
    refresh();
    display.synchronizeRefresh();
}

void cGibGobLibrary::stop()
{
    engine.setPreviewTrim(1.0f); // the other browsers keep their own level
    if (S->memoryOk)
    {
        stopPreview();
        // a scan cut short keeps what it had (nothing is thrown away)
        if (S->scanning)
        {
            for (int i = 0; i < S->idx.count(); i++)
                const_cast<lib::Entry&>(S->idx.entry(i)).flags |= lib::kFlagSeen;
            S->scanning = false;
        }
        saveIndex();
    }
    S->memoryOk = false; // the sample memory is the samples' again
    moduleRefresh = 0;
}

void cGibGobLibrary::setDefaultScreenFunct()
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
    ip->setButtonObj(interfaceButtonNote, functColour);
    ip->setButtonObj(interfaceButtonInstr, functColour);
    ip->setButtonObj(physFx1Button(), functColour);
    ip->setButtonObj(physFx2Button(), functColour);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonPattern, functPattern);
    ip->setButtonObj(interfaceButtonInsert, functInsert); // all / one-shots / loops
    ip->setButtonObj(interfaceButtonDelete, functDelete); // the pool: the slot's sample out
    ip->setPotObj(interfacePot0, functEncoder, false);
}

void cGibGobLibrary::update()
{
    if (s_poolDeleting)
    {
        const uint8_t status = newFileManager.getStatus();
        if (status == fmDeleteInstrumentsEnd || status == fmDeleteInstrumentsError)
        {
            newFileManager.clearStatus();
            poolDeleted(status == fmDeleteInstrumentsEnd);
        }
        return;
    }
    if (s_poolLoading)
    {
        const uint8_t status = newFileManager.getStatus();
        if (status == fmImportSamplesEnd || status == fmImportSamplesError)
        {
            newFileManager.clearStatus();
            poolDone(status == fmImportSamplesEnd);
        }
        return;
    }
    if (!S->memoryOk)
        return;
    if (S->scanning)
    {
        const bool was = S->scanning;
        scanStep();
        if (was && !S->scanning)
            refresh(); // the scan is done
        else if (S->dirsSinceFilter == 0)
            refresh();
    }
    measureStep();
    if (S->measuredSinceShow >= 24 || (S->measuredSinceShow > 0 && S->idx.nextUnmeasuredIn(S->shelf, S->category) < 0))
    {
        // new lengths: the Type column, and the list if it is filtered by type
        S->measuredSinceShow = 0;
        if (S->kindFilter != lib::kKindAll)
            refilter();
        refresh();
    }
    if (S->previewAt != 0 && (uint32_t)s_clock >= S->previewAt)
    {
        S->previewAt = 0;
        const int i = cursorEntry();
        if (i >= 0)
            if (auto* sd = engine.getSdPlayer())
            {
                sd->stop();
                sd->play(S->idx.path(i), 0, MAX_16BIT);
                S->previewing = true;
            }
    }
}

void cGibGobLibrary::refilter()
{
    const int keep = cursorEntry();
    S->listCount = S->idx.filter(S->shelf, S->category, S->list, S->maxEntries, S->kindFilter);
    // stay on the same sample when it is still there
    if (keep >= 0)
        for (int k = 0; k < S->listCount; k++)
            if (S->list[k] == keep)
            {
                S->cursor = k;
                break;
            }
    S->cursor = clampInt(S->cursor, 0, S->listCount > 0 ? S->listCount - 1 : 0);
    S->top = clampInt(S->top, 0, S->listCount > kVisibleRows ? S->listCount - kVisibleRows : 0);
    if (S->cursor < S->top)
        S->top = S->cursor;
    if (S->cursor >= S->top + kVisibleRows)
        S->top = S->cursor - kVisibleRows + 1;
}

void cGibGobLibrary::refresh()
{
    TableView& v = S->view;
    v.shift = false; // Shift only swaps the top row here (no red frame)
    v.keyboard = false;
    v.canopy = nullptr;
    // the pool: the list narrower (name and type), the project's slots beside it
    const bool split = pool();
    v.cols = split ? 2 : 4;
    v.colX[0] = 24;
    v.colX[1] = split ? 290 : 400;
    v.colX[2] = 520;
    v.colX[3] = 650;
    v.header[0] = "Sample";
    v.header[1] = split ? "Type" : "Genre";
    v.header[2] = "Category";
    v.header[3] = "Type";
    v.tableRight = split ? 448 : 0;
    v.pool = split ? &S->poolPane : nullptr;
    if (split)
        fillPoolPane();
    v.mode[0] = 0;
    const bool genres = !shiftActive();

    if (!S->memoryOk)
    {
        v.rows = 1;
        v.cursorRow = 0;
        v.cursorCol = 0;
        snprintf(v.cell[0][0], 20, "%s", s_poolLoading ? "Loading..." : (s_poolDeleting ? "Deleting..." : "Sample memory full"));
        for (int c = 1; c < 4; c++)
            v.cell[0][c][0] = 0;
        if (s_poolLoading)
            snprintf(v.title, sizeof(v.title), "Sample pool - loading into slot %02d", s_poolSlot + 1);
        else if (s_poolDeleting)
            snprintf(v.title, sizeof(v.title), "Sample pool - deleting slot %02d", s_poolSlot + 1);
        else
            snprintf(v.title, sizeof(v.title), pool() ? "Sample pool - no room for the library" : "Track %d - no room for the library", track + 1);
        for (int i = 0; i < 8; i++)
        {
            v.bar.text[i] = nullptr;
            v.bar.highlighted[i] = false;
        }
        v.params = nullptr;
        display.refreshControl(table);
        return;
    }
    v.params = S->params;

    // the list
    if (S->listCount == 0)
    {
        v.rows = 1;
        v.cursorRow = 0;
        v.cursorCol = 0;
        const int unread = S->kindFilter != lib::kKindAll ? S->idx.unmeasuredIn(S->shelf, S->category) : 0;
        if (unread > 0)
            snprintf(v.cell[0][0], 20, "Reading %d...", unread); // the lengths, to sort loops / shots
        else
            snprintf(v.cell[0][0], 20, "%s", S->scanning ? "Looking..." : "Nothing here yet");
        for (int c = 1; c < 4; c++)
            v.cell[0][c][0] = 0;
    }
    else
    {
        const int rows = S->listCount - S->top < kVisibleRows ? S->listCount - S->top : kVisibleRows;
        v.rows = rows;
        v.cursorRow = S->cursor - S->top;
        v.cursorCol = (split && s_poolFocus) ? -1 : 0; // in the pool: the list's cursor unlit
        for (int r = 0; r < rows; r++)
        {
            const int i = S->list[S->top + r];
            const lib::Entry& e = S->idx.entry(i);
            snprintf(v.cell[r][0], 20, "%.19s", S->idx.name(i));
            snprintf(v.cell[r][1], 20, "%s", lib::kGenreNames[e.genre % lib::kGenreCount]);
            snprintf(v.cell[r][2], 20, "%s", lib::kCategoryNames[e.category % lib::kCatCount]);
            // the type and the length it was read from ("Shot 0.4s", "Loop 8s")
            char len[8] = "";
            if (e.tenths != lib::kLengthUnread && e.tenths != lib::kLengthBad)
            {
                if (e.tenths < 100)
                    snprintf(len, sizeof(len), " %d.%ds", e.tenths / 10, e.tenths % 10);
                else
                    snprintf(len, sizeof(len), " %ds", e.tenths / 10);
            }
            snprintf(v.cell[r][3], 20, "%s%s%s", lib::kKindNames[e.kind % lib::kKindCount], len,
                     (e.flags & lib::kFlagFavourite) ? " *" : "");
            if (split)
                memcpy(v.cell[r][1], v.cell[r][3], sizeof(v.cell[r][1]));
            v.rowColor[r] = color::kBox;
        }
    }

    // where we are
    char where[48];
    static const char* const kKindFilterNames[lib::kKindFilterCount] = { "", " > Shots", " > Loops" };
    if (S->category != lib::kCatNone)
        snprintf(where, sizeof(where), "%s > %s%s", lib::kShelfNames[S->shelf], lib::kCategoryNames[S->category],
                 kKindFilterNames[S->kindFilter % lib::kKindFilterCount]);
    else
        snprintf(where, sizeof(where), "%s%s", lib::kShelfNames[S->shelf],
                 kKindFilterNames[S->kindFilter % lib::kKindFilterCount]);
    if (pool())
    {
        // the slot the next sample goes into: empty, or what it holds now (it would be replaced)
        const strInstrument& in = mtProject.instrument[s_poolSlot];
        if (slotFilled(s_poolSlot))
            snprintf(v.title, sizeof(v.title), "Slot %02d: %.12s (replace)  %s (%d)", s_poolSlot + 1, in.sample.file_name, where,
                     S->listCount);
        else
            snprintf(v.title, sizeof(v.title), "Slot %02d: empty  %s (%d)", s_poolSlot + 1, where, S->listCount);
    }
    else
        snprintf(v.title, sizeof(v.title), "Track %d  %s  (%d)", track + 1, where, S->listCount);
    if (S->scanning)
    {
        snprintf(v.mode, sizeof(v.mode), "SCAN");
        v.modeColor = color::kBox;
    }
    else if (S->idx.full)
    {
        snprintf(v.mode, sizeof(v.mode), "FULL");
        v.modeColor = color::kRec;
    }

    // the coloured boxes: the sample under the cursor
    const int i = cursorEntry();
    const lib::Entry* e = i >= 0 ? &S->idx.entry(i) : nullptr;
    static const char* const kLabels[4] = { "Genre", "Categ", "Fav", "Folders" };
    static const char* const kPoolLabels[4] = { "Genre", "Categ", "Slot", "Folders" };
    static const uint32_t kColors[4] = { color::kNoteBtn, color::kInstrBtn, color::kFx1Btn, color::kFx2Btn };
    for (int k = 0; k < 4; k++)
    {
        snprintf(S->params[k].label, sizeof(S->params[k].label), "%s", pool() ? kPoolLabels[k] : kLabels[k]);
        S->params[k].value[0] = 0;
        S->params[k].color = kColors[k];
    }
    if (e != nullptr)
    {
        snprintf(S->params[0].value, sizeof(S->params[0].value), "%.9s", lib::kGenreNames[e->genre % lib::kGenreCount]);
        snprintf(S->params[1].value, sizeof(S->params[1].value), "%.9s", lib::kCategoryNames[e->category % lib::kCatCount]);
        snprintf(S->params[2].value, sizeof(S->params[2].value), "%s", (e->flags & lib::kFlagFavourite) ? "yes" : "-");
    }
    if (pool())
        snprintf(S->params[2].value, sizeof(S->params[2].value), "%02d%s", s_poolSlot + 1, slotFilled(s_poolSlot) ? " full" : "");
    v.selectedParam = (int8_t)(S->held == 1 ? 0 : (S->held == 2 ? 1 : (S->held == 3 ? 2 : -1)));

    // the top row: genres (and Favourites / Recent), or the categories
    for (int b = 0; b < 8; b++)
    {
        if (genres)
        {
            snprintf(S->barText[b], sizeof(S->barText[b]), "%s", b == lib::kShelfFavourites ? "Favs" : lib::kShelfNames[b]);
            v.bar.fill[b] = color::kMelodic;
            v.bar.highlighted[b] = (b == S->shelf);
        }
        else
        {
            // button 4 shares Perc and Breaks (press again for the breaks)
            const bool breaks = b + 1 == lib::kCatPerc && S->category == lib::kCatDrums;
            snprintf(S->barText[b], sizeof(S->barText[b]), "%s", lib::kCategoryNames[breaks ? lib::kCatDrums : b + 1]);
            v.bar.fill[b] = color::kDrum;
            v.bar.highlighted[b] = (b + 1 == S->category) || breaks;
        }
        v.bar.text[b] = S->barText[b];
    }
    display.refreshControl(table);
}

void cGibGobLibrary::move(int delta)
{
    if (!S->memoryOk || S->listCount == 0)
        return;
    S->cursor = clampInt(S->cursor + delta, 0, S->listCount - 1);
    if (S->cursor < S->top)
        S->top = S->cursor;
    if (S->cursor >= S->top + kVisibleRows)
        S->top = S->cursor - kVisibleRows + 1;
    stopPreview();
    S->previewAt = (uint32_t)s_clock + 180; // plays once the cursor rests a moment
    refresh();
}

void cGibGobLibrary::topButton(int b)
{
    if (!S->memoryOk)
        return;
    if (!shiftActive())
    {
        // a genre: then the categories (Shift brings the genres back)
        S->shelf = clampInt(b, 0, lib::kShelfCount - 1);
        S->category = lib::kCatNone;
        g_shiftLatched = true;
    }
    else
    {
        const int cat = b + 1;
        if (cat == lib::kCatPerc && S->category == lib::kCatPerc)
            S->category = lib::kCatDrums; // Perc, then Breaks, then all
        else if (cat == lib::kCatPerc && S->category == lib::kCatDrums)
            S->category = lib::kCatNone;
        else
            S->category = (S->category == cat) ? lib::kCatNone : cat; // again: all of them
    }
    S->cursor = 0;
    S->top = 0;
    stopPreview();
    refilter();
    refresh();
}

// held Note / Instr + small +/-: this sample's genre / category;
// + big +/-: every sample in its folder takes the next / previous one
void cGibGobLibrary::changeTag(int delta, bool folder)
{
    const int i = cursorEntry();
    if (i < 0)
        return;
    const lib::Entry& e = S->idx.entry(i);
    char msg[48];
    if (S->held == 1)
    {
        const int g = ((int)e.genre + delta + lib::kGenreCount) % lib::kGenreCount;
        if (folder)
        {
            snprintf(msg, sizeof(msg), "Folder: %d samples now %s", S->idx.setGenreFolder(i, g), lib::kGenreNames[g]);
            mtPopups.show(0, msg, 1);
        }
        else
            S->idx.setGenre(i, g);
    }
    else if (S->held == 2)
    {
        const int c = ((int)e.category + delta + lib::kCatCount) % lib::kCatCount;
        if (folder)
        {
            snprintf(msg, sizeof(msg), "Folder: %d samples now %s", S->idx.setCategoryFolder(i, c),
                     lib::kCategoryNames[c]);
            mtPopups.show(0, msg, 1);
        }
        else
            S->idx.setCategory(i, c);
    }
    refresh(); // the list is filtered again when the button is let go
}

void cGibGobLibrary::assign()
{
    if (pool())
    {
        poolLoad();
        return;
    }
    const int i = cursorEntry();
    if (i < 0)
        return;
    stopPreview();
    S->idx.markUsed(i);
    cGibGobPages::queueImport(S->idx.path(i));
    back(false);
}

// Middle in the pool: the sample into the slot. The library's memory goes back to the samples
// (its index saved first), the sample loads, then the index is read again and the next empty slot
// is the one
void cGibGobLibrary::poolLoad()
{
    const int i = cursorEntry();
    if (i < 0 || s_poolLoading)
        return;
    stopPreview();
    S->idx.markUsed(i);
    snprintf(s_poolPath, sizeof(s_poolPath), "%s", S->idx.path(i));
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP)
        sequencer.stop(); // sample memory moves around while loading
    if (S->scanning)
    {
        for (int k = 0; k < S->idx.count(); k++)
            const_cast<lib::Entry&>(S->idx.entry(k)).flags |= lib::kFlagSeen;
        S->scanning = false;
    }
    saveIndex();
    S->memoryOk = false;
    S->listCount = 0;

    // "/dir/name.wav" into the folder and the name without .wav
    char dir[kMaxFilePathLen + 1]{};
    char name[kMaxFileNameLen + 1]{};
    const char* slash = strrchr(s_poolPath, '/');
    const char* file = slash != nullptr ? slash + 1 : s_poolPath;
    if (slash != nullptr && slash > s_poolPath)
        snprintf(dir, sizeof(dir), "%.*s", (int)(slash - s_poolPath), s_poolPath);
    snprintf(name, sizeof(name), "%s", file);
    if (char* dot = strrchr(name, '.'))
        *dot = 0;
    newFileManager.flushWorkspaceSave();
    if (newFileManager.importSampleToProject(dir, name, (uint8_t)s_poolSlot))
    {
        s_poolLoading = true;
        ip->blockAllInputs(); // nothing may touch sample memory while it loads
        refresh();
    }
    else
    {
        mtPopups.show(0, "Can't load: file too long or sample memory full", 2);
        poolDone(false);
    }
}

void cGibGobLibrary::poolDone(bool ok)
{
    if (s_poolLoading)
        ip->unblockAllInputs();
    s_poolLoading = false;
    if (ok)
    {
        strInstrument& in = mtProject.instrument[s_poolSlot];
        in.startPoint = 0;
        in.loopPoint1 = 1;
        in.loopPoint2 = MAX_16BIT - 1;
        in.endPoint = MAX_16BIT;
        newFileManager.setProjectStructChanged();
        const int loaded = s_poolSlot;
        const int next = nextEmptySlot((s_poolSlot + 1) % kSampleInstrumentsCount);
        char msg[56];
        if (next >= 0)
        {
            s_poolSlot = next;
            snprintf(msg, sizeof(msg), "Slot %02d loaded - next: slot %02d", loaded + 1, next + 1);
        }
        else
            snprintf(msg, sizeof(msg), "Slot %02d loaded - every slot is full now", loaded + 1);
        mtPopups.show(0, msg, 1);
    }
    else
        mtPopups.show(0, "Could not load that sample", 2);
    // the library again, from the index it put away (the list and the cursor stay where they were)
    S->memoryOk = borrowMemory();
    if (S->memoryOk)
    {
        loadIndex();
        S->measureAt = 0;
        refilter();
    }
    refresh();
}

// FX1 held + +/- in the pool: another slot
void cGibGobLibrary::poolStep(int delta)
{
    s_poolSlot = (s_poolSlot + delta % kSampleInstrumentsCount + kSampleInstrumentsCount) % kSampleInstrumentsCount;
    s_poolSlotMoved = true;
    refresh();
}

// the pool's column: the slots round the one the next sample loads into
void cGibGobLibrary::fillPoolPane()
{
    PoolPaneView& p = S->poolPane;
    p.rows = PoolPaneView::kRows;
    p.targetSlot = clampInt(s_poolSlot, 0, kSampleInstrumentsCount - 1);
    p.firstSlot = clampInt(p.targetSlot - p.rows / 2, 0, kSampleInstrumentsCount - p.rows);
    p.focus = s_poolFocus;
    int used = 0;
    for (int k = 0; k < kSampleInstrumentsCount; k++)
        used += slotFilled(k) ? 1 : 0;
    snprintf(p.header, sizeof(p.header), "Pool  %d/%d", used, kSampleInstrumentsCount);
    for (int r = 0; r < p.rows; r++)
    {
        const int slot = p.firstSlot + r;
        p.filled[r] = slotFilled(slot);
        if (p.filled[r])
        {
            // the file name without .wav
            const char* f = mtProject.instrument[slot].sample.file_name;
            int n = 0;
            while (n < (int)sizeof(p.name[r]) - 1 && f[n] && f[n] != '.')
            {
                p.name[r][n] = f[n];
                n++;
            }
            p.name[r][n] = 0;
        }
        else
            snprintf(p.name[r], sizeof(p.name[r]), "-");
    }
}

// Right / Left in the pool: the D-pad goes into the slots / back to the list
void cGibGobLibrary::poolFocus(bool on)
{
    if (!pool() || s_poolFocus == on)
        return;
    s_poolFocus = on;
    if (on)
        stopPreview();
    refresh();
}

// Delete on a slot in the pool: its sample out of the project. The library gives the sample memory
// back first (it moves while a sample is deleted), as for a load
void cGibGobLibrary::poolDelete()
{
    if (!pool() || !s_poolFocus || s_poolLoading || s_poolDeleting)
        return;
    if (!slotFilled(s_poolSlot))
    {
        mtPopups.show(0, "This slot is empty", 1);
        return;
    }
    stopPreview();
    if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP)
        sequencer.stop(); // sample memory moves around while deleting
    if (S->memoryOk)
    {
        if (S->scanning)
        {
            for (int k = 0; k < S->idx.count(); k++)
                const_cast<lib::Entry&>(S->idx.entry(k)).flags |= lib::kFlagSeen;
            S->scanning = false;
        }
        saveIndex();
    }
    S->memoryOk = false;
    S->listCount = 0;
    newFileManager.flushWorkspaceSave();
    if (newFileManager.deleteInstruments((uint8_t)s_poolSlot, (uint8_t)s_poolSlot))
    {
        s_poolDeleting = true;
        ip->blockAllInputs();
        refresh();
    }
    else
        poolDeleted(false);
}

void cGibGobLibrary::poolDeleted(bool ok)
{
    if (s_poolDeleting)
        ip->unblockAllInputs();
    s_poolDeleting = false;
    char msg[40];
    snprintf(msg, sizeof(msg), ok ? "Slot %02d is empty now" : "Could not delete slot %02d", s_poolSlot + 1);
    mtPopups.show(0, msg, ok ? 1 : 2);
    if (ok)
        newFileManager.setProjectStructChanged();
    S->memoryOk = borrowMemory();
    if (S->memoryOk)
    {
        loadIndex();
        S->measureAt = 0;
        refilter();
    }
    refresh();
}

void cGibGobLibrary::back(bool folders)
{
    if (pool())
    {
        // the pool came from the menu / the Sample Load button: back to the main sequencer
        if (folders)
        {
            mtPopups.show(0, "The folders: load onto a track (button 2)", 1);
            return;
        }
        mtInterface.deactivateModule(this);
        mtInterface.activateModule(&gibgobHome, 0);
        return;
    }
    if (folders)
        cGibGobPages::queueFolderBrowser();
    const uint32_t options = cGibGobPages::makeOptions(cGibGobPages::kPageTrack, (cGibGobPages::Origin)origin, track);
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobPages, options);
}

// ---------------------------------------------------------------------------
static bool pressOrRepeat(uint8_t s)
{
    return s == buttonPress || s == buttonHold;
}

// Insert: all / only one-shots / only loops
static void functInsert(uint8_t state)
{
    if (state != buttonPress || !S->memoryOk)
        return;
    stopPreview();
    S->kindFilter = (S->kindFilter + 1) % lib::kKindFilterCount;
    S->top = 0;
    LB->refilter();
    LB->refresh();
}

static void functPlay(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (sequencer.getSeqState() == Sequencer::SEQ_STATE_STOP && !sequencer.isCountingIn())
        playFromStop();
    else
    {
        sequencer.stop();
        setRecArmed(false);
    }
}

static void functUp(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (LB->pool() && s_poolFocus)
        LB->poolStep(-1);
    else
        LB->move(-1);
}
static void functDown(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (LB->pool() && s_poolFocus)
        LB->poolStep(1);
    else
        LB->move(1);
}
// the pool: Left / Right go between the list and the slots; the library: a page
static void functLeft(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (LB->pool())
        LB->poolFocus(false);
    else
        LB->move(-kVisibleRows);
}
static void functRight(uint8_t s)
{
    if (!pressOrRepeat(s))
        return;
    if (LB->pool())
        LB->poolFocus(true);
    else
        LB->move(kVisibleRows);
}

static void functDelete(uint8_t state)
{
    if (state == buttonPress && !S->view.help.active)
        LB->poolDelete();
}

static void functMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (state != buttonPress || S->view.help.active)
        return;
    if (LB->pool() && s_poolFocus)
        LB->poolFocus(false); // a slot chosen: back to the list to pick its sample
    else
        LB->assign();
}

static void functShift(uint8_t state)
{
    if (shiftButton(state))
        LB->refresh();
}

static void functTopRow(uint8_t button, uint8_t state)
{
    const int idx = button - interfaceButton0;
    if (state == buttonPress && idx >= 0 && idx < 8)
        LB->topButton(idx);
}

static void functColour(uint8_t button, uint8_t state)
{
    if (!S->memoryOk || S->view.help.active)
        return;
    if (button == interfaceButtonNote || button == interfaceButtonInstr)
    {
        if (state == buttonPress)
            S->held = button == interfaceButtonNote ? 1 : 2;
        else if (state == buttonRelease)
        {
            S->held = 0;
            LB->refilter(); // a retagged sample may leave this shelf now
        }
        LB->refresh();
        return;
    }
    if (LB->pool() && button == physFx1Button())
    {
        // the pool: hold FX1 + +/- for the slot; a tap alone: favourite
        if (state == buttonPress)
        {
            S->held = 3;
            s_poolSlotMoved = false;
        }
        else if (state == buttonRelease && S->held == 3)
        {
            S->held = 0;
            if (!s_poolSlotMoved)
            {
                const int i = cursorEntry();
                if (i >= 0)
                    S->idx.toggleFavourite(i);
                LB->refilter();
            }
        }
        LB->refresh();
        return;
    }
    if (state != buttonPress)
        return;
    if (button == physFx1Button())
    {
        const int i = cursorEntry();
        if (i >= 0)
            S->idx.toggleFavourite(i);
        LB->refilter();
        LB->refresh();
    }
    else if (button == physFx2Button())
    {
        stopPreview();
        LB->back(true);
    }
}

static void functEncoder(int16_t value)
{
    const bool big = value >= 10 || value <= -10;
    const int dir = value > 0 ? 1 : -1;
    if (S->held == 3 || (LB->pool() && s_poolFocus))
        LB->poolStep(dir * (big ? 8 : 1)); // the pool's slot
    else if (S->held != 0)
        LB->changeTag(dir, big); // big +/-: the whole folder
    else
        LB->move(dir * (big ? kVisibleRows : 1));
}

static void functPattern(uint8_t state)
{
    if (state == buttonPress)
        LB->back(false);
}

static void functSwitchModule(uint8_t button)
{
    LB->eventFunct(eventSwitchModule, LB, &button, 0);
}

static void functMenu(uint8_t state)
{
    if (state == buttonPress && !mtMenuPopup.isPopupVisible() && (shiftActive() || S->view.help.active))
    {
        toggleHelp(S->view.help, LB->ip);
        LB->refresh();
        return;
    }
    if (S->view.help.active)
        return;
    if (state == buttonPress)
        mtMenuPopup.showModulePopup(LB);
    else if (state == buttonRelease)
        mtMenuPopup.hideModulePopup(LB);
}
