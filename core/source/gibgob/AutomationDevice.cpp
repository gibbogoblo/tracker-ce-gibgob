// GibGob OS automation on the Mini: the project's lanes file and the link to the synth parts

#include "gibgob/AutomationDevice.h"
#include "gibgob/Automation.h"

#include "TrackerImpl.h"
#include "fileManager.h"
#include "fileTransfer.h"
#include "gibgob/MelodicTrack.h"
#include "interruptsControl.h"
#include "mtSequencer.h"
#include "mtStructs.h"
#include <stdio.h>
#include <string.h>

namespace gibgob
{
namespace automation
{

namespace
{

const char* const kWorkspaceFile = "Workspace/automation.bin";
const char* const kFileName = "automation.bin";
constexpr uint32_t kMagic = 0x54554147; // "GAUT"
constexpr uint16_t kVersion = 1;

struct FileHeader
{
    uint32_t magic;
    uint16_t version;
    uint16_t laneSize;
    uint16_t laneCount;
    uint16_t pad;
};

struct Lock
{
    Lock() { DISABLE_AUDIO_INTERRUPTS(); }
    ~Lock() { ENABLE_AUDIO_INTERRUPTS(); }
};

FileSystem* fs()
{
    return TrackerImpl::getInstance()->getPlatform()->getFileSystem();
}

Synth& synth()
{
    return TrackerImpl::getInstance()->getSynth();
}

void applyToSynth(int part, int paramId, float value)
{
    synth().setAutomation(part, paramId, value);
}

void clearSynthPart(int part)
{
    synth().clearAutomation(part);
}

int trackPartOf(int track)
{
    const int sound = getSound(current(), track);
    if (!isSynthInstrument(sound))
        return -1;
    const int part = sound - kSampleInstrumentsCount - kMidiInstrumentsCount;
    return part >= 0 && part < kSynthParts ? part : -1;
}

} // namespace

void init()
{
    g_apply = applyToSynth;
    g_clearPart = clearSynthPart;
    g_trackPart = trackPartOf;
}

void newProject()
{
    {
        Lock lock;
        reset();
    }
    setDirty(true);
    saveWorkspace();
}

void loadWorkspace()
{
    {
        Lock lock;
        stop();
        reset();
    }
    setDirty(false);
    FileSystem* f = fs();
    if (f == nullptr || !f->exists(kWorkspaceFile))
        return;
    auto [ok, h] = f->openFile(kWorkspaceFile, FileSystem::FileOpenMode::kRead);
    if (!ok)
        return;
    FileHeader hd;
    memset(&hd, 0, sizeof(hd));
    bool good = f->readFile(&hd, sizeof(hd), h) == (int32_t)sizeof(hd) && hd.magic == kMagic &&
                hd.version == kVersion && hd.laneSize == sizeof(Lane);
    for (int i = 0; good && i < hd.laneCount && i < kPoolSize; i++)
    {
        Lane l;
        good = f->readFile(&l, sizeof(l), h) == (int32_t)sizeof(l);
        if (good)
        {
            Lock lock;
            importLane(l);
        }
    }
    f->closeFile(h);
    setDirty(false);
}

void saveWorkspace()
{
    FileSystem* f = fs();
    if (f == nullptr)
        return;
    if (!dirty() && f->exists(kWorkspaceFile))
        return;
    if (f->exists(kWorkspaceFile))
        f->remove(kWorkspaceFile);
    auto [ok, h] = f->openFile(kWorkspaceFile, FileSystem::FileOpenMode::kWriteCreateNew);
    if (!ok)
        return;
    // the lanes in use, one at a time (no big buffer)
    int count = 0;
    for (int i = 0; i < kPoolSize; i++)
        count += lane(i) != nullptr ? 1 : 0;
    FileHeader hd;
    memset(&hd, 0, sizeof(hd));
    hd.magic = kMagic;
    hd.version = kVersion;
    hd.laneSize = sizeof(Lane);
    hd.laneCount = (uint16_t)count;
    bool good = f->writeFile(&hd, sizeof(hd), h) == (int32_t)sizeof(hd);
    for (int i = 0; i < kPoolSize && good; i++)
    {
        const Lane* l = lane(i);
        if (l != nullptr)
            good = f->writeFile(l, sizeof(Lane), h) == (int32_t)sizeof(Lane);
    }
    f->closeFile(h);
    if (good)
        setDirty(false);
}

int trackSynthPart(int track)
{
    const int part = trackPartOf(track);
    return part >= 0 && synth().hasPatch(part) ? part : -1;
}

void copyProjectFile(const char* fromFolder, const char* toFolder)
{
    FileSystem* f = fs();
    if (f == nullptr || fromFolder == nullptr || toFolder == nullptr)
        return;
    char src[256], dst[256];
    snprintf(src, sizeof(src), "%s/%s", fromFolder, kFileName);
    snprintf(dst, sizeof(dst), "%s/%s", toFolder, kFileName);
    if (!f->exists(src))
    {
        // a project without automation: none in the destination either (not the last project's)
        if (f->exists(dst))
            f->remove(dst);
        return;
    }
    cFileTransfer::copyFile(f, src, dst);
}

} // namespace automation
} // namespace gibgob
