#ifndef GIBGOB_SAMPLE_PAGE_H_
#define GIBGOB_SAMPLE_PAGE_H_

#include "core/modulesBase.h"

// GibGob OS sample overview: a sample track's sound on the synth editor's screen (SampleEditView.h).
// Button 2 on a sample track (options: the track).
//   top 1-8      : Main, Play, Filter, Amp, LFO, Env (slice samples: Slice), FX, Sample
//   Shift + top  : Init, Go Ape, -, -, Compare, Revert, -, Back (a slice sample: plays 8 of its slices)
//   colour btns  : jump to the 4 boxes at the top (again: back)
//   Middle       : play the track (Main: the play mode under the cursor; Sample: the action)
//   pads         : play the sample at the pad's note
//   Delete       : the value back to its default
//   button 2     : Chord Canopy (melodic and stretch tracks)
// Shortcuts: gibgobHelp.h (kHelpSample), Shift + Menu.
class cGibGobSample : public ModuleBase
{
  public:
    virtual void update();
    virtual void start(uint32_t options); // options: the track (0..7)
    virtual void stop();
    virtual void initDisplayControls();
    virtual void destroyDisplayControls() {}

    void setDefaultScreenFunct();
    void rebuild(); // the pages for the play mode
    void refresh();

    void goToPage(int page);
    void moveCursor(int dx, int dy);
    void changeValue(int value);
    void setDefault();
    void colourButton(int k);
    void middle();
    void tool(int button);
    void say(const char* text);
    void back();
    void chordCanopy();

    int track = 0;
    int page = 0;
    hControl control = -1;
};

extern cGibGobSample gibgobSample;

#endif
