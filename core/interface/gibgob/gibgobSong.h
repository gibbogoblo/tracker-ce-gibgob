#ifndef GIBGOB_SONG_SCREEN_H_
#define GIBGOB_SONG_SCREEN_H_

#include "core/modulesBase.h"
#include "gibgob/Song.h"
#include "gibgob/VisionControl.h"

// GibGob OS song mode (button 1 on the main sequencer): the song's clips around your picture (the
// Gibbon vision layout), 8 a page. A clip is a pattern played a number of times; the clips play left
// to right, top to bottom, page after page. Middle on a clip: its pattern and repeats.
// Shortcuts: gibgobHelp.h (kHelpSong), Shift + Menu.
class cGibGobSong : public ModuleBase
{
  public:
    static constexpr uint32_t kOptLaunch = 0x200; // start(): the clip launch view

    virtual void update();
    virtual void start(uint32_t options); // options: homeOptions(track) (the track to go back to)
    virtual void stop();
    virtual void initDisplayControls();
    virtual void destroyDisplayControls() {}

    void setDefaultScreenFunct();
    void refresh();

    // actions
    void moveCursor(int dCol, int dRow);
    void selectClip(int clip);
    void changePage(int delta);
    void openPick();
    void pickChange(int dPattern, int dRepeats);
    void pickConfirm();
    void pickCancel();
    void deleteClip();
    void copyClip();
    // Middle on a clip: a small menu (edit, clone to the next slot, offspring)
    bool menuOpen = false;
    int menuItem = 0;
    void openMenu();
    void menuMove(int delta);
    void menuConfirm();
    void menuCancel();
    void cloneClip(int offspringAmount); // 0: an exact clone
    void play();
    void goBack();
    void topButton(int button, bool pressed);
    void releaseAll();

    // clip launch (Shift + button 1 on the main sequencer): 8 clips under the top buttons
    bool launchMode = false;
    gibgob::song::Launch launch{};
    void refreshLaunch();
    void updateLaunch();
    void launchClip(int clip);
    void launchChangePattern(int delta);
    void launchToggleMode();
    void launchClear();
    int lastLaunchSig = -1;

    int cursor = 0; // the selected clip (0 .. kMaxClips - 1)
    int backTrack = 0;
    bool picking = false;
    gibgob::song::Clip pickClip{ 1, 1 };

    gibgob::song::Clip* clips = nullptr; // (in the external memory: the fast memory is full)
    int clipCount = 0;

    // picture loading: slot 0 = frame 1, 1 = frame 2, 2 = done
    int loadSlot = 2;
    bool loadBusy = false;
    int loadedW[2] = { 0, 0 }, loadedH[2] = { 0, 0 };
    void pictureDone(bool ok);

    int lastPlayX = -2;
    int lastFrame = -1;
    int lastSongPos = -1;
    bool lastShift = false;
    uint8_t lastPerfActive = 0;
    bool perfHeld[8] = { false };

    gibgob::VisionView* view = nullptr; // in the external memory
    hControl control = -1;
    char (*barText)[16] = nullptr; // [8] (external memory)
};

extern cGibGobSong gibgobSong;

#endif
