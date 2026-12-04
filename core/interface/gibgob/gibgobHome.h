#ifndef GIBGOB_HOME_H_
#define GIBGOB_HOME_H_

#include "core/modulesBase.h"
#include "gibgob/MainSeqControl.h"
#include "gibgob/MelodicTrack.h"

// GibGob OS main sequencer: every track as a wavy row, the selected one wide. Drum and BONOBONGO
// tracks are sequenced and locked here, step by step; Melodic, Slice and Stretch tracks show their
// notes (Middle: the piano roll). Button 1: the song (gibgobSong.h).
// Shortcuts: gibgobHelp.h (kHelpMain), Shift + Menu.
class cGibGobHome : public ModuleBase
{
  public:
    // what a held coloured button changes with +/-
    enum Param : uint8_t
    {
        kParamNone = 0,
        // the track (on its name, or on a piano-roll track)
        kParamLength,    // Note
        kParamVelocity,  // Instr: how hard the top row plays / records
        kParamSound,     // FX1
        kParamPitch,     // FX2: the note the top row plays
        kParamAllLength, // Shift + Note: every track's length
        kParamTempo,     // Shift + FX1
        kParamSwing,     // Shift + FX2
        // a step (on a step track's step)
        kParamProb,      // Note
        kParamStepVel,   // Instr
        kParamNudge,     // FX1
        kParamStepPitch, // FX2
        kParamRatchet,   // Shift + Note: small +/- speed, big +/- length
        kParamSample,    // Shift + Instr: the step's own sample
        kParamFx1,       // Shift + FX1: the step's first effect (Up/Down: which, +/-: how much; BONOBONGO: a lock)
        kParamFx2,       // Shift + FX2
    };

    virtual void update();
    virtual void start(uint32_t options); // options: homeOptions(track)
    virtual void stop();
    virtual void initDisplayControls();
    virtual void destroyDisplayControls() {}

    void setDefaultScreenFunct();
    void refresh();

    // where the cursor is
    bool stepTrack() const; // the selected track is a step track
    int page() const;       // the selected track's page (16 steps)
    int stepNotes(int track, int step, int* out, int maxOut);

    // actions
    void selectTrack(int delta);
    void moveCursor(int delta);
    void middle();
    void openPianoRoll();
    void openTrackPage();
    void openSong();
    void openClipLaunch(); // Shift + button 1
    void toggleStep(int step);
    void deleteStep();
    void clearTrack();
    void duplicate();
    void toggleMute(int track);
    void toggleSolo(int track);
    void changeParam(int dir, bool big);
    void changeTrackParam(int dir, bool big);
    void changeDrumStep(int track, const int* idx, int n, int dir, bool big); // ratchet / sample
    void changeStepFx(int dir, bool big);
    void pickStepFx(int dir);
    void previewLocks(const gibgob::StepFx& fx);
    void markFill(int fill);
    void clearFillMark();
    void copyStep();
    void pasteStep();
    void copyPage();
    void pastePage();
    void changePattern(int delta);
    bool cycleKind(int dir); // a top button held: that track's kind
    void trackButton(int track, bool pressed);
    void releaseAllButtons();
    void openWelcome();
    void welcomeMove(int d);
    void welcomeChoose();
    // the genre starter (Starter.h): tracks 1-4 after the welcome window
    void startStarter(int choice);
    bool starterPoll();
    bool starterBusy() const;
    // Shake the Tree
    void shakeStart();
    void shakeKeep();
    void shakeBack(bool removeSlot);
    bool shakePoll();
    bool shakeBusy() const;
    bool shaking(int track) const;

    int sel = 0;        // the selected track
    int cursor = 0;     // the selected track's step (0 .. length - 1)
    bool onName = false; // the cursor is on the track name (left of step 1)
    Param param = kParamNone;
    bool patternHeld = false; // button 1 held: small +/- change the pattern
    bool patternUsed = false;
    bool insertDown = false;  // Insert: on a step, held while playing = the fill; on a name / notes: tap = mute, hold = solo
    bool insertUsed = false;
    uint32_t insertAt = 0;
    int soloTrack = -1;
    uint8_t muteBeforeSolo[8] = { 0 };
    int velocity = 100; // how hard the top row plays
    uint32_t auditionOffAt = 0;

    bool held[8] = { false };
    bool heldRecording[8] = { false };
    bool heldUsed[8] = { false }; // a top button's track kind was changed while it was held
    uint8_t heldPitch[8] = { 0 };
    bool perfHeld[8] = { false };

    int lastPattern = -1;
    int lastPlay[8] = { -2, -2, -2, -2, -2, -2, -2, -2 };
    uint8_t lastSounding = 0;
    uint8_t lastPerfActive = 0;
    bool lastShift = false;

    gibgob::MainSeqView* view = nullptr; // in the external memory
    hControl control = -1;
    char (*barText)[16] = nullptr; // [8] (external memory: the fast memory is full)
};

extern cGibGobHome gibgobHome;

// short display name of an instrument slot
void gibgobSoundName(uint8_t instrument, char* out, int outLen);

#endif
