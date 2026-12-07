#include "gibgob/SongRecorder.h"

#include "AudioStream.h"
#include "Recorder.h"
#include "TrackerImpl.h"
#include "core/interfacePopups.h"
#include "fileManager.h"
#include "gibgob/SongTake.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "mtStructs.h"

#include <new>
#include <stdio.h>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif
#ifndef __NOINIT
#define __NOINIT(x)
#endif
#ifndef __BSS
#define __BSS(x)
#endif

namespace gibgob
{
namespace songrec
{

namespace
{
constexpr uint32_t kMarginBytes = 64 * 1024; // kept clear after the project's samples
constexpr uint32_t kMinFrames = kRate * 5;   // less room than this: not armed
constexpr uint32_t kWriteChunk = 32 * 1024;  // bytes written to the card per poll (the screen stays alive)
constexpr const char* kFolder = "Song takes";

// the very end of the output (after the master FX, CHIMP OUT and the limiter), both sides
class SongTap : public AudioStream
{
  public:
    SongTap()
      : AudioStream(2, inputQueueArray)
    {
    }
    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
};

struct Saver
{
    FileSystem::FileHandle file;
    uint32_t written; // bytes of sound
    uint32_t total;
    char path[96];
};

struct Ctx
{
    Take take;
    alignas(8) uint8_t tapMemory[sizeof(SongTap)];
    alignas(8) uint8_t connMemory[2][sizeof(AudioConnection)];
    SongTap* tap;
    uint32_t startOffset; // where the take sits in the sample memory (bytes from its start)
    bool asking;
    bool saving;
    Saver saver;
};

// (the fast memory is full: the state lives in the external memory, made at the first use)
__NOINIT(EXTERNAL_RAM) alignas(32) uint8_t s_ctxMemory[sizeof(Ctx)];
__BSS(SRAM_OC) Ctx* s;

void noSongEnd() {}

// the audio callback: the song's last clip has played
void songEnded()
{
    if (s != nullptr && s->take.phase() == Take::Phase::Recording)
        sequencer.stopAtSongEnd();
}

Ctx* ctx()
{
    if (s == nullptr)
    {
        memset(s_ctxMemory, 0, sizeof(s_ctxMemory));
        Ctx* c = reinterpret_cast<Ctx*>(s_ctxMemory);
        new (&c->take) Take();
        s = c;
    }
    return s;
}

// the tap joins the audio once (last in the update order, so it hears this block's output)
void makeTap()
{
    if (s->tap != nullptr)
        return;
    AudioOutput* out = engine.getAudioOutput();
    // (zeroed memory: the audio may walk the update list while the tap joins it)
    DISABLE_GLOBAL_INTERRUPTS();
    SongTap* tap = new (s->tapMemory) SongTap();
    ENABLE_GLOBAL_INTERRUPTS();
    new (s->connMemory[0]) AudioConnection(out->getFinalMixer(AudioOutput::OutputChannels::kLeft), 0, tap, 0);
    new (s->connMemory[1]) AudioConnection(out->getFinalMixer(AudioOutput::OutputChannels::kRight), 0, tap, 1);
    s->tap = tap;
}

void popup(const char* line1, const char* line2 = nullptr)
{
    if (line2)
        mtPopups.show(0, line1, line2, 2);
    else
        mtPopups.show(0, line1, 2);
}

void endTake()
{
    s->take.cancel();
    s->asking = false;
    s->saving = false;
    sequencer.setOnSongEnd(noSongEnd);
}

FileSystem* fs()
{
    return TrackerImpl::getInstance()->getPlatform()->getFileSystem();
}

void timeText(char* out, int len, float seconds)
{
    const int t = (int)seconds;
    snprintf(out, (size_t)len, "%d:%02d", t / 60, t % 60);
}

bool startSaving()
{
    FileSystem* f = fs();
    if (f == nullptr || !f->isSdCardInserted())
    {
        popup("No card in: the take is kept", "Put a card in and press Middle");
        return false;
    }
    const char* project = newFileManager.getCurrentProjectName();
    if (project == nullptr || project[0] == 0)
        project = "Untitled";
    char folder[80];
    if (!f->exists("Export"))
        f->mkdir(0, "Export");
    snprintf(folder, sizeof(folder), "Export/%s", project);
    if (!f->exists(folder))
        f->mkdir(0, folder);
    snprintf(folder, sizeof(folder), "Export/%s/%s", project, kFolder);
    if (!f->exists(folder))
        f->mkdir(0, folder);
    Saver& sv = s->saver;
    int n = 1;
    for (; n <= 999; n++)
    {
        snprintf(sv.path, sizeof(sv.path), "%s/Take %02d.wav", folder, n);
        if (!f->exists(sv.path))
            break;
    }
    if (n > 999)
    {
        popup("Too many song takes", "Move some off the card");
        return false;
    }
    auto [ok, h] = f->openFile(sv.path, FileSystem::FileOpenMode::kWriteCreateNew);
    if (!ok)
    {
        popup("Could not write the card", "The take is kept");
        return false;
    }
    uint8_t header[44];
    wavHeader(header, s->take.frames());
    if (f->writeFile(header, sizeof(header), h) != (int32_t)sizeof(header))
    {
        f->closeFile(h);
        f->remove(sv.path);
        popup("Could not write the card", "The take is kept");
        return false;
    }
    sv.file = h;
    sv.written = 0;
    sv.total = s->take.frames() * 4;
    return true;
}

// one piece of the sound onto the card; false when finished (or failed)
void saveStep()
{
    FileSystem* f = fs();
    Saver& sv = s->saver;
    uint32_t n = sv.total - sv.written;
    if (n > kWriteChunk)
        n = kWriteChunk;
    if (n > 0)
    {
        const uint8_t* from = reinterpret_cast<const uint8_t*>(s->take.data()) + sv.written;
        if (f->writeFile(from, n, sv.file) != (int32_t)n)
        {
            f->closeFile(sv.file);
            f->remove(sv.path);
            s->saving = false;
            s->asking = true;
            popup("Card write failed (full?)", "The take is kept");
            return;
        }
        sv.written += n;
        if (sv.written < sv.total)
            return;
    }
    f->closeFile(sv.file);
    // the path without "Export/"
    popup("Song take saved", sv.path + 7);
    endTake();
}
} // namespace

AUDIO_CORE_RAM void SongTap::update(void)
{
    audio_block_t* l = receiveReadOnly(0);
    audio_block_t* r = receiveReadOnly(1);
    if (s != nullptr)
    {
        const Take::Phase p = s->take.phase();
        if (p != Take::Phase::Off && p != Take::Phase::Done)
        {
            const bool playing = sequencer.isPlay() && !sequencer.isCountingIn();
            s->take.block(l ? l->data : nullptr, r ? r->data : nullptr, AUDIO_BLOCK_SAMPLES, playing);
        }
    }
    if (l)
        release(l);
    if (r)
        release(r);
}

State state()
{
    if (s == nullptr)
        return State::Off;
    if (s->saving)
        return State::Saving;
    if (s->asking)
        return State::Ask;
    switch (s->take.phase())
    {
        case Take::Phase::Armed: return State::Armed;
        case Take::Phase::Recording: return State::Recording;
        case Take::Phase::Tail: return State::Tail;
        case Take::Phase::Done: return State::Ask; // (poll() asks in a moment)
        default: return State::Off;
    }
}

void toggleArm(char* msg, int msgLen)
{
    msg[0] = 0;
    ctx();
    switch (state())
    {
        case State::Armed:
            endTake();
            snprintf(msg, (size_t)msgLen, "Song rec off");
            return;
        case State::Recording:
        case State::Tail:
            snprintf(msg, (size_t)msgLen, "Recording: Play stops the take");
            return;
        case State::Ask:
        case State::Saving:
            return;
        case State::Off:
            break;
    }
    if (recorder.isRecordingActive())
    {
        snprintf(msg, (size_t)msgLen, "The recorder is busy");
        return;
    }
    // the free end of the sample memory
    const uint32_t used = mtProject.used_memory + kMarginBytes;
    uint8_t* start = (uint8_t*)externalRamSampleMemory + used;
    start = (uint8_t*)(((uintptr_t)start + 31) & ~(uintptr_t)31);
    uint8_t* end = (uint8_t*)externalRamSampleMemory + SAMPLE_MEMORY_SIZE;
    const uint32_t frames = end > start ? (uint32_t)(end - start) / 4 : 0;
    if (frames < kMinFrames)
    {
        snprintf(msg, (size_t)msgLen, "Sample memory is full");
        return;
    }
    makeTap();
    s->startOffset = (uint32_t)(start - (uint8_t*)externalRamSampleMemory);
    s->asking = s->saving = false;
    s->take.arm((int16_t*)start, frames);
    sequencer.setOnSongEnd(songEnded);
    char t[12];
    timeText(t, sizeof(t), maxSeconds());
    snprintf(msg, (size_t)msgLen, "Song rec armed (up to %s): Play", t);
}

void poll()
{
    if (s == nullptr)
        return;
    const State st = state();
    if (st == State::Off)
        return;
    // the take's memory taken back (a sample loaded, the sample recorder): it is gone
    if (mtProject.used_memory + kMarginBytes > s->startOffset || (st != State::Saving && recorder.isRecordingActive()))
    {
        if (s->saving)
            fs()->closeFile(s->saver.file);
        endTake();
        popup("Song take dropped", "Its memory was needed for a sample");
        return;
    }
    if (s->take.phase() == Take::Phase::Done && !s->asking && !s->saving)
    {
        sequencer.setOnSongEnd(noSongEnd);
        if (s->take.frames() < (uint32_t)kRate / 4)
        {
            endTake(); // stopped right away: nothing to keep
            popup("Song take too short");
            return;
        }
        s->asking = true;
        if (s->take.full())
            popup("Memory full: the take ends here");
    }
    if (s->saving)
        saveStep();
}

float seconds()
{
    return s == nullptr ? 0.0f : (float)s->take.frames() / (float)kRate;
}

float maxSeconds()
{
    return s == nullptr ? 0.0f : (float)s->take.capacity() / (float)kRate;
}

bool full()
{
    return s != nullptr && s->take.full();
}

int saveProgress()
{
    if (s == nullptr || !s->saving || s->saver.total == 0)
        return 0;
    return (int)((uint64_t)s->saver.written * 100 / s->saver.total);
}

void save()
{
    if (s == nullptr || !s->asking || s->saving)
        return;
    if (startSaving())
    {
        s->asking = false;
        s->saving = true;
    }
}

void discard()
{
    if (s == nullptr || s->saving)
        return;
    if (s->asking || s->take.phase() == Take::Phase::Done)
    {
        endTake();
        popup("Song take deleted");
    }
}

} // namespace songrec
} // namespace gibgob
