#ifndef GIBGOB_LIBRARY_PAGE_H_
#define GIBGOB_LIBRARY_PAGE_H_

#include "core/modulesBase.h"
#include "gibgob/TableControl.h"

// GibGob OS sample library (track assign): every WAV in /Instruments,
// /Samples and /Recordings*, by genre and category, with favourites and the
// recently used. Opened with Middle on a track's Sound row.
//   top 1-8      : genres (All .. Mine, Favourites, Recent), then categories
//   Shift        : back to the genres
//   Up/Down, +/- : move (each sample plays)   Left/Right: a page
//   Middle       : load it onto the track
//   hold Note / Instr + +/- : its genre / category (big +/-: its whole folder)
//   FX1: favourite
//   FX2          : the folders (the file browser)    Button 1: back
class cGibGobLibrary : public ModuleBase
{
  public:
    virtual void update();
    virtual void start(uint32_t options);
    virtual void stop();
    virtual void initDisplayControls();
    virtual void destroyDisplayControls() {}

    static uint32_t makeOptions(int track, int origin) { return ((uint32_t)origin << 4) | (uint32_t)(track & 7); }
    // the Sample pool (Menu > Sample Pool, the Sample Load button): the library loads into the
    // project's sample slots, one after another (each load moves on to the next empty slot)
    static constexpr int kOriginPool = 15;
    static constexpr uint32_t kPoolOptions = (uint32_t)kOriginPool << 4;
    bool pool() const { return origin == kOriginPool; }
    void poolLoad();
    void poolStep(int delta);
    void poolDone(bool ok);
    void fillPoolPane();
    void poolFocus(bool on);
    void poolDelete();
    void poolDeleted(bool ok);

    void setDefaultScreenFunct();
    void refresh();
    void refilter();
    void move(int delta);
    void topButton(int b);
    void changeTag(int delta, bool folder);
    void assign();
    void back(bool folders);

    int track = 0;
    int origin = 0;
    hControl table = -1;
    char titleText[32];
};

extern cGibGobLibrary gibgobLibrary;

#endif
