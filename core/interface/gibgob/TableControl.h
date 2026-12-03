#ifndef GIBGOB_TABLECONTROL_H_
#define GIBGOB_TABLECONTROL_H_

#include "displayControls.h"
#include "gibgob/ChordCanopy.h"
#include "gibgob/gibgobUi.h"

namespace gibgob
{

// A simple table of text cells with a cursor, used by the settings pages.
// the track settings (GibGob OS 0.50): the track's band on top, its settings as large tiles
struct TrackCardView
{
    static constexpr int kTiles = 8; // 2 columns, 4 rows
    struct Tile
    {
        char label[16];
        char value[24];
        char hint[48]; // the selected tile's, in the info strip ("Middle: rename")
        int8_t fill;   // 0..100 a bar, -1: none
        bool action;   // Middle does something here (drawn with an arrow)
    };
    int track = 0;
    char name[24] = { 0 };
    char kind[12] = { 0 };
    uint32_t color = 0; // the kind's colour
    bool muted = false;
    Tile tiles[kTiles];
    int cursor = 0;
};

// the Sample pool's column beside the library (0.61): the project's sample slots
struct PoolPaneView
{
    static constexpr int kRows = 10;
    int rows = 0;
    int firstSlot = 0;
    int targetSlot = 0; // where the next sample loads (the pool's cursor)
    bool focus = false; // the D-pad is in the pool (else in the library)
    char header[24] = { 0 };
    char name[kRows][24];
    bool filled[kRows] = { false };
};

struct TableView
{
    static constexpr int kMaxRows = 12;
    static constexpr int kMaxCols = 5;

    int rows = 0;
    int cols = 0;
    int colX[kMaxCols] = { 0 };
    const char* header[kMaxCols] = { nullptr }; // nullptr in [0] = no header row
    char cell[kMaxRows][kMaxCols][20];
    uint32_t rowColor[kMaxRows] = { 0 }; // accent of the row's cursor, 0 = white
    int cursorRow = 0;
    int cursorCol = 0;

    char title[56] = { 0 };
    char mode[12] = { 0 };
    uint32_t modeColor = 0;
    bool shift = false;
    bool keyboard = false; // on-screen keyboard is open: draw only a backdrop
    BottomBar bar;
    HelpView help;
    const CanopyView* canopy = nullptr; // set: draw the Chord Canopy instead of the table
    const TrackCardView* card = nullptr; // set: draw the track settings tiles instead of the table
    const PoolPaneView* pool = nullptr; // set: the table stops at tableRight, the pool beside it
    int tableRight = 0;
    const ParamBox* params = nullptr;   // set: 4 coloured boxes in the info strip
    int8_t selectedParam = -1;
};

class TableControl : public cDisplayControl
{
  public:
    TableControl(strControlProperties* properties = nullptr);
    virtual ~TableControl() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { view = (TableView*)data; }

  private:
    TableView* view = nullptr;
};

} // namespace gibgob

#endif
