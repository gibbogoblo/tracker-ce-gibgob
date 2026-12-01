#ifndef GIBGOB_MASTERFX_PAGE_H_
#define GIBGOB_MASTERFX_PAGE_H_

#include "core/modulesBase.h"
#include "gibgob/MasterFx.h"

// GibGob OS master screen (MasterEditView.h): the whole master on the synth editor's screen.
// The top buttons are its 8 pages (Master, Colour, Glue, EQ, Space, Mixer, Levels, Scene),
// D-pad picks a value, +/- changes it, Delete puts it back, Middle does an action / steps a
// list, Shift + top: song FX / pattern FX / pattern to song FX / init FX / back.
// Opened by the Master menu item and the Master button (options bits 8..15: page + 1).
class cGibGobMasterFx : public ModuleBase
{
  public:
    virtual void update();
    virtual void start(uint32_t options);
    virtual void stop();
    virtual void initDisplayControls();
    virtual void destroyDisplayControls() {}
    virtual uint8_t getCurrentModeIdx() { return (uint8_t)page; }

    void setDefaultScreenFunct();
    void refresh();
    void goToPage(int p);
    void moveCursor(int dx, int dy);
    void colourButton(int k);
    void changeValue(int value);
    void setDefault();
    void middle();
    void tool(int button);
    void back();
    void say(const char* text);

    int page = 0;
    bool editPattern = false; // the colour / glue / duck shown: false = the song's
    hControl control = -1;
};

extern cGibGobMasterFx gibgobMasterFx;

#endif
