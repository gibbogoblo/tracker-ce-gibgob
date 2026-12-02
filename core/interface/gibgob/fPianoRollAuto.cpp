// GibGob OS - piano roll automation view (hold Menu in the piano roll)
//
// One lane per synth parameter, one lane on screen at a time. The top buttons pick the lane
// (1..7), button 8 adds one. Left/Right move the cursor along the steps, Middle puts down a
// keyframe (or takes it away), +/- set the keyframe's value, or bend the slope when the cursor
// is between two keyframes. Delete takes the keyframe away, Shift + Delete the whole lane.
// The lanes themselves: gibgob/Automation.h.

#include "gibgob/pianoRoll.h"

#include "TrackerImpl.h"
#include "core/interfacePopups.h"
#include "gibgob/Automation.h"
#include "gibgob/AutomationDevice.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/gibgobUi.h"
#include "interruptsControl.h"
#include "mtStructs.h"

#include "cr_section_macros.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace gibgob;

namespace
{

constexpr uint32_t kAutoAccent = 0xFF4FA3; // the lane colour (as the line on screen)

__NOINIT(EXTERNAL_RAM) AutoView s_auto;
char s_barText[8][16];

Synth& synthRef()
{
    return TrackerImpl::getInstance()->getSynth();
}

int patternNow()
{
    return mtProject.values.actualPattern;
}

struct Lock
{
    Lock() { DISABLE_AUDIO_INTERRUPTS(); }
    ~Lock() { ENABLE_AUDIO_INTERRUPTS(); }
};

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void copyName(char* out, int len, const std::string& s)
{
    snprintf(out, len, "%s", s.c_str());
}

// "Main" for the GibGob page, else the section's own short name
std::string sectionLabel(const polysynth::Patch::Metadata::EditorLayout::EditorSection& sec)
{
    const std::string& n = sec.shortName.empty() ? sec.name : sec.shortName;
    if (strcasecmp(n.c_str(), "GibGob") == 0)
        return "Main";
    return n;
}

bool canAutomate(const polysynth::Patch::Metadata& m, int id)
{
    return id >= 0 && id < (int)m.params.size() && !m.params[id].invalidatesOtherMetadata &&
           id != m.voiceSleepParamId && !m.params[id].displayName.empty();
}

// the value as the synth editor shows it
void formatParam(polysynth::Patch& patch, int id, float mapped, char* out, int len)
{
    const auto& m = patch.getMetadata();
    if (id < 0 || id >= (int)m.params.size())
    {
        snprintf(out, len, "-");
        return;
    }
    const float v = patch.editMappedToValue(id, mapped);
    const auto& p = m.params[id];
    if (p.valueFormatter)
        snprintf(out, len, "%s", p.valueFormatter(patch, v).c_str());
    else if (p.isEnum)
        snprintf(out, len, "%d", (int)lroundf(v));
    else
        snprintf(out, len, "%.2f", (double)v);
}

// the parameter's name on its page ("Filter Cutoff")
void paramLabel(const polysynth::Patch::Metadata& m, int id, char* out, int len, bool withSection)
{
    if (id < 0 || id >= (int)m.params.size())
    {
        snprintf(out, len, "?");
        return;
    }
    const std::string& name = m.params[id].displayName;
    if (withSection)
    {
        using Type = polysynth::Patch::Metadata::EditorLayout::EditorElement::Type;
        const polysynth::Patch::Metadata::EditorLayout* layouts[2] = { &m.layout33, &m.layoutFlat };
        for (auto* lay : layouts)
        {
            for (const auto& sec : lay->sections)
            {
                bool found = false;
                for (const auto& e : sec.elements)
                    found = found || (e.type == Type::kParam && e.id == id);
                for (const auto& sub : sec.subsections)
                    for (const auto& e : sub.elements)
                        found = found || (e.type == Type::kParam && e.id == id);
                if (found)
                {
                    snprintf(out, len, "%s: %s", sectionLabel(sec).c_str(), name.c_str());
                    return;
                }
            }
        }
    }
    copyName(out, len, name);
}

} // namespace

bool cPianoRoll::autoPicking()
{
    return autoMode && s_auto.picking;
}

void cPianoRoll::toggleAuto()
{
    if (!autoMode)
    {
        memset(&s_auto, 0, sizeof(s_auto));
        autoMode = true;
        // the notes' modes end: the d-pad moves the automation cursor
        clearSelection();
        mode = Mode::Idle;
        releaseAllButtons();
        if (menu != Menu::None)
            closeMenu(false);
        mtPopups.show(0, "Automation", 1);
    }
    else
    {
        autoMode = false;
        view.autoView = nullptr;
        mtPopups.show(0, "Piano roll", 1);
    }
    refreshView();
}

void cPianoRoll::autoRefresh()
{
    AutoView& a = s_auto;
    const int pat = patternNow();
    const int part = automation::trackSynthPart(track);
    a.synth = part >= 0;
    a.cursorStep = view.cursorTick / kTicksPerStep;
    a.laneCount = automation::laneCount(pat, track);
    a.laneSel = clampi(a.laneSel, 0, a.laneCount > 0 ? a.laneCount - 1 : 0);
    const int idx = automation::laneAt(pat, track, a.laneSel);
    const automation::Lane* l = automation::lane(idx);
    a.hasLane = a.synth && l != nullptr;
    a.onKey = -1;
    a.segment = -1;
    a.base = -1;
    a.paramName[0] = 0;
    a.valueText[0] = 0;
    if (a.hasLane)
    {
        a.lane = *l;
        a.onKey = automation::findKey(idx, a.cursorStep);
        a.segment = a.onKey < 0 ? automation::segmentAt(idx, a.cursorStep) : -1;
        polysynth::Patch& patch = synthRef().getPatch(part);
        const auto& m = patch.getMetadata();
        if (l->paramId < m.params.size())
        {
            const float own = patch.getParamValueEditMapped(l->paramId).value_or(0.0f);
            a.base = clampi((int)lroundf(own * 255.0f), 0, 255);
            paramLabel(m, l->paramId, a.paramName, sizeof(a.paramName), true);
            const float at = a.onKey >= 0 ? l->keys[a.onKey].value / 255.0f
                                          : automation::evaluate(*l, (float)a.cursorStep, own);
            formatParam(patch, l->paramId, at, a.valueText, sizeof(a.valueText));
        }
        else
            snprintf(a.paramName, sizeof(a.paramName), "(not on this synth)");
    }

    // ---- the strip at the top ----
    if (!a.synth)
        snprintf(view.title, sizeof(view.title), "Automation");
    else if (!a.hasLane)
        snprintf(view.title, sizeof(view.title), "Automation  Step %d", a.cursorStep + 1);
    else
        snprintf(view.title, sizeof(view.title), "%s  Step %d", a.paramName, a.cursorStep + 1);
    snprintf(view.mode, sizeof(view.mode), "AUTO");
    view.modeColor = kAutoAccent;
    snprintf(view.params[0].label, sizeof(view.params[0].label), "Lane");
    if (a.laneCount > 0)
        snprintf(view.params[0].value, sizeof(view.params[0].value), "%d/%d", a.laneSel + 1, a.laneCount);
    else
        snprintf(view.params[0].value, sizeof(view.params[0].value), "-");
    snprintf(view.params[1].label, sizeof(view.params[1].label), "Value");
    snprintf(view.params[1].value, sizeof(view.params[1].value), "%s", a.hasLane ? a.valueText : "-");
    if (a.segment >= 0)
    {
        snprintf(view.params[2].label, sizeof(view.params[2].label), "Curve");
        snprintf(view.params[2].value, sizeof(view.params[2].value), "%+d", a.lane.keys[a.segment].curve);
    }
    else
    {
        snprintf(view.params[2].label, sizeof(view.params[2].label), "Key");
        if (a.onKey >= 0)
            snprintf(view.params[2].value, sizeof(view.params[2].value), "%d%%", a.lane.keys[a.onKey].value * 100 / 255);
        else
            snprintf(view.params[2].value, sizeof(view.params[2].value), "-");
    }
    snprintf(view.params[3].label, sizeof(view.params[3].label), "Keys");
    snprintf(view.params[3].value, sizeof(view.params[3].value), "%d", a.hasLane ? a.lane.count : 0);
    for (int i = 0; i < 4; i++)
        view.params[i].color = kAutoAccent;
    view.params[0].color = color::kNoteBtn;
    view.params[1].color = color::kInstrBtn;
    view.params[2].color = color::kFx1Btn;
    view.params[3].color = color::kFx2Btn;
    view.selectedParam = a.segment >= 0 ? 2 : (a.onKey >= 0 ? 1 : -1);

    // ---- the top buttons: the lanes, then Add ----
    polysynth::Patch* patch = a.synth ? &synthRef().getPatch(part) : nullptr;
    for (int i = 0; i < 8; i++)
    {
        s_barText[i][0] = 0;
        view.bar.fill[i] = color::kPanel;
        view.bar.highlighted[i] = false;
        if (i < 7 && i < a.laneCount && patch != nullptr)
        {
            const automation::Lane* li = automation::lane(automation::laneAt(pat, track, i));
            if (li != nullptr)
                paramLabel(patch->getMetadata(), li->paramId, s_barText[i], sizeof(s_barText[i]), false);
            view.bar.fill[i] = scaleColor(kAutoAccent, 60, 100);
            view.bar.highlighted[i] = i == a.laneSel;
        }
        else if (i == 7 && a.synth)
        {
            snprintf(s_barText[i], sizeof(s_barText[i]), "%s", a.picking ? "Back" : "+ Add");
            view.bar.fill[i] = color::kBox;
        }
        view.bar.text[i] = s_barText[i];
    }
    view.autoView = &s_auto;
    view.menu.active = false;
    view.picker.active = false;
}

void cPianoRoll::autoMove(int dSteps)
{
    view.cursorTick += dSteps * kTicksPerStep;
    refreshView();
}

void cPianoRoll::autoLane(int dir)
{
    if (s_auto.laneCount <= 0)
        return;
    s_auto.laneSel = (s_auto.laneSel + dir + s_auto.laneCount) % s_auto.laneCount;
    refreshView();
}

void cPianoRoll::autoMiddle()
{
    AutoView& a = s_auto;
    if (!a.hasLane)
    {
        if (a.synth)
            openAutoPicker(false);
        return;
    }
    const int idx = automation::laneAt(patternNow(), track, a.laneSel);
    {
        Lock lock;
        if (a.onKey >= 0)
            automation::removeKey(idx, a.cursorStep);
        else
        {
            // the new keyframe starts where the line is (or the sound's own value)
            const float base = a.base >= 0 ? a.base / 255.0f : 0.5f;
            const float v = automation::evaluate(a.lane, (float)a.cursorStep, base);
            if (!automation::setKey(idx, a.cursorStep, (int)lroundf(v * 255.0f)))
                mtPopups.show(0, "A lane holds 32 keyframes", 1);
        }
    }
    refreshView();
}

void cPianoRoll::autoChange(int dir, bool big)
{
    AutoView& a = s_auto;
    if (!a.hasLane)
        return;
    const int idx = automation::laneAt(patternNow(), track, a.laneSel);
    if (a.onKey >= 0)
    {
        // a keyframe: its value (Shift: fine steps)
        const int stepSize = big ? 32 : (shiftActive() ? 1 : 4);
        Lock lock;
        automation::setKey(idx, a.cursorStep, clampi(a.lane.keys[a.onKey].value + dir * stepSize, 0, 255));
    }
    else if (a.segment >= 0)
    {
        // between two keyframes: + bulges the slope up, - sags it
        const int stepSize = big ? 25 : 10;
        Lock lock;
        automation::setCurve(idx, a.segment, a.lane.keys[a.segment].curve + dir * stepSize);
    }
    else
        return;
    refreshView();
}

void cPianoRoll::autoDelete()
{
    AutoView& a = s_auto;
    if (!a.hasLane)
        return;
    const int idx = automation::laneAt(patternNow(), track, a.laneSel);
    if (shiftActive())
    {
        {
            Lock lock;
            automation::removeLane(idx);
        }
        mtPopups.show(0, "Lane removed", 1);
        a.laneSel = a.laneSel > 0 ? a.laneSel - 1 : 0;
    }
    else if (a.onKey >= 0)
    {
        Lock lock;
        automation::removeKey(idx, a.cursorStep);
    }
    else
        return;
    refreshView();
}

void cPianoRoll::autoTop(int button)
{
    AutoView& a = s_auto;
    if (!a.synth)
        return;
    if (a.picking)
    {
        if (button == 7)
        {
            a.picking = false;
            refreshView();
        }
        return;
    }
    if (button == 7)
    {
        if (a.laneCount >= automation::kMaxLanesPerTrack)
        {
            mtPopups.show(0, "7 lanes is the most a track has", 1);
            return;
        }
        openAutoPicker(false);
        return;
    }
    if (button >= a.laneCount)
        return;
    if (button == a.laneSel)
    {
        openAutoPicker(true); // the lane shown: pick another parameter for it
        return;
    }
    a.laneSel = button;
    refreshView();
}

void cPianoRoll::openAutoPicker(bool replace)
{
    AutoView& a = s_auto;
    const int part = automation::trackSynthPart(track);
    if (part < 0)
        return;
    const auto& m = synthRef().getPatch(part).getMetadata();
    const int pat = patternNow();
    a.pickCount = 0;
    a.pickReplace = replace;
    // the editor's pages in order, then any parameter not on a page
    using Type = polysynth::Patch::Metadata::EditorLayout::EditorElement::Type;
    auto add = [&](int id)
    {
        if (!canAutomate(m, id) || a.pickCount >= kAutoMaxPick)
            return;
        for (int i = 0; i < a.pickCount; i++)
            if (a.pickParam[i] == id)
                return;
        a.pickParam[a.pickCount] = (uint16_t)id;
        a.pickUsed[a.pickCount] = automation::findLane(pat, track, id) >= 0 ? 1 : 0;
        paramLabel(m, id, a.pickName[a.pickCount], sizeof(a.pickName[0]), true);
        a.pickCount++;
    };
    const polysynth::Patch::Metadata::EditorLayout* layouts[2] = { &m.layout33, &m.layoutFlat };
    for (auto* lay : layouts)
        for (const auto& sec : lay->sections)
        {
            for (const auto& e : sec.elements)
                if (e.type == Type::kParam)
                    add(e.id);
            for (const auto& sub : sec.subsections)
                for (const auto& e : sub.elements)
                    if (e.type == Type::kParam)
                        add(e.id);
        }
    for (int id = 0; id < (int)m.params.size(); id++)
        add(id);
    if (a.pickCount == 0)
    {
        mtPopups.show(0, "This synth has nothing to automate", 1);
        return;
    }
    // start on the lane's own parameter when changing it
    a.pickCursor = 0;
    if (replace && a.hasLane)
        for (int i = 0; i < a.pickCount; i++)
            if (a.pickParam[i] == a.lane.paramId)
                a.pickCursor = i;
    a.pickFirst = clampi(a.pickCursor - kAutoPickRows / 2, 0, a.pickCount > kAutoPickRows ? a.pickCount - kAutoPickRows : 0);
    a.picking = true;
    refreshView();
}

void cPianoRoll::autoPickMove(int d)
{
    AutoView& a = s_auto;
    if (a.pickCount <= 0)
        return;
    a.pickCursor = clampi(a.pickCursor + d, 0, a.pickCount - 1);
    if (a.pickCursor < a.pickFirst)
        a.pickFirst = a.pickCursor;
    if (a.pickCursor >= a.pickFirst + kAutoPickRows)
        a.pickFirst = a.pickCursor - kAutoPickRows + 1;
    refreshView();
}

void cPianoRoll::autoPick()
{
    AutoView& a = s_auto;
    if (!a.picking || a.pickCursor < 0 || a.pickCursor >= a.pickCount)
        return;
    const int id = a.pickParam[a.pickCursor];
    const int pat = patternNow();
    const int have = automation::findLane(pat, track, id);
    if (have >= 0)
    {
        // already a lane: show that one
        for (int i = 0; i < automation::laneCount(pat, track); i++)
            if (automation::laneAt(pat, track, i) == have)
                a.laneSel = i;
        a.picking = false;
        refreshView();
        return;
    }
    if (a.pickReplace && a.hasLane)
    {
        Lock lock;
        automation::setLaneParam(automation::laneAt(pat, track, a.laneSel), id);
    }
    else
    {
        int idx;
        {
            Lock lock;
            idx = automation::addLane(pat, track, id);
        }
        if (idx < 0)
        {
            mtPopups.show(0, "No room for another lane", 1);
            a.picking = false;
            refreshView();
            return;
        }
        for (int i = 0; i < automation::laneCount(pat, track); i++)
            if (automation::laneAt(pat, track, i) == idx)
                a.laneSel = i;
    }
    a.picking = false;
    refreshView();
}
