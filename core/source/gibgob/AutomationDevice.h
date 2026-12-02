#ifndef GIBGOB_AUTOMATIONDEVICE_H_
#define GIBGOB_AUTOMATIONDEVICE_H_

// GibGob OS automation on the Mini: the project file and the synth link (see Automation.h)

namespace gibgob
{
namespace automation
{
void init();            // links playback to the synth parts
void loadWorkspace();   // after a project was opened into the workspace
void saveWorkspace();   // when the workspace project is saved
void newProject();      // a new project: no lanes
void copyProjectFile(const char* fromFolder, const char* toFolder); // project <-> workspace
int trackSynthPart(int track); // the synth part the track's sound plays on, -1: not a synth
} // namespace automation
} // namespace gibgob

#endif
