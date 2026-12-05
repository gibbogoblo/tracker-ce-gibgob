#ifndef GIBGOB_PIANOROLL_H_
#define GIBGOB_PIANOROLL_H_

#include "core/modulesBase.h"
#include "gibgob/PianoRollControl.h"
#include "gibgob/Impro.h"

class cPianoRoll : public ModuleBase
{
  public:
    enum Param : uint8_t
    {
        kParamProb = 0,  // Note button  (green)
        kParamVelocity,  // Instr button (yellow)
        kParamNudge,     // FX1 button   (purple)
        kParamInversion, // FX2 button   (light blue)
        kParamCount
    };

    enum class Mode : uint8_t
    {
        Idle,    // d-pad moves the ghost cursor
        BoxDrag, // Insert pressed once: dragging a selection box
        Move,    // notes selected: d-pad moves them
    };

    enum class Menu : uint8_t
    {
        None,
        Quantize, // Shift + Note
        Acid,     // Shift + Instr
        Picker,   // note picker, opened from the Acid menu
        Arp,      // Shift + FX1
        Impro,    // Shift + FX2: the riff machine
    };

    virtual void update();
    virtual void start(uint32_t options); // options = track index
    virtual void stop();
    virtual void initDisplayControls();
    virtual void destroyDisplayControls() {}

    void setDefaultScreenFunct();
    void refreshView();

    // actions
    void pressUp();
    void pressDown();
    void pressLeft();
    void pressRight();
    void pressMiddle();
    bool assignSliceToHeld(); // slice track: held top button + Middle
    void pressInsert();
    void toggleSlide(); // Shift + Insert
    void sliceFxButton(int fx); // a slice track: Shift + top
    void pressDelete();
    void toggleShift();
    void changeParam(int delta);
    void changeLength(int deltaGrid);
    void changeZoom(int delta);
    void topButton(int button, bool pressed);
    void releaseAllButtons();
    void auditionGhost(bool on);
    void openTrackPage();
    void openChordPage();
    void utility(int button); // an Edit menu tool (Shift + Note)
    void copyOrPaste();

    // helpers
    void moveCursor(int dTicks, int dPitch);
    void moveSelection(int dTicks, int dPitch);
    void placeGhost();
    int selectUnderCursor();
    int selectInBox();
    void clearSelection();
    int selectionCount();
    void topTool(int button);
    void changeLengthBars(int dir);
    bool padsMode(); // sliced sample: the top row plays slices instead of chords
    bool singMode(); // the track's synth sings syllables (LILITRON): the top row picks them
    bool lockMode(); // the track's synth plays a whole chord from one note (GELADA, Canopy "One note")
    // a held top button's note: up / down by `semis` (Up/Down, +/-); false if none is held
    bool retuneHeld(int semis);
    int chordNoteCount();
    int findEditNote(int tick, int pitch); // note under the cursor (start within +-10, or covering)

    // menus
    void openMenu(Menu m);
    void closeMenu(bool apply);
    void refreshMenu();
    void menuMove(int dCol, int dRow);
    void menuChange(int delta, bool big);
    void menuMiddle();
    void menuTopButton(int button);
    void pickerToggle();

    Menu menu = Menu::None;
    int quantCol = 0;            // 0 = Quantize, 1 = Humanize
    int quantAmount[2] = { 10, 4 };
    gibgob::AcidOptions acid;
    gibgob::TrackSettings arpBackup;
    gibgob::impro::Options improOpts;
    uint32_t improSeed = 1;
    void improTake(bool fresh); // the take (selected notes) again, with a new seed or the same one
    void improDrop();           // the take out
    uint8_t pickerMask[16] = { 0 };

    int track = 0;
    int chordSlot = -1; // palette slot of the ghost chord, -1 = single note
    int syllable = 0;   // a singing synth: what the ghost (and the top buttons) sing
    int inversion = 0;
    int velocity = 100;
    int chance = 100; // % for new notes
    int nudge = 0;
    int lengthTicks = 48;
    int zoom = 0;
    uint8_t param = kParamProb;
    bool paramHeld = false; // a coloured button is held: +/- change `param`
    Mode mode = Mode::Idle;
    bool autoAudition = false;
    uint32_t auditionOffAt = 0;
    int lastPlayheadDrawn = -2;

    bool held[8] = { false };
    bool heldIsNote[8] = { false }; // held to play its own note (can be retuned while held)
    bool heldRecording[8] = { false };
    bool heldFeel[8] = { false };      // a chord played through the track's feel (strum, arp, humanize)
    bool heldFx[8] = { false };        // a slice track: Shift + top = an FX lane effect, on while held
    uint8_t heldNotes[8][gibgob::kMaxChordNotes];
    uint8_t heldCount[8] = { 0 };

    // ---- a whistle take (Rec held 1 s): the notes it found, previewed ----
    static constexpr uint32_t kOptionWhistle = 0x200; // start(): begin a whistle take
    enum class Whistle : uint8_t
    {
        None,
        Taking,  // count-in and recording
        Preview, // the notes are in; Middle keeps them, Delete throws them away
    };
    Whistle whistle = Whistle::None;
    int wOctaves = -2;
    int wKey = 0;
    uint8_t wSnap = 1;
    int wGrid = 3; // index into the grid choices (1/16)
    bool wSlides = true;
    int wBackupCount = 0; // the track's notes before the take (s_whistleBackup, external RAM)
    uint32_t wLastDraw = 0;
    void startWhistle();
    void whistlePoll();
    void applyWhistle();
    void keepWhistle();
    void dropWhistle();
    void changeWhistle(int which, int dir);
    void keepIfPreview(); // any other edit keeps the take first

    // ---- the automation view (hold Menu 0.5 s; a tap still opens the menu, on release) ----
    bool autoMode = false;
    bool menuDown = false;
    bool menuHoldDone = false;
    uint32_t menuDownAt = 0;
    void toggleAuto();
    void autoRefresh(); // (from refreshView)
    void autoMove(int dSteps);
    void autoLane(int dir);
    void autoMiddle();
    void autoChange(int dir, bool big);
    void autoDelete();
    void autoTop(int button);
    void autoPickMove(int d);
    void autoPick();
    void openAutoPicker(bool replace);
    bool autoPicking();

    gibgob::PianoRollView view;
    hControl grid = -1;
    char titleText[40];
    char barText[8][16];
};

extern cPianoRoll pianoRoll;

#endif
