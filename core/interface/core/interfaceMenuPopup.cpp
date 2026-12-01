#include "interfaceMenuPopup.h"
#include "core/interface.h"
#include "gibgob/GameMenuControl.h"
#include "gibgob/gibgobLibrary.h"

InterfaceMenuPopup mtMenuPopup;

// GibGob OS: the sample overview (button 2) holds what Sample Playback, Sample Editor and the
// sample instrument parameters were, so they are no menu entries of their own. The Mini's side
// buttons pick entries by their place in this list (Config: function keys; by default 1-4 = places
// 0-3, Shift + 1-4 = places 4-7), so the places keep their old meaning: 0 the sequencer, 1 the
// track's sound, 3 Master, 4 Song, 5 Sample Pool (the Sample Loader before), 6 File, 7 Config (2, Sample Playback before,
// is now CHIMP OUT)
const uint8_t kMenuModulesCount = 9;
const char* const kModuleNamesList[kMenuModulesCount] = { "Sequencer",
                                                          "Track Sound",
                                                          "CHIMP OUT",
                                                          "Master",
                                                          "Song",
                                                          "Sample Pool",
                                                          "File",
                                                          "Config",
                                                          "Sample Recorder" };

#ifdef TRACKER_MINI

// GibGob OS: what the monkey says about each (same order as kModuleNamesList)
static const char* const kModuleDescriptions[kMenuModulesCount] = {
    "this is where you make your beats and melodies.",
    "the sound of the track you are on (button 2).",
    "go bananas: hold buttons for live effects.",
    "the whole mix: out, colour, glue, EQ, space, mixer.",
    "chain your patterns into a song, clip by clip.",
    "the library: load samples into slot after slot.",
    "open, save and start projects.",
    "the Mini's own settings.",
    "record from the mic, line in or USB.",
};
static gibgob::GameMenuView s_gameMenu;
static bool s_modeStepped = false; // Left/Right changed the highlighted item's mode

// GibGob OS: the master screen's 8 pages (Left / Right on the Master item picks one)
uint32_t masterOptions[8] = { (1 << 8), (2 << 8), (3 << 8), (4 << 8), (5 << 8), (6 << 8), (7 << 8), (8 << 8) };
InterfaceMenuPopup::ModuleModes masterModes = { 8, masterOptions, { 8, 0 } };
uint32_t performOptions[2] = { 1, 2 };
InterfaceMenuPopup::ModuleModes performModes = { 2, performOptions, { 2, 0 } };

const InterfaceMenuPopup::ModuleRef InterfaceMenuPopup::modules[kMenuModulesCount] = {
    { mtInterface.modules[13], interfaceButtonPattern, 0, nullptr },     // GibGob OS main sequencer
    { mtInterface.modules[5], interfaceButtonParams, 0, nullptr },       // (opens the track's own sound page)
    { mtInterface.modules[9], interfaceButtonPerformance, 0, nullptr },  // GibGob OS Perform page
    { mtInterface.modules[17], interfaceButtonMaster, 0, &masterModes }, // GibGob OS master screen
    { mtInterface.modules[20], interfaceButtonSong, 0, nullptr },        // GibGob OS song mode
    { mtInterface.modules[19], interfaceButtonSampleLoad, cGibGobLibrary::kPoolOptions, nullptr }, // GibGob OS Sample pool
    { mtInterface.modules[0], interfaceButtonFile, 0, nullptr },
    { mtInterface.modules[7], interfaceButtonConfig, 0, nullptr },
    { mtInterface.modules[8], interfaceButtonSampleRec, 0, nullptr },
};

static void functLeftPopup();
static void functRightPopup();
static void functUpPopup();
static void functDownPopup();
static void functMiddlePopup();

static void functEncoderPopup(int16_t value);

void InterfaceMenuPopup::initPopupsDisplayControls()
{
    boxMenuData.columnsCount = kMenuColumnsCount;
    boxMenuData.rowsCount = kMenuRowsCount;
    boxMenuData.textList = (char**)modulesMenuTexts;
    boxMenuData.modes = modulesMenuModes;

    // GibGob OS: the video game style menu over the whole screen
    strControlProperties prop;
    prop.x = 0;
    prop.y = 0;
    prop.w = 800;
    prop.h = 480;
    prop.style = 0;
    prop.data = &s_gameMenu;
    prop.text = nullptr;
    prop.colors = display.getTheme().miniBoxMenuColors;
    boxMenu = display.createControl<gibgob::GameMenuControl>(&prop);
}

void InterfaceMenuPopup::refreshColors()
{
    display.setControlColors(boxMenu, display.getTheme().miniBoxMenuColors);
}

// GibGob OS: Menu pressed. Closed: open it (the release right after keeps it
// open). Open: go to the highlighted item.
void InterfaceMenuPopup::showModulePopup(ModuleBase* sourceModule,
                                         void (*switchModuleCallback)(uint8_t))
{
    if (isVisible)
    {
        ignoreNextRelease = false;
        closePopup(sourceModule);
        return;
    }
    ignoreNextRelease = true;
    openPopup(sourceModule, switchModuleCallback);
}

// Menu let go: nothing (the menu stays until Menu is pressed again)
void InterfaceMenuPopup::hideModulePopup(ModuleBase* modulePtr)
{
    (void)modulePtr;
    ignoreNextRelease = false;
}

void InterfaceMenuPopup::openPopup(ModuleBase* sourceModule,
                                   void (*switchModuleCallback)(uint8_t))
{
    constexpr int boxesCount = kMenuRowsCount * kMenuColumnsCount;

    InterfaceMenuPopup::switchModuleCallback = switchModuleCallback;

    for (int box = 0; box < boxesCount; box++)
    {
        if (box >= kMenuModulesCount)
        {
            menuFunctions[box] = 0;
            modulesMenuTexts[box] = nullptr;
            modulesMenuModes[box] = nullptr;
            continue;
        }

#ifdef TRACKER_MINI
        // GibGob OS: the menu is always in this order
        if (box < kMenuModulesCount)
        {
            menuFunctions[box] = (uint8_t)box;
        }
        else
#endif
        if (box < 8)
        {
            menuFunctions[box] = mtConfig.interface.functionKeysBinding[box];
            if (menuFunctions[box] >= kMenuModulesCount)
            {
                menuFunctions[box] = 0;
            }
        }
        else
        {
            bool assigned;
            for (uint8_t moduleIdx = 0; moduleIdx < kMenuModulesCount; moduleIdx++)
            {
                assigned = false;
                for (uint8_t assignedIdx = 0; assignedIdx < box; assignedIdx++)
                {
                    if (menuFunctions[assignedIdx] == moduleIdx)
                    {
                        assigned = true;
                    }
                }

                if (!assigned)
                {
                    menuFunctions[box] = moduleIdx;
                    break;
                }
            }
        }

        modulesMenuTexts[box] = kModuleNamesList[menuFunctions[box]];
        if (modules[menuFunctions[box]].modes != nullptr)
        {
            modules[menuFunctions[box]].modes->modes.current =
              modules[menuFunctions[box]].module->getCurrentModeIdx();
            modulesMenuModes[box] = &modules[menuFunctions[box]].modes->modes;
        }
        else
        {
            modulesMenuModes[box] = nullptr;
        }
    }

    selectedBox = 0;

    for (int moduleIdx = 0; moduleIdx < kMenuModulesCount; moduleIdx++)
    {
        if (modules[moduleIdx].module == sourceModule)
        {
            for (uint8_t box = 0; box < boxesCount; box++)
            {
                if (menuFunctions[box] == moduleIdx)
                {
                    selectedModuleOnShow = moduleIdx;
                    selectedBox = box;
                    break;
                }
            }
        }
    }

    this->sourceModule = sourceModule;
    isVisible = true;
    updateGameMenu();

    setModulePopupFunct();

    sourceModule->hideControlsUnderMiniMenu();

    gibgob::ensureMenuArt(); // the beach and the monkey into the display chip (once)
    display.setControlValue(boxMenu, selectedBox);
    display.setControlShow(boxMenu);
    display.exclusiveControl = boxMenu; // the full-screen menu alone (see display.h)
    display.refreshControl(boxMenu);

    display.synchronizeRefresh();
}

void InterfaceMenuPopup::closePopup(ModuleBase* modulePtr)
{
    display.exclusiveControl = -1;
    display.setControlHide(boxMenu);

    mtInterface.ip->clearButton(interfaceButtonLeft);
    mtInterface.ip->clearButton(interfaceButtonRight);
    mtInterface.ip->clearButton(interfaceButtonUp);
    mtInterface.ip->clearButton(interfaceButtonDown);
    mtInterface.ip->clearButton(interfaceButtonMiniMiddle);

    mtInterface.ip->clearAllPots();

    display.refreshControl(boxMenu);

    display.synchronizeRefresh();

    isVisible = false;

    uint8_t moduleToSwitch = modules[menuFunctions[selectedBox]].button;
    uint32_t startOptions = modules[menuFunctions[selectedBox]].defaultOption;
    if (s_modeStepped && modules[menuFunctions[selectedBox]].modes != nullptr) // Left/Right picked a mode
    {
        const ModuleModes* m = modules[menuFunctions[selectedBox]].modes;
        startOptions = m->options[m->modes.current < m->count ? m->modes.current : 0];
    }
    s_modeStepped = false;

    if (modules[selectedModuleOnShow].button != modules[menuFunctions[selectedBox]].button)
    {
        if (switchModuleCallback != nullptr)
        {
            switchModuleCallback(moduleToSwitch);
            switchModuleCallback = nullptr;
        }
        else
        {
            modulePtr->eventFunct(eventSwitchModule, modulePtr, &moduleToSwitch, &startOptions);
        }
    }
    else
    {
        if (switchModuleCallback != nullptr)
        {
            switchModuleCallback(moduleToSwitch);
            switchModuleCallback = nullptr;
        }
        else
        {
            modulePtr->start(startOptions);
        }
    }
}

void InterfaceMenuPopup::setModulePopupFunct()
{
    mtInterface.ip->clearButtonsRange(interfaceButton0, interfaceButton32);

    mtInterface.ip->setPotObj(interfacePot0, functEncoderPopup);

    mtInterface.ip->setButtonObj(interfaceButtonLeft, buttonPress, functLeftPopup);
    mtInterface.ip->setButtonObj(interfaceButtonRight, buttonPress, functRightPopup);
    mtInterface.ip->setButtonObj(interfaceButtonUp, buttonPress, functUpPopup);
    mtInterface.ip->setButtonObj(interfaceButtonDown, buttonPress, functDownPopup);

    mtInterface.ip->setButtonObj(interfaceButtonMiniMiddle, buttonPress, functMiddlePopup);
}

void InterfaceMenuPopup::handleFailedSwitching()
{
    // source module handles functions assignment
    display.exclusiveControl = -1;
    display.setControlHide(boxMenu);
    display.refreshControl(boxMenu);
    display.synchronizeRefresh();

    isVisible = false;
}

void InterfaceMenuPopup::changeModulePopupValue(int16_t value, uint8_t dir)
{
    if (dir > 0)
    {
        switch (dir)
        {
            case 1:
                selectedBox = selectedBox < kMenuColumnsCount
                                ? ((kMenuRowsCount - 1) * kMenuColumnsCount) + selectedBox
                                : selectedBox - kMenuColumnsCount;
                break;
            case 2:
                selectedBox = selectedBox % kMenuColumnsCount >= kMenuColumnsCount - 1
                                ? selectedBox - (kMenuColumnsCount - 1)
                                : selectedBox + 1;
                break;
            case 3:
                selectedBox = selectedBox >= (kMenuRowsCount - 1) * kMenuColumnsCount
                                ? selectedBox - ((kMenuRowsCount - 1) * kMenuColumnsCount)
                                : selectedBox + kMenuColumnsCount;
                break;
            case 4:
                selectedBox = selectedBox % kMenuColumnsCount == 0
                                ? selectedBox + (kMenuColumnsCount - 1)
                                : selectedBox - 1;
                break;
            default: selectedBox = 0; break;
        }
        if (selectedBox >= kMenuModulesCount)
        {
            selectedBox = kMenuModulesCount - 1;
        }
    }
    else
    {
        // +/-: one item up / down, going round
        const int step = value > 0 ? 1 : (value < 0 ? -1 : 0);
        selectedBox = (uint8_t)(((int)selectedBox + step + kMenuModulesCount) % kMenuModulesCount);
    }
    updateGameMenu();
    display.setControlValue(boxMenu, selectedBox);
    display.refreshControl(boxMenu);
}

// the game menu's view: every item in box order, the selected one, its modes
void InterfaceMenuPopup::updateGameMenu()
{
    s_gameMenu.count = kMenuModulesCount;
    for (int box = 0; box < kMenuModulesCount && box < gibgob::GameMenuView::kMaxItems; box++)
    {
        s_gameMenu.items[box] = kModuleNamesList[menuFunctions[box]];
        s_gameMenu.descriptions[box] = kModuleDescriptions[menuFunctions[box]];
    }
    s_gameMenu.selected = selectedBox < kMenuModulesCount ? selectedBox : 0;
    const strBoxMenuData::Modes* m = modulesMenuModes[s_gameMenu.selected];
    s_gameMenu.modeCount = m != nullptr ? m->count : 0;
    s_gameMenu.modeCurrent = m != nullptr ? m->current : 0;
}

void InterfaceMenuPopup::setModulePopupValue(int16_t value)
{
    selectedBox = value;
    updateGameMenu();

    display.setControlValue(boxMenu, value);
    display.refreshControl(boxMenu);
}

void InterfaceMenuPopup::selectHighlighted()
{
    if (!isVisible) return;
    ignoreNextRelease = false;
    closePopup(sourceModule);
}

void InterfaceMenuPopup::stepMode(int dir)
{
    if (!isVisible || selectedBox >= kMenuModulesCount) return;
    ModuleModes* m = modules[menuFunctions[selectedBox]].modes;
    if (m == nullptr || m->modes.count == 0) return;
    m->modes.current = (uint8_t)((m->modes.current + m->modes.count + dir) % m->modes.count);
    s_modeStepped = true;
    updateGameMenu();
    display.refreshControl(boxMenu);
}

void InterfaceMenuPopup::changeModuleMode()
{
    ModuleBase* destModule = sourceModule;
    uint32_t options = 0;
    bool srcIsDst = modules[menuFunctions[selectedBox]].module == sourceModule;
    bool destHasModes = modules[menuFunctions[selectedBox]].modes != nullptr;

    if (srcIsDst)
    {
        if (destHasModes)
        {
            int optionsIdx = modules[menuFunctions[selectedBox]].modes->modes.current + 1;
            if (optionsIdx >= modules[menuFunctions[selectedBox]].modes->modes.count)
            {
                optionsIdx = 0;
            }
            options = modules[menuFunctions[selectedBox]].modes->options[optionsIdx];
        }
        else
        {
            if (switchModuleCallback != nullptr)
            {
                uint8_t moduleToSwitch = modules[menuFunctions[selectedBox]].button;
                switchModuleCallback(moduleToSwitch);
                switchModuleCallback = nullptr;
            }
            else
            {
                sourceModule->start(modules[menuFunctions[selectedBox]].defaultOption);
            }
        }

        if (switchModuleCallback != nullptr)
        {
            uint8_t moduleToSwitch = modules[menuFunctions[selectedBox]].button;
            switchModuleCallback(moduleToSwitch);
            switchModuleCallback = nullptr;
        }
        else
        {
            sourceModule->start(options);
        }
    }
    else
    {
        if (destHasModes)
        {
            int optionsIdx = modules[menuFunctions[selectedBox]].modes->modes.current;
            options = modules[menuFunctions[selectedBox]].modes->options[optionsIdx];
        }
        else
        {
            options = modules[menuFunctions[selectedBox]].defaultOption;
        }
        destModule = modules[menuFunctions[selectedBox]].module;
        uint8_t moduleToSwitchButton = modules[menuFunctions[selectedBox]].button;

        if (switchModuleCallback != nullptr)
        {
            switchModuleCallback(moduleToSwitchButton);
            switchModuleCallback = nullptr;
        }
        else
        {
            sourceModule->eventFunct(
              eventSwitchModule, sourceModule, &moduleToSwitchButton, &options);
        }
    }
    if (sourceModule->wasLastSwitchingSuccessfull())
    {
        isVisible = false; // the menu goes on over the new screen
        openPopup(destModule, nullptr);
    }
    else
    {
        handleFailedSwitching();
    }
}

//******************************************************************************************************
// GibGob OS: one column of items, Up / Down scroll it (going round)
// Left / Right: the highlighted item's mode (Master: its pages), if it has modes
static void functLeftPopup()
{
    mtMenuPopup.stepMode(-1);
}

static void functRightPopup()
{
    mtMenuPopup.stepMode(1);
}

static void functUpPopup()
{
    mtMenuPopup.changeModulePopupValue(-1);
}

static void functDownPopup()
{
    mtMenuPopup.changeModulePopupValue(1);
}

static void functEncoderPopup(int16_t value)
{
    mtMenuPopup.changeModulePopupValue(value);
}

// Middle: go to the highlighted item, like Menu
static void functMiddlePopup()
{
    mtMenuPopup.selectHighlighted();
}

#endif
