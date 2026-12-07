#include "gibgob/gibgobHome.h"
#include "gibgob/pianoRoll.h"
#include "gibgob/gibgobPages.h"
#include "gibgob/drumSeq.h"
#include "gibgob/gibgobPerform.h"
#include "gibgob/gibgobMasterFx.h"
#include "gibgob/gibgobSynth.h"
#include "gibgob/gibgobLibrary.h"
#include "gibgob/gibgobSong.h"
#include "gibgob/SongRecorder.h"
#include "gibgob/gibgobUi.h"
#include "gibgob/gibgobSample.h"
#include "gibgob/gibgobPerc.h"
#include "gibgob/MelodicTrack.h"
#include <string.h>

#include "core/interface.h"
#include "ThemeManager.h"
#include "configEditor/configEditor.h"
#include "configEditor/configMenuActions.h"
#include "core/interfaceMenuPopup.h"
#include "core/interfacePopups.h"
#include "core/songTimer.h"
#include "core/titleBar.h"

#include "fileBrowser/GlobalFileBrowser.h"
#include "imageViewer/imageViewer.h"
#include "instrumentEditor/instrumentEditor.h"
#include "masterParams/masterParams.h"
#include "patternEditor/patternEditor.h"
#include "performanceMode/performanceMode.h"
#include "projectEditor/projectEditor.h"
#include "sampleEditor/sampleEditor.h"
#include "sampleImporter/sampleImporter.h"
#include "samplePlayback/samplePlayback.h"
#include "sampleRecorder/sampleRecorder.h"
#include "songEditor/songEditor.h"

#include "fileManager.h"
#include "mtConfig.h"
#include "mtPadBoard.h"
#include "mtStructs.h"
#include "mtTest.h"

#include "Platform.h"
#include "VoiceStreamManager.h"
#include "config.h"
#include "log.h"
#include "mtHardware.h"
#include "mtSleep.h"

InputProcessor ip(mtInterfacePotsDef::interfacePotsCount,
                  mtInterfaceButtonsDef::interfaceButtonsCount,
                  mtInterfacePadsDef::interfacePadsCount);
Interface mtInterface;

strMtConfig mtConfig;
OCRAM_BSS_SECTION strMtProject mtProject;
InterfaceGlobals interfaceGlobals;
strGrid mtGrid;

extern void unmuteAudioOutByKey();
extern void muteAudioOutByKey();
extern uint8_t isAudioOutMuted();

//=======================================================================
//							SETAP INTERFEJSU
//=======================================================================
//=======================================================================

const uint8_t Interface::modulesCount = 23;
const hModule Interface::modules[modulesCount] = {
    &projectEditor,    // 0
    &sampleImporter,   // 1
    &patternEditor,    // 2
    &samplePlayback,   // 3
    &songEditor,       // 4
    &instrumentEditor, // 5
    &sampleEditor,     // 6
    &configEditor,     // 7
    &sampleRecorder,   // 8
    &gibgobPerform,    // 9  GibGob OS Perform page (replaces the stock one)
    &imageViewer,       // 10
    &globalFileBrowser, // 11
    &masterParams,      // 12
    &gibgobHome,        // 13  GibGob OS main sequencer (every track as a row)
    &pianoRoll,         // 14  GibGob OS piano roll
    &gibgobPages,       // 15  GibGob OS track / chord palette pages
    &drumSeq,           // 16  GibGob OS drum track sequencer
    &gibgobMasterFx,    // 17  GibGob OS master screen (replaces the stock master pages)
    &gibgobSynth,       // 18  GibGob OS synth editor (synths with the GibGob layout)
    &gibgobLibrary,     // 19  GibGob OS sample library (track assign)
    &gibgobSong,        // 20  GibGob OS song mode (the song as clips)
    &gibgobPerc,        // 21  GibGob OS BONOBONGO editor (a BONOBONGO track's drum synth)
    &gibgobSample,      // 22  GibGob OS sample overview (a sample track's sound)
};

const uint8_t Interface::modulesButtonsCount = 11;
const uint32_t Interface::modulesButtons[modulesButtonsCount][3] = {
    { interfaceButtonPerformance, 9, 0 },
    { interfaceButtonMaster, 17, 0 }, // GibGob OS: the master screen (all the master in 8 pages)
    { interfaceButtonParams, 5, mtInstEditModeParams },
    { interfaceButtonFile, 0, 0 },
    { interfaceButtonPattern, 13, 0 }, // GibGob OS: Pattern opens the main grid
    { interfaceButtonSamplePlay, 3, 0 },
    { interfaceButtonSampleEdit, 6, 0 },
    { interfaceButtonSampleRec, 8, 0 },
    { interfaceButtonSampleLoad, 19, (uint32_t)15 << 4 }, // GibGob OS: the Sample pool (cGibGobLibrary::kPoolOptions)
    { interfaceButtonSong, 20, 0 }, // GibGob OS: song mode
    { interfaceButtonConfig, 7, 0 },
};

//=======================================================================
//=======================================================================
//=======================================================================
//=======================================================================

Platform* Interface::getPlatform()
{
    return platform;
}

void Interface::begin(Platform* platform, Synth* synth)
{
    Interface::platform = platform;
    Interface::fileSystem = platform->getFileSystem();
    Interface::ip = &::ip;
    patternEditor.initExternalRamState();
    Interface::synth = synth;
    operatingMode = mtOperatingModeStartup;

    buttons.init(platform->getButtons());
    titleBar.init(synth, platform->getBattery());

    ModuleBase::setPlatform(platform);
    ModuleBase::setEventFunct(interfaceEnvents);
    ModuleBase::setInputProcessor(ip);
    ModuleBase::setButtons(&buttons);
    ModuleBase::setTitleBar(&titleBar);
    ModuleBase::setSynth(synth);

    mtTest.setCodecAudio(platform->getCodecAudio());
    mtTest.setRadio(platform->getRadio());
    mtTest.setButtons(platform->getButtons());
    mtTest.setEncoder(platform->getEncoder());
    mtTest.setTimer(platform->getTimer());
    mtTest.setBattery(platform->getBattery());
    mtTest.setFileSystem(platform->getFileSystem());

    ip->unblockAllInputs();
}

//=======================================================================
//=======================================================================
//=======================================================================
static elapsedMillis s_chordClock; // the live chord player's clock

void Interface::update()
{
    processOperatingMode();

    if (operatingMode == mtOperatingModeRun)
    {
        gibgobSynthPoll(); // which synths sing syllables (LILITRON)
        gibgob::chordPoll((uint32_t)s_chordClock); // live chords: strum, arp, humanize
        pollCardReaderPrompt();
        // song record: watch the take, write the card; when it ends, the song page asks what to do
        gibgob::songrec::poll();
        if (gibgob::songrec::state() == gibgob::songrec::State::Ask && onScreenModule != nullptr &&
            onScreenModule != &gibgobSong && specialScreenMode == specialScreenModeDisabled)
        {
            deactivateModule(onScreenModule);
            activateModule(&gibgobSong, gibgob::homeOptions(0));
        }
    }

    if (onScreenModule != nullptr && onScreenModule->moduleRefresh)
        onScreenModule->update();

    mtPopups.update();

    mtTest.testLoop();

    commonThingsUpdate();
}

//=======================================================================
//=======================================================================
//=======================================================================

void Interface::processOperatingMode()
{
    switch (operatingMode)
    {
        case mtOperatingModeStartup:
        {
            doStartTasks(); // odczyt configu, wersji, init controlek popupow, ekran startowy/braku
                            // karty
            operatingMode = mtOperatingModeOpenProject;
            break;
        }
        case mtOperatingModeOpenProject:
        {
            if (fileSystem->isSdCardInserted())
            {
                hideDisplayNoSdCard();
                openStartupProject();
                operatingMode = mtOperatingModeShowStartScreen;
            }
            break;
        }
        case mtOperatingModeShowStartScreen:
        {
            processStartScreen();
            break;
        }
        case mtOperatingModePowerOffSequence:
        {
            processPowerOffSequence();
            break;
        }
        case mtOperatingModeSleep:
        {

            break;
        }
        case mtOperatingModeRun:
        {
            if (isAudioOutMuted())
            {
                unmuteAudioOutByKey();
            }
            updateConfig(false);
            break;
        }
        default: break; // mtOperatingModeRun
    }
}

void Interface::doStartTasks()
{
    readConfig();

    sequencer.initAfterReadConfig();
    initConfigValuesAfterReadConfig();

    if (mtConfig.firmware.beta > 0 && mtConfig.firmware.beta < 255)
    {
        sprintf(interfaceGlobals.currentFirmwareVersion,
                firmwareVersionLabelFormatBeta,
                PRODUCT_VER_1,
                PRODUCT_VER_2,
                PRODUCT_VER_3,
                PRODUCT_BETA);
    }
    else
    {
        sprintf(interfaceGlobals.currentFirmwareVersion,
                firmwareVersionLabelFormat,
                PRODUCT_VER_1,
                PRODUCT_VER_2,
                PRODUCT_VER_3);
    }
    interfaceGlobals.currentFirmwareBuild = platform->getSystemInfo()->buildId;

    ThemeManager::init(platform);
    refreshThemeAndFontMenuOptions();

    songTimer.initControls();
    mtPopups.initPopupsDisplayControls();
    mtMenuPopup.initPopupsDisplayControls();
    titleBar.initControls();
    ModuleBase::keyboardManager.initControls();
    ModuleBase::keyboardManager.init(platform->getLeds(), platform->getTimer());

    ThemeManager::applyTheme(mtConfig.general.theme);
    ThemeManager::applyFont(mtConfig.general.font);
    initStartScreen();

    if (!fileSystem->isSdCardInserted())
    {
        hideStartScreen();
        showDisplayNoSdCard();
    }

    display.processDisplayUpdateImmediate();

    engine.setHeadphonesVolume(mtConfig.audioCodecConfig.volume);
    engine.setLineInOutType(mtConfig.general.lineInOutType);
    engine.setPreviewVolume(mtConfig.general.previewVolume);
}

void Interface::processStartScreen()
{
    if (fileSystem->isSdCardInserted())
    {
        refreshStartScreen();

        if (detectProjectLoadState())
        {
            // koniec ekranu startowego
            destroyStartScreen();
            hideDisplayNoSdCard();
            operatingMode = mtOperatingModeRun;
            display.setModulesControlDestroyPoint();
#ifdef TRACKER_MINI
            initSpecialMiniTrackerButtons();
#endif
            activateModule(&gibgobHome, 0); // GibGob OS: boot to the main grid
            unmuteAudioOutByKey();

#ifdef TRACKER_MINI
            platform->getBattery()->enableMonitoring();
#endif
        }
    }
    else
    {
        hideStartScreen();
        showDisplayNoSdCard();
        operatingMode = mtOperatingModeOpenProject;
    }
}

void Interface::processPowerOffSequence()
{
    if (lowPower.getLowPowerState() == shutdownStateStart)
    {
        refreshDisplayShutdown();

        if (shutdownSaveFlag == 0 && lowPower.getShutdownProgress() > 10 &&
            lowPower.getShutdownProgress() < 70)
        {
            if (newFileManager.saveProjectToWorkspace())
            {
                shutdownSaveFlag = 1;
            }
        }
        if (lowPower.getShutdownProgress() < 15 && !isAudioOutMuted())
        {
            muteAudioOutByKey();
        }

        if (lowPower.getTimeLeft() == 0 && newFileManager.getStatus() == fmIdle)
        {
            operatingMode = mtOperatingModeSleep;
            lowPower.goLowPower();
        }
    }
}

void Interface::handleCardSlotAction(bool state)
{
    if (operatingMode != mtOperatingModeRun)
    {
        return;
    }

    if (state)
    {
        activateInterface();
    }
    else
    {
        if (specialScreenMode == usbStorageScreenMode)
        {
            ip->unblockAllInputs();
            handleFileTransferMode(0);
        }
        else if (specialScreenMode == cardReaderPromptScreenMode)
        {
            ip->unblockAllInputs();
        }

        activateNoSdScreen();
    }
}

void Interface::handlePowerButtonAction(uint8_t state) // 1 = przycisk wcisniety
{
    if (state) // press
    {
        if (operatingMode != mtOperatingModeRun && fileSystem->isSdCardInserted())
        {
            return;
        }

        operatingMode = mtOperatingModePowerOffSequence;
        lowPower.startPowerOffSequence();

        if (!fileSystem->isSdCardInserted()) // jeseli wyjeta karta sd
        {
            hideDisplayNoSdCard();

            activateShutdownMode();
        }
        else // normalnie
        {
            activateShutdownMode();
        }
    }
    else // relase
    {
        if (operatingMode != mtOperatingModePowerOffSequence)
            return;

        shutdownSaveFlag = 0;
        lowPower.stopPowerOffSequence();
        operatingMode = mtOperatingModeRun;

        // specjalne zachowanie w zaleznosci od stanu sd
        if (fileSystem->isSdCardInserted())
        {
            activateInterface();
        }
        else
        {
            hideDisplayShutdown();
            showDisplayNoSdCard();
        }
    }
}

void Interface::handleFileTransferMode(uint8_t state)
{
    if (operatingMode != mtOperatingModeRun)
    {
        return;
    }

    if (state)
    {
        // The host is about to own the card: playback must not keep streaming
        // samples from it, and live recording must not leave changes behind
        // for autosave to write to it. The armed state covers the pre-roll.
        if (sequencer.getSeqState() != Sequencer::SEQ_STATE_STOP || sequencer.isRec())
        {
            sequencer.stop();
        }
        sequencer.stopManualNotes();

        // Also the check that no other file operation is using the card.
        if (!newFileManager.flushWorkspaceSave())
        {
            return;
        }

        activateFileTransferModeScreen();

        // Closing the module above may have queued more to save. After this
        // the device must not use the card until the mode ends: not for
        // saving, and not for streaming the notes that are still sounding or
        // that MIDI input starts.
        updateConfig(true);
        newFileManager.flushWorkspaceSave();
        newFileManager.setWorkspaceSaveSuspended(true);
        voiceStreamManager.setSuspended(true);
        LOG("USB storage mode on");
    }
    else
    {
        LOG("USB storage mode off");

        // The host may have changed the card, so what the filesystem driver
        // and sample streaming remember about it can be wrong. When the mode
        // ends because the card was ejected, there is nothing to mount.
        if (fileSystem->remount())
        {
            voiceStreamManager.rebindAllInstrumentStreamFiles();
        }
        voiceStreamManager.setSuspended(false);
        newFileManager.setWorkspaceSaveSuspended(false);
        activateInterface();
    }

    Usb* usb = mtInterface.getPlatform()->getUsb();
    usb->setClassState(Usb::ClassType::kStorage, state == 1 ? true : false);
    usb->reset();
}

// The host has to keep the device configured for a moment before the
// question is asked, and unplugged for a moment before it is asked again:
// entering and leaving card reader mode re-enumerates the device, which
// briefly looks like an unplug.
static constexpr uint32_t kCardReaderAttachMs = 1000;
static constexpr uint32_t kCardReaderDetachMs = 2000;
static elapsedMillis s_cardReaderClock;
static bool s_cardReaderAsked = false;
static bool s_cardReaderAttached = false;

void Interface::pollCardReaderPrompt()
{
    Usb* usb = getPlatform()->getUsb();
    bool attached = usb != nullptr && usb->isAttached();

    if (attached != s_cardReaderAttached)
    {
        s_cardReaderAttached = attached;
        s_cardReaderClock = 0;
    }

    // In or around card reader mode the link flaps on purpose.
    if (specialScreenMode == usbStorageScreenMode)
    {
        s_cardReaderAsked = true;
        s_cardReaderClock = 0;
        return;
    }

    if (!attached)
    {
        if (s_cardReaderAsked && s_cardReaderClock > kCardReaderDetachMs)
        {
            s_cardReaderAsked = false;
        }
        if (specialScreenMode == cardReaderPromptScreenMode)
        {
            answerCardReaderPrompt(false); // unplugged while asking
        }
        return;
    }

    if (s_cardReaderAsked || s_cardReaderClock < kCardReaderAttachMs)
    {
        return;
    }
    if (specialScreenMode != specialScreenModeDisabled || !fileSystem->isSdCardInserted())
    {
        return;
    }

    s_cardReaderAsked = true;
    showDisplayCardReaderPrompt();
}

void Interface::answerCardReaderPrompt(bool yes)
{
    if (specialScreenMode != cardReaderPromptScreenMode)
    {
        return;
    }

    ip->unblockAllInputs();
    hideDisplayFileTransfer();
    specialScreenMode = specialScreenModeDisabled;

    if (yes)
    {
        handleFileTransferMode(1);
        if (specialScreenMode == usbStorageScreenMode)
        {
            return;
        }
    }

    activateInterface();
}

bool Interface::setFileTransferMode(bool enable)
{
    bool active = specialScreenMode == usbStorageScreenMode;

    if (enable != active)
    {
        if (!enable)
        {
            ip->unblockAllInputs();
        }

        handleFileTransferMode(enable ? 1 : 0);
    }

    return specialScreenMode == usbStorageScreenMode;
}

void Interface::refreshInterfaceControlsColors()
{
    songTimer.refreshColors();
    mtPopups.refreshColors();
    mtMenuPopup.refreshColors();
    titleBar.refreshColors();
    ModuleBase::keyboardManager.refreshColors();
}

//=======================================================================
//=======================================================================
//=======================================================================
void Interface::activateModule(hModule module, uint32_t options)
{
    ip->clearAllButtons();
    ip->clearAllPots();
    ip->clearGlobalPads();

    onScreenModule = module;
    if (module != &patternEditor)
    {
        songTimer.show();
    }
    module->initDisplayControls();

    module->start(options);
    lastOptions = options;
}

void Interface::deactivateModule(hModule module)
{
    if (mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        ip->processButtonsInput(interfaceButtonShift, buttonRelease);
    }

    ip->clearAllButtons();
    ip->clearAllPots();
    ip->clearGlobalPads();

    module->stop();
    if (ModuleBase::keyboardManager.getState())
    {
        ModuleBase::keyboardManager.deactivateKeyboard();
    }
    mtPopups.hideStepPopups();
    songTimer.hide();
    titleBar.hide();
    display.resetControlQueue();
    display.destroyModulesControls();

    if (module == onScreenModule)
    {
        onScreenModule = nullptr;
    }

    previousModule = module;
    previousModuleOptions = lastOptions;
}

hModule Interface::getPreviousModule() const
{
    return previousModule;
}

uint32_t Interface::getPreviousModuleOptions() const
{
    return previousModuleOptions;
}

void Interface::setPreviousModule(hModule module, uint32_t options)
{
    previousModule = module;
    previousModuleOptions = options;
}

void Interface::switchModuleByButton(hModule module, uint8_t button, uint32_t options)
{
    int8_t index = getButtonIndex(button);
    if (index < 0)
        return;
    if (modules[modulesButtons[index][1]] == module)
        return;

    uint32_t localOptions = options > 0 ? options : modulesButtons[index][2];

    deactivateModule(module);
    activateModule(modules[modulesButtons[index][1]], localOptions);
}

void Interface::switchModuleToPrevious(hModule module, uint8_t options)
{
    if (previousModule == module)
        return;

    hModule prevModule = previousModule;
    uint32_t prevModuleOptions = previousModuleOptions;

    uint32_t localOptions = options > 0 ? options : prevModuleOptions;

    deactivateModule(module);
    activateModule(prevModule, localOptions);
}

int8_t Interface::getButtonIndex(uint8_t button)
{
    for (uint8_t i = 0; i < modulesButtonsCount; i++)
    {
        if (button == modulesButtons[i][0])
        {
            return i;
        }
    }
    return -1;
}

void Interface::toggleActiveModule(uint8_t state)
{
    if (state)
    {
        if (toggledState && onScreenModule == nullptr)
        {
            toggledState = 0;

            if (previousModule != nullptr)
            {
                hModule prevModule = previousModule;
                uint32_t prevModuleOptions = previousModuleOptions;

                activateModule(prevModule, prevModuleOptions);

                // Hiding the module recorded it as its own predecessor. Put back the one
                // it had, or it can no longer switch back to the previous module.
                previousModule = moduleBeforeToggle;
                previousModuleOptions = moduleBeforeToggleOptions;
                return;
            }
        }
    }
    else
    {
        if (onScreenModule != nullptr)
        {
            moduleBeforeToggle = previousModule;
            moduleBeforeToggleOptions = previousModuleOptions;

            mtInterface.deactivateModule(onScreenModule);
            toggledState = 1;
        }
    }
}

bool Interface::isSongScreenActive()
{
    return isOnScreenModule(&songEditor);
}

bool Interface::isPatternScreenActive()
{
    return isOnScreenModule(&patternEditor);
}

bool Interface::isPerformanceModeScreenActive()
{
    return isOnScreenModule(&performanceMode);
}

bool Interface::isMasterScreenActive()
{
    return isOnScreenModule(&masterParams) || isOnScreenModule(&gibgobMasterFx);
}

bool Interface::isInstrumentParamsScreenActive()
{
    return isOnScreenModule(&instrumentEditor);
}

bool Interface::isSamplePlayerScreenActive()
{
    return isOnScreenModule(&samplePlayback);
}

bool Interface::isOnScreenModule(ModuleBase* module)
{
    return onScreenModule == module;
}

//=======================================================================
//=======================================================================
//=======================================================================

void interfaceEnvents(uint8_t event, void* param1, void* param2, void* param3)
{
    switch (event)
    {
        case eventSwitchModule:
        {
            // param1 = uchwyt do modułu, param2 = index przycisku
            mtInterface.switchModuleByButton(
              (hModule)param1, *((uint8_t*)param2), param3 == nullptr ? 0 : *((uint32_t*)param3));
            break;
        }
        case eventSwitchToPreviousModule:
        {
            // param1 = handle to source module, param2 = start options
            mtInterface.switchModuleToPrevious((hModule)param1,
                                               param2 == nullptr ? 0 : *((uint8_t*)param2));
            break;
        }
        case eventActivateGameModule:
        {
            break;
        }
        case eventActivateImageViewer:
        {
            mtInterface.deactivateModule((hModule)param1);
            mtInterface.activateModule(&imageViewer, param2 == nullptr ? 0 : *((uint8_t*)param2));
            break;
        }
        case eventToggleActiveModule:
        {
            mtInterface.toggleActiveModule(*((uint8_t*)param3));
            break;
        }
        case eventActivateTestingProcedure:
        {
            mtInterface.deactivateModule((hModule)param1);
            mtTest.runTestingProcedure(mtInterface.ip);
            break;
        }
        case eventSetFileTransferMode:
        {
            mtInterface.handleFileTransferMode(*((uint8_t*)param1));
            break;
        }
        default: break;
    }
}
