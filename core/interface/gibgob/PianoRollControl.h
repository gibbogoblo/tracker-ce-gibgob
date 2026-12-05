#ifndef GIBGOB_PIANOROLLCONTROL_H_
#define GIBGOB_PIANOROLLCONTROL_H_

#include "displayControls.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/Automation.h"
#include "gibgob/gibgobUi.h"
#include "mtSequencer.h"

namespace gibgob
{

// a settings menu drawn over the piano roll (Quantize / Acid / Arp)
struct MenuRow
{
    char label[20];
    char value[20];
    bool isAction; // a row you press Middle on (e.g. "Apply", "Go Ape")
};

struct PianoMenuView
{
    static constexpr int kMaxRows = 9;
    bool active = false;
    char title[48] = { 0 };
    int cols = 1;            // 2 = two columns side by side (Quantize | Humanize)
    char colTitle[2][14] = { { 0 }, { 0 } };
    int colCursor = 0;
    int rows = 0;            // rows per column
    MenuRow row[kMaxRows];   // two columns: row[0] = left value, row[1] = right value
    int cursor = 0;          // -1 = column titles (two-column menus)
    char hint[64] = { 0 };
    uint32_t accent = 0xFFFFFF;
    // two-column menus: a grid of tool buttons under the columns (2 rows of 5)
    static constexpr int kMaxTools = 10;
    int toolCount = 0;
    char tool[kMaxTools][12] = {};
    bool toolOn[kMaxTools] = {}; // a tool that is switched on (Ghosts)
    int toolCursor = -1;         // the tool under the cursor (-1: none)
};

// a horizontal keyboard for picking notes
struct PickerView
{
    bool active = false;
    int firstPitch = 36;
    int keys = 36;
    int cursor = 48;
    uint8_t mask[16] = { 0 }; // picked pitches, one bit each
};

// The automation view (hold Menu): one lane of the track's synth parameters at a time.
// (Plain data, kept in external RAM by the piano roll.)
static constexpr int kAutoMaxPick = 128; // parameters listed in the picker
static constexpr int kAutoPickRows = 9;  // picker rows on screen
struct AutoView
{
    bool synth;           // the track plays a synth (else: a note says so)
    int laneCount;        // the track's lanes in this pattern (0..7)
    int laneSel;          // the one shown
    bool hasLane;
    automation::Lane lane; // (a copy of it)
    int base;             // the sound's own value 0..255 (the dashed line), -1: none
    int cursorStep;
    int onKey;            // keyframe under the cursor, -1
    int segment;          // slope under the cursor (keyframe it starts at), -1
    char paramName[40];
    char valueText[24];   // the value at the cursor, as the knob shows it
    // the parameter picker (top 8 = a new lane, the shown lane's button again = change it)
    bool picking;
    bool pickReplace;
    int pickCount, pickCursor, pickFirst;
    uint16_t pickParam[kAutoMaxPick];
    uint8_t pickUsed[kAutoMaxPick]; // already a lane on this track
    char pickName[kAutoMaxPick][28];
};

// Everything the piano roll needs to draw one frame.
struct PianoRollView
{
    const Sequencer::strPattern* pattern = nullptr;
    int track = 0;

    int firstTick = 0; // left edge of the view, in micro steps
    int stepsVisible = 16;
    int gridTicks = 48; // one square
    int topPitch = 72;  // highest visible pitch
    int rowsVisible = 12;
    int patternTicks = 16 * 48;

    int cursorTick = 0;
    int cursorPitch = 60;
    int ghostLength = 48;
    int ghostNudge = 0;
    uint8_t ghostPitches[kMaxChordNotes] = { 60 };
    int ghostCount = 1;
    bool showGhost = true;

    // box selection (Insert)
    bool boxActive = false;
    int boxTick1 = 0, boxTick2 = 0; // start ticks of the corner squares
    int boxPitch1 = 0, boxPitch2 = 0;

    int playheadTick = -1; // -1 = stopped

    // slice track: rows are slices 1..sliceCount (notes 24..), 0 = piano
    int sliceCount = 0;
    // ghost notes: the other melodic tracks' notes, faint, and the keys they
    // play at the cursor lit (view only)
    bool otherTracks = false;
    int8_t sliceButton[8] = { 0, 1, 2, 3, 4, 5, 6, 7 }; // slice of each top button
    bool shift = false;
    // a top button being retuned: its row lit across the grid
    int highlightPitch = -1;
    uint32_t highlightColor = 0;
    // a singing synth (LILITRON): each note shows its syllable
    const char* const* syllables = nullptr;
    int ghostSyllable = 0;
    // a chord synth (GELADA): a note that carries a Canopy chord shows its name ("m7"); the
    // labels of palette chords 1..15, or nullptr. ghostChordSlot: the ghost's chord (0 none)
    const char (*chordLabels)[8] = nullptr;
    int ghostChordSlot = 0;

    char title[56] = { 0 };
    char mode[12] = { 0 };
    uint32_t modeColor = 0;
    ParamBox params[4];
    int selectedParam = 0;

    BottomBar bar;
    const AutoView* autoView = nullptr; // set: the automation view instead of the notes
    HelpView help;
    PianoMenuView menu;
    PickerView picker;
};

class PianoRollControl : public cDisplayControl
{
  public:
    PianoRollControl(strControlProperties* properties = nullptr);
    virtual ~PianoRollControl() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { view = (PianoRollView*)data; }

  private:
    PianoRollView* view = nullptr;
};

} // namespace gibgob

#endif
