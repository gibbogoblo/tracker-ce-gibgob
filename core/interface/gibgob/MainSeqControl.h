#ifndef GIBGOB_MAINSEQCONTROL_H_
#define GIBGOB_MAINSEQCONTROL_H_

// The main sequencer (GibGob OS 0.50): every track as a wavy band, the selected one wide with its
// step values above and below. Step tracks (Drum, BONOBONGO) show 16 steps a page, in groups of 4
// (a lighter and a darker group in turn); piano-roll tracks (Melodic, Slice, Stretch) show their
// notes over the same 16 steps.

#include "displayControls.h"
#include "gibgob/gibgobUi.h"

namespace gibgob
{

struct MainSeqRow
{
    static constexpr int kMaxNotes = 24;
    char name[12] = { 0 };
    char tag[10] = { 0 };   // the kind: "DRUM", "BONGO", "SLICE", "STRETCH", "SYNTH" ...
    uint32_t color = 0;     // the kind's colour
    bool steps = true;      // a step track (else: notes)
    bool muted = false;
    bool soloed = false;
    bool sounding = false;
    uint16_t hit = 0;       // step tracks: bit per step on the page
    uint16_t exists = 0;    // bit per step on the page: inside the track's length
    uint16_t fillOnly = 0;
    uint16_t noFill = 0;
    int8_t play = -1;       // the step playing, on this page (-1: not here)
    // piano-roll tracks: the notes on the page, in quarter steps (0 .. 64) and their pitch range
    uint8_t noteCount = 0;
    uint8_t noteFrom[kMaxNotes] = { 0 };
    uint8_t noteTo[kMaxNotes] = { 0 };
    uint8_t notePitch[kMaxNotes] = { 0 };
    uint8_t pitchLo = 60, pitchHi = 60;
};

struct MainSeqView
{
    static constexpr int kTracks = 8;
    static constexpr int kSteps = 16;

    MainSeqRow rows[kTracks];
    int sel = 0;          // the selected track
    int cursor = 0;       // step on the page 0..15, -1 = on the track name
    int firstStep = 0;    // the page's first step (0-based)
    bool fillOn = false;  // Insert held while playing

    // the info strip: title, REC/FILL tag, the 4 coloured-button values
    char title[64] = { 0 };
    char mode[12] = { 0 };
    uint32_t modeColor = 0;
    char cloudLabel[4][10] = { { 0 } };
    char cloudValue[4][10] = { { 0 } };
    int cloudLit = -1;

    // the selected step track: the parameter names and each step's locked values
    char labelTop[2][10] = { { 0 } };
    char labelBot[2][10] = { { 0 } };
    char lockTop[kSteps][2][7] = { { { 0 } } };
    char lockBot[kSteps][2][7] = { { { 0 } } };
    uint16_t fxMark = 0; // steps with effects / locks

    // Shift + FX1 / FX2 held: the effect (lock) list drops down from that box
    static constexpr int kFxListMax = 16;
    int fxList = -1;
    int fxCount = 0;
    int fxSel = 0;
    const char* fxNames[kFxListMax] = { nullptr };

    bool shift = false;
    BottomBar bar; // the tracks (play / record); with Shift the CHIMP OUT effects
    HelpView help;
    WelcomeView welcome;
};

class MainSeqControl : public cDisplayControl
{
  public:
    MainSeqControl(strControlProperties* properties = nullptr);
    virtual ~MainSeqControl() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { view = (MainSeqView*)data; }

  private:
    MainSeqView* view = nullptr;
};

// where things are (the module and the tests use them too)
namespace mainseq
{
constexpr int kTop = kInfoY + kInfoH + 6; // the bands
constexpr int kBot = kBottomBarY - 8;
constexpr int kNameX = 16;
constexpr int kX0 = 182; // step 1's centre
constexpr int kStepX = 38;
constexpr int kBigBand = 150;
} // namespace mainseq

} // namespace gibgob

#endif
