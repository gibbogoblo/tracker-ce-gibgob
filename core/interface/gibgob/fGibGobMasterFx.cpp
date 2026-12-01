// GibGob OS master screen (gibgobMasterFx.h, MasterEditView.h; shortcuts: gibgobHelp.h, Shift + Menu).
// Every stock master value is changed exactly as the stock master screens did it (the same
// ranges, steps and engine calls); the colour / glue / duck are the song's or a pattern's own.

#include "gibgob/gibgobMasterFx.h"

#include "Synth.h"
#include "ampLogarythmicValues.h"
#include "core/interface.h"
#include "core/interfaceMenuPopup.h"
#include "core/songTimer.h"
#include "display.h"
#include "elapsedMillis.h"
#include "fileManager.h"
#include "gibgob/Master.h"
#include "gibgob/MasterEditView.h"
#include "gibgob/MelodicTrack.h"
#include "gibgob/SynthEditControl.h"
#include "gibgob/SynthLayout.h"
#include "gibgob/gibgobHelp.h"
#include "gibgob/gibgobHome.h"
#include "gibgob/gibgobUi.h"
#include "mtAudioEngine.h"
#include "mtConfig.h"
#include "mtMasterEnhancer.h"
#include "mtSequencer.h"
#include "mtStructs.h"

#include <math.h>
#include <new>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#if __has_include("cr_section_macros.h")
#include "cr_section_macros.h"
#endif

cGibGobMasterFx gibgobMasterFx;
static cGibGobMasterFx* MF = &gibgobMasterFx;

using namespace gibgob;
using namespace gibgob::masterui;
using namespace gibgob::synthui;
namespace ms = gibgob::master;

static void functPlay(uint8_t state);
static void functUp(uint8_t state);
static void functDown(uint8_t state);
static void functLeft(uint8_t state);
static void functRight(uint8_t state);
static void functShift(uint8_t state);
static void functMiddle(uint8_t state);
static void functDelete(uint8_t state);
static void functTopRow(uint8_t button, uint8_t state);
static void functColour(uint8_t button, uint8_t state);
static void functEncoder(int16_t value);
static void functPattern(uint8_t state);
static void functSwitchModule(uint8_t button);
static void functMenu(uint8_t state);

namespace
{
struct State
{
    SynthModel model;
    SynthView view;
    Info info;
    char tabs[8][10];
    uint8_t modelTypes[2];
    int cursor[8];
    int view8[8];
    int quickBack[8];
};
__NOINIT(EXTERNAL_RAM) alignas(8) uint8_t s_memory[sizeof(State)];
State* s = nullptr;
char s_message[64];
char s_scope[32];
__BSS(SRAM_OC) elapsedMillis s_messageAge;
__BSS(SRAM_OC) elapsedMillis s_meterAge;
float s_lastGr = -1.0f;

const char* const kSaturation[5] = { "Hard clip", "Soft clip", "Saturate", "Overdrive", "Drive+" };
const char* const kDelayRates[19] = { "8",   "6",    "4",   "3",    "2",    "3/2",  "1",    "3/4",  "1/2", "3/8",
                                      "1/3", "1/4",  "3/16", "1/6", "1/8",  "1/12", "1/16", "1/24", "1/32" };
const char* const kDuckRelease[4] = { "1/16", "1/8", "1/4", "1/2" };

int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void setText(SynthCellText& t, const char* label, int fill, bool bipolar, const char* fmt, ...)
  __attribute__((format(printf, 5, 6)));
void setText(SynthCellText& t, const char* label, int fill, bool bipolar, const char* fmt, ...)
{
    memset(&t, 0, sizeof(t));
    snprintf(t.label, sizeof(t.label), "%s", label);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t.value, sizeof(t.value), fmt, ap);
    va_end(ap);
    t.fill = (int8_t)(fill < 0 ? -1 : clampi(fill, 0, 100));
    t.bipolar = bipolar;
}

// ---- the colour / glue / duck: the song's, or this pattern's own ----
ms::Settings edited()
{
    return MF->editPattern ? ms::patternSettings(current()) : ms::songSettings();
}
void store(const ms::Settings& st)
{
    if (MF->editPattern)
    {
        ms::setPatternSettings(current(), st); // from now on the pattern has its own
        newFileManager.setActualPatternStructChanged();
    }
    else
    {
        ms::setSongSettings(st);
        newFileManager.setProjectStructChanged();
    }
}

void projectChanged()
{
    newFileManager.setProjectStructChanged();
}

// ---- the limiter's key list (the stock names: tracks, line in, synths) ----
void keyName(int k, char* out, int len)
{
    if (k <= 0)
        snprintf(out, (size_t)len, "Off");
    else if (k <= 8)
        trackDisplayName(k - 1, out, len);
    else if (k == 9)
        snprintf(out, (size_t)len, "Line in L");
    else if (k == 10)
        snprintf(out, (size_t)len, "Line in R");
    else
        snprintf(out, (size_t)len, "Synth %d", k - 10);
}

float volumeDb()
{
    const uint8_t v = mtConfig.audioCodecConfig.volume;
    if (v == MASTER_VOLUME_DEFAULT)
        return 0.0f;
    return MIN_ANALOG_VOLUME_IN_DB + (MAX_ANALOG_VOLUME_IN_DB - MIN_ANALOG_VOLUME_IN_DB) * (float)v / 100.0f;
}

// ---- every value's text ----
void fillInfo()
{
    Info& in = s->info;
    const strMtValues& v = mtProject.values;
    const ms::Settings st = edited();

    setText(in.item[mVolume], "Volume", mtConfig.audioCodecConfig.volume, false, "%.1f dB", volumeDb());
    setText(in.item[mSaturation], "Saturation", -1, false, "%s",
            kSaturation[clampi(v.saturationType, 0, 4)]);
    {
        const int pct = clampi((int)v.limiterThreshold * 100 / LIMITER_THRESHOLD_MAX, 0, AMP_LOG_VALUES - 1);
        const float db = 20.0f * log10f((float)(limiterThresholdValues[pct] > 0 ? limiterThresholdValues[pct] : 1) /
                                        (float)LIMITER_THRESHOLD_MAX);
        setText(in.item[mLimThreshold], "Threshold", pct, false, "%.1f dB", db);
    }
    setText(in.item[mLimAttack], "Attack", (int)v.limiterAttack * 100 / LIMITER_ATTACK_MAX, false, "%d ms",
            (int)v.limiterAttack);
    setText(in.item[mLimRelease], "Release", (int)(v.limiterRelease * 100.0f / LIMITER_RELEASE_MAX), false, "%d ms",
            (int)v.limiterRelease);
    {
        char k[16];
        keyName(v.limiterSidechain, k, sizeof(k));
        setText(in.item[mLimKey], "Key", -1, false, "%.12s", k);
    }
    setText(in.item[mBass], "Bass boost", v.bassBoost, false, "%d", v.bassBoost);
    setText(in.item[mStereo], "Stereo width", v.stereoBoost * 100 / STEREO_BOOST_MAX, false, "%d",
            v.stereoBoost);

    for (int k = 0; k < ms::kSlots; k++)
    {
        const ms::Slot& sl = st.slot[k];
        const ms::ColourInfo& ci = ms::colourInfo(sl.type);
        const int first = k == 0 ? mC1Type : mC2Type;
        setText(in.item[first], "Effect", -1, false, "%s", ci.name);
        for (int p = 0; p < ms::kSlotParams; p++)
        {
            if (p >= ci.paramCount)
            {
                setText(in.item[first + 1 + p], "-", -1, false, " ");
                continue;
            }
            const ms::ParamInfo& pi = ci.params[p];
            const int val = sl.p[p];
            const int fill = pi.count > 1 ? val * 100 / (pi.count - 1) : -1;
            if (pi.labels != nullptr)
                setText(in.item[first + 1 + p], pi.name, fill, false, "%s", pi.labels[clampi(val, 0, pi.count - 1)]);
            else
                setText(in.item[first + 1 + p], pi.name, fill, false, "%d", val);
        }
    }

    setText(in.item[mGlue], "Amount", st.glue * 10, false, st.glue ? "%d" : "Off", st.glue);
    setText(in.item[mGlueStyle], "Style", -1, false, "%s", ms::glueStyleInfo(st.glueStyle).name);
    setText(in.item[mDuckOn], "Duck", -1, false, "%s", st.duckOn ? "On" : "Off");
    {
        char t[16];
        trackDisplayName(st.duckTrack & 7, t, sizeof(t));
        setText(in.item[mDuckTrack], "Kick track", -1, false, "%.12s", t);
    }
    setText(in.item[mDuckDepth], "Depth", st.duckDepth * 10, false, "%d", st.duckDepth);
    setText(in.item[mDuckRelease], "Release", -1, false, "%s", kDuckRelease[st.duckRelease & 3]);
    setText(in.item[mDuckShape], "Shape", -1, false, "%s", st.duckShape ? "Hard" : "Smooth");
    setText(in.item[mDuckNoise], "Noise ducks", -1, false, "%s", st.duckNoise ? "Yes" : "No");

    static const char* const kBands[5] = { "115 Hz", "330 Hz", "990 Hz", "3 kHz", "9.9 kHz" };
    for (int b = 0; b < 5; b++)
    {
        const float db = clampf(v.eqBandAdjustment[b], -1.0f, 1.0f) * 12.0f;
        setText(in.item[mEq0 + b], kBands[b], (int)((v.eqBandAdjustment[b] + 1.0f) * 50.0f), true, "%+.1f dB",
                fabsf(db) < 0.05f ? 0.0f : db);
    }

    setText(in.item[mRevSize], "Size", (int)(v.reverb.size * 100), false, "%d", (int)(v.reverb.size * 100));
    setText(in.item[mRevDamp], "Damp", (int)(v.reverb.damp * 100), false, "%d", (int)(v.reverb.damp * 100));
    setText(in.item[mRevPredelay], "Predelay", (int)(v.reverb.predelay * 100), false, "%d",
            (int)(v.reverb.predelay * 100));
    {
        const int d = (int)(v.reverb.diffusion * 100.0f / REVERB_DIFFUSION_MAX);
        setText(in.item[mRevDiffusion], "Diffusion", d, false, "%d", d);
    }
    setText(in.item[mRevVolume], "Volume", v.reverbVolume, false, "%d", v.reverbVolume);
    const bool sync = (v.delayParams & 0x40) != 0;
    if (sync)
        setText(in.item[mDlyTime], "Time", -1, false, "%s", kDelayRates[clampi(v.delayParams & 0x3F, 0, 18)]);
    else
        setText(in.item[mDlyTime], "Time", (int)v.delayTime * 100 / DELAY_TIME_MAX, false, "%d ms", (int)v.delayTime);
    setText(in.item[mDlySync], "Sync", -1, false, "%s", sync ? "On" : "Off");
    setText(in.item[mDlyPingPong], "Ping-pong", -1, false, "%s", (v.delayParams & 0x80) ? "On" : "Off");
    setText(in.item[mDlyFeedback], "Feedback", v.delayFeedback * 100 / DELAY_FEEDBACK_MAX, false, "%d",
            v.delayFeedback);
    setText(in.item[mDlyFilter], "Filter",
            (int)(v.delayFilterFrequency - DELAY_FILTER_FREQ_MIN) * 100 / (DELAY_FILTER_FREQ_MAX - DELAY_FILTER_FREQ_MIN),
            false, "%d Hz", (int)v.delayFilterFrequency);
    setText(in.item[mDlyVolume], "Volume", v.delayVolume, false, "%d", v.delayVolume);
    setText(in.item[mInRevSend], "To reverb", v.lineInReverbSend, false, "%d", v.lineInReverbSend);
    setText(in.item[mInDlySend], "To delay", v.lineInDelaySend, false, "%d", v.lineInDelaySend);

    for (int t = 0; t < 8; t++)
    {
        char name[16];
        trackDisplayName(t, name, sizeof(name));
        char label[20];
        snprintf(label, sizeof(label), "%d %.13s", t + 1, name);
        setText(in.item[mTrack0 + t], label, v.trackVolume[t], false, "%d", v.trackVolume[t]);
    }
    setText(in.item[mDryMix], "Dry mix", v.dryMixVolume, false, "%d", v.dryMixVolume);
    setText(in.item[mLineIn], "Volume", v.lineInVolume, false, "%d", v.lineInVolume);
    for (int k = 0; k < kSynthGains; k++)
    {
        char label[12];
        snprintf(label, sizeof(label), "Synth %d", k + 1);
#ifdef FEATURE_SYNTH
        const float g = v.synthPart[k].gainDb;
        setText(in.item[mSynth0 + k], label,
                (int)((g - Synth::kGainSilence) * 100.0f / (Synth::kGainMax - Synth::kGainSilence)), false,
                g <= Synth::kGainSilence ? "Off" : "%+.1f dB", g);
#else
        setText(in.item[mSynth0 + k], label, -1, false, "-");
#endif
    }

    const bool own = ms::patternHasOwn(current());
    setText(in.item[mScope], "Edit", -1, false, "%s", MF->editPattern ? "This pattern" : "The song");
    setText(in.item[mCopyToPattern], "Song FX to pattern", -1, false, "Middle");
    setText(in.item[mBackToSong], "Pattern to song FX", -1, false, own ? "Middle" : "(has none)");
    setText(in.item[mInitFx], "Init FX", -1, false, "Middle");

    if (MF->editPattern)
        snprintf(s_scope, sizeof(s_scope), "PATTERN %d FX%s", mtProject.values.actualPattern, own ? "" : " (SONG'S)");
    else
        snprintf(s_scope, sizeof(s_scope), own ? "SONG FX (PATTERN HAS OWN)" : "SONG FX");
    in.scopeText = s_scope;
    in.reverbAmount = clampf(v.reverb.size, 0.05f, 1.0f);
    in.delayAmount = clampf((float)v.delayFeedback / DELAY_FEEDBACK_MAX, 0.05f, 0.95f);
    in.shift = shiftActive();
    in.message = s_message;
    in.tabNames = s->tabs;
}

// a model per pair of colour effects (their rows have their own names)
void rebuildIfNeeded()
{
    const ms::Settings st = edited();
    if (s->model.valid && s->modelTypes[0] == st.slot[0].type && s->modelTypes[1] == st.slot[1].type)
        return;
    const char* names[2][4];
    for (int k = 0; k < 2; k++)
    {
        const ms::ColourInfo& ci = ms::colourInfo(st.slot[k].type);
        for (int p = 0; p < 4; p++)
            names[k][p] = p < ci.paramCount ? ci.params[p].name : "";
        s->modelTypes[k] = st.slot[k].type;
    }
    buildModel(s->model, names);
}

// ---- changing values (as the stock master screens) ----
void changeItem(int id, int dir, bool big)
{
    strMtValues& v = mtProject.values;
    switch (id)
    {
        case mVolume:
            mtConfig.audioCodecConfig.volume =
              (uint8_t)clampi(mtConfig.audioCodecConfig.volume + dir * (big ? 5 : 1), MASTER_VOLUME_MIN, MASTER_VOLUME_MAX);
            engine.setHeadphonesVolume(mtConfig.audioCodecConfig.volume);
            saveConfig();
            return;
        case mSaturation:
            v.saturationType = (SaturationType)clampi((int)v.saturationType + dir, (int)SaturationType::kSaturationMin,
                                                      (int)SaturationType::kSaturationTypeEnd - 1);
            engine.setSaturationType((SaturationType)v.saturationType);
            break;
        case mLimThreshold:
            v.limiterThreshold = (uint16_t)clampi((int)v.limiterThreshold + dir * (big ? 5 : 1) * LIMITER_THRESHOLD_MAX / 100,
                                                  LIMITER_THRESHOLD_MIN, LIMITER_THRESHOLD_MAX);
            engine.setLimiterThreshold(v.limiterThreshold);
            break;
        case mLimAttack:
            v.limiterAttack = (uint16_t)clampi((int)v.limiterAttack + dir * (big ? 10 : 1), LIMITER_ATTACK_MIN, LIMITER_ATTACK_MAX);
            engine.setLimiterAttack(v.limiterAttack);
            break;
        case mLimRelease:
            v.limiterRelease = clampf(v.limiterRelease + (float)(dir * (big ? 10 : 1)), LIMITER_RELEASE_MIN, LIMITER_RELEASE_MAX);
            engine.setLimiterRelease(v.limiterRelease);
            break;
        case mLimKey:
            v.limiterSidechain = (uint8_t)clampi(v.limiterSidechain + dir, LIMITER_SIDECHAIN_MIN, LIMITER_SIDECHAIN_MAX);
            engine.setLimiterSidechain(v.limiterSidechain);
            break;
        case mBass:
            v.bassBoost = (uint8_t)clampi(v.bassBoost + dir * (big ? 10 : 1), BASS_BOOST_MIN, BASS_BOOST_MAX);
            masterEnhancer.changeBassBoost(v.bassBoost);
            break;
        case mStereo:
            v.stereoBoost = (uint8_t)clampi(v.stereoBoost + dir, STEREO_BOOST_MIN, STEREO_BOOST_MAX);
            masterEnhancer.changeStereoBoost(v.stereoBoost);
            break;
        case mEq0:
        case mEq0 + 1:
        case mEq0 + 2:
        case mEq0 + 3:
        case mEq4:
        {
            float& b = v.eqBandAdjustment[id - mEq0];
            b = clampf(b + (float)(dir * (big ? 5 : 1)) * 0.02f, -1.0f, 1.0f);
            if (fabsf(b) < 0.001f)
                b = 0.0f;
            masterEnhancer.fiveBandsEq.change(v.eqBandAdjustment);
            break;
        }
        case mRevSize:
            v.reverb.size = clampf(v.reverb.size + 0.01f * dir * (big ? 5 : 1), REVERB_SIZE_MIN, REVERB_SIZE_MAX);
            engine.setReverbSize(v.reverb.size);
            break;
        case mRevDamp:
            v.reverb.damp = clampf(v.reverb.damp + 0.01f * dir * (big ? 5 : 1), REVERB_DAMP_MIN, REVERB_DAMP_MAX);
            engine.setReverbDamp(v.reverb.damp);
            break;
        case mRevPredelay:
            v.reverb.predelay =
              clampf(v.reverb.predelay + 0.01f * dir * (big ? 5 : 1), REVERB_PREDELAY_MIN, REVERB_PREDELAY_MAX);
            engine.setReverbPredelay(v.reverb.predelay);
            break;
        case mRevDiffusion:
            v.reverb.diffusion =
              clampf(v.reverb.diffusion + 0.0085f * dir * (big ? 5 : 1), REVERB_DIFFUSION_MIN, REVERB_DIFFUSION_MAX);
            engine.setReverbDiffusion(v.reverb.diffusion);
            break;
        case mRevVolume:
            v.reverbVolume = (uint8_t)clampi(v.reverbVolume + dir * (big ? 10 : 1), REVERB_VOLUME_MIN, REVERB_VOLUME_MAX);
            engine.refreshReverbVolume();
            break;
        case mDlyTime:
            if (v.delayParams & 0x40)
            {
                const int rate = clampi((v.delayParams & 0x3F) + dir, 0, 18);
                v.delayParams = (uint8_t)((v.delayParams & 0xC0) | rate);
                engine.setDelayParams(v.delayParams);
            }
            else
            {
                const int mult = v.delayTime < 100 ? 1 : (v.delayTime < 500 ? 10 : 30);
                v.delayTime = (uint16_t)clampi((int)v.delayTime + dir * mult * (big ? 5 : 1), DELAY_TIME_MIN, DELAY_TIME_MAX);
                engine.setDelayTime(v.delayTime);
            }
            break;
        case mDlySync:
            v.delayParams = (uint8_t)(dir > 0 ? (v.delayParams | 0x40) : (v.delayParams & ~0x40));
            engine.setDelayParams(v.delayParams);
            engine.setDelayTime(v.delayTime);
            break;
        case mDlyPingPong:
            v.delayParams = (uint8_t)(dir > 0 ? (v.delayParams | 0x80) : (v.delayParams & ~0x80));
            engine.setDelayParams(v.delayParams);
            break;
        case mDlyFeedback:
            v.delayFeedback = (uint8_t)clampi(v.delayFeedback + dir * (big ? 5 : 1), DELAY_FEEDBACK_MIN, DELAY_FEEDBACK_MAX);
            engine.setDelayFeedback(v.delayFeedback);
            break;
        case mDlyFilter:
            v.delayFilterFrequency = (uint16_t)clampi((int)v.delayFilterFrequency + dir * (big ? 1000 : 100),
                                                      DELAY_FILTER_FREQ_MIN, DELAY_FILTER_FREQ_MAX);
            engine.setDelayFilterFrequency(v.delayFilterFrequency);
            break;
        case mDlyVolume:
            v.delayVolume = (uint8_t)clampi(v.delayVolume + dir * (big ? 10 : 1), DELAY_VOLUME_MIN, DELAY_VOLUME_MAX);
            engine.refreshDelayVolume();
            break;
        case mInRevSend:
            v.lineInReverbSend = (uint8_t)clampi(v.lineInReverbSend + dir * (big ? 10 : 1), 0, LINE_IN_SEND_MAX);
            engine.refreshLineInStreamReverbSend();
            break;
        case mInDlySend:
            v.lineInDelaySend = (uint8_t)clampi(v.lineInDelaySend + dir * (big ? 10 : 1), 0, LINE_IN_SEND_MAX);
            engine.refreshLineInStreamDelaySend();
            break;
        case mDryMix:
            v.dryMixVolume = (uint8_t)clampi(v.dryMixVolume + dir * (big ? 10 : 1), DRY_MIX_VOLUME_MIN, DRY_MIX_VOLUME_MAX);
            engine.refreshTrackVolume();
            break;
        case mLineIn:
            v.lineInVolume = (uint8_t)clampi(v.lineInVolume + dir * (big ? 10 : 1), LINE_IN_VOLUME_MIN, LINE_IN_VOLUME_MAX);
            engine.refreshLineInStreamVolume();
            engine.refreshLineInStreamDelaySend();
            engine.refreshLineInStreamReverbSend();
            break;
        case mScope:
            MF->editPattern = dir > 0;
            return;
        default:
            if (id >= mTrack0 && id <= mTrack7)
            {
                uint8_t& tv = v.trackVolume[id - mTrack0];
                tv = (uint8_t)clampi(tv + dir * (big ? 10 : 1), TRACK_VOLUME_MIN, TRACK_VOLUME_MAX);
                engine.refreshTrackVolume();
                break;
            }
#ifdef FEATURE_SYNTH
            if (id >= mSynth0 && id <= mSynth2)
            {
                const int k = id - mSynth0;
                v.synthPart[k].gainDb =
                  clampf(v.synthPart[k].gainDb + 0.5f * dir * (big ? 4 : 1), Synth::kGainSilence, Synth::kGainMax);
                engine.setSynthParam(audioEngine::SynthParam::kVolume, k, v.synthPart[k].gainDb,
                                     audioEngine::SynthValuesSource::kInstrument);
                break;
            }
#endif
            {
                // the colour / glue / duck
                ms::Settings st = edited();
                bool done = true;
                switch (id)
                {
                    case mGlue: st.glue = (uint8_t)clampi(st.glue + dir, 0, 10); break;
                    case mGlueStyle: st.glueStyle = (uint8_t)clampi(st.glueStyle + dir, 0, ms::kGlueStyleCount - 1); break;
                    case mDuckOn: st.duckOn = dir > 0; break;
                    case mDuckTrack: st.duckTrack = (uint8_t)clampi(st.duckTrack + dir, 0, 7); break;
                    case mDuckDepth: st.duckDepth = (uint8_t)clampi(st.duckDepth + dir, 0, 10); break;
                    case mDuckRelease: st.duckRelease = (uint8_t)clampi(st.duckRelease + dir, 0, 3); break;
                    case mDuckShape: st.duckShape = dir > 0 ? 1 : 0; break;
                    case mDuckNoise: st.duckNoise = dir > 0; break;
                    case mC1Type:
                    case mC2Type:
                    {
                        const int k = id == mC1Type ? 0 : 1;
                        const int t = clampi(st.slot[k].type + dir, 0, ms::kColourCount - 1);
                        if (t != st.slot[k].type)
                            st.slot[k] = ms::defaultSlot(t);
                        break;
                    }
                    default:
                        if ((id > mC1Type && id <= mC1P3) || (id > mC2Type && id <= mC2P3))
                        {
                            const int k = id <= mC1P3 ? 0 : 1;
                            const int p = id - (k == 0 ? mC1P0 : mC2P0);
                            const ms::ColourInfo& ci = ms::colourInfo(st.slot[k].type);
                            if (p < ci.paramCount)
                                st.slot[k].p[p] = (uint8_t)clampi(st.slot[k].p[p] + dir * (big ? 2 : 1), 0,
                                                                  ci.params[p].count - 1);
                        }
                        else
                            done = false;
                        break;
                }
                if (done)
                    store(st);
                return;
            }
    }
    projectChanged();
}

void defaultItem(int id)
{
    strMtValues& v = mtProject.values;
    switch (id)
    {
        case mVolume:
        {
            // (as the stock screen: at most 10 up at a time, the speakers' sake)
            const int diff = MASTER_VOLUME_DEFAULT - mtConfig.audioCodecConfig.volume;
            mtConfig.audioCodecConfig.volume = diff >= 10 ? (uint8_t)(mtConfig.audioCodecConfig.volume + 10)
                                                          : MASTER_VOLUME_DEFAULT;
            engine.setHeadphonesVolume(mtConfig.audioCodecConfig.volume);
            saveConfig();
            return;
        }
        case mSaturation:
            v.saturationType = SaturationType::kSoftClip;
            engine.setSaturationType((SaturationType)v.saturationType);
            break;
        case mLimThreshold:
            v.limiterThreshold = LIMITER_THRESHOLD_DEFAULT;
            engine.setLimiterThreshold(v.limiterThreshold);
            break;
        case mLimAttack:
            v.limiterAttack = 100;
            engine.setLimiterAttack(v.limiterAttack);
            break;
        case mLimRelease:
            v.limiterRelease = 0.512f;
            engine.setLimiterRelease(v.limiterRelease);
            break;
        case mLimKey:
            v.limiterSidechain = LIMITER_SIDECHAIN_DEFAULT;
            engine.setLimiterSidechain(v.limiterSidechain);
            break;
        case mBass:
            v.bassBoost = BASS_BOOST_DEFAULT;
            masterEnhancer.changeBassBoost(v.bassBoost);
            break;
        case mStereo:
            v.stereoBoost = STEREO_BOOST_DEFAULT;
            masterEnhancer.changeStereoBoost(v.stereoBoost);
            break;
        case mRevSize: v.reverb.size = DEFAULT_REVERB_SIZE; engine.setReverbSize(v.reverb.size); break;
        case mRevDamp: v.reverb.damp = DEFAULT_REVERB_DAMP; engine.setReverbDamp(v.reverb.damp); break;
        case mRevPredelay: v.reverb.predelay = DEFAULT_REVERB_PREDELAY; engine.setReverbPredelay(v.reverb.predelay); break;
        case mRevDiffusion: v.reverb.diffusion = DEFAULT_REVERB_DIFFUSION; engine.setReverbDiffusion(v.reverb.diffusion); break;
        case mRevVolume: v.reverbVolume = DEFAULT_REVERB_VOLUME; engine.refreshReverbVolume(); break;
        case mDlyVolume: v.delayVolume = DEFAULT_DELAY_VOLUME; engine.refreshDelayVolume(); break;
        case mDryMix: v.dryMixVolume = DEFAULT_DRY_MIX_VOLUME; engine.refreshTrackVolume(); break;
        case mLineIn:
            v.lineInVolume = DEFAULT_LINE_IN_VOLUME;
            engine.refreshLineInStreamVolume();
            engine.refreshLineInStreamDelaySend();
            engine.refreshLineInStreamReverbSend();
            break;
        default:
            if (id >= mEq0 && id <= mEq4)
            {
                v.eqBandAdjustment[id - mEq0] = BAND_ADJUSTMENT_DEFAULT;
                masterEnhancer.fiveBandsEq.change(v.eqBandAdjustment);
                break;
            }
            if (id >= mTrack0 && id <= mTrack7)
            {
                v.trackVolume[id - mTrack0] = DEFAULT_TRACK_VOLUME;
                engine.refreshTrackVolume();
                break;
            }
#ifdef FEATURE_SYNTH
            if (id >= mSynth0 && id <= mSynth2)
            {
                const int k = id - mSynth0;
                v.synthPart[k].gainDb = Synth::kGainDefault;
                engine.setSynthParam(audioEngine::SynthParam::kVolume, k, v.synthPart[k].gainDb,
                                     audioEngine::SynthValuesSource::kInstrument);
                break;
            }
#endif
            {
                ms::Settings st = edited();
                const ms::Settings d;
                bool done = true;
                if (id >= mC1P0 && id <= mC1P3)
                    st.slot[0].p[id - mC1P0] = ms::defaultSlot(st.slot[0].type).p[id - mC1P0];
                else if (id >= mC2P0 && id <= mC2P3)
                    st.slot[1].p[id - mC2P0] = ms::defaultSlot(st.slot[1].type).p[id - mC2P0];
                else if (id == mC1Type || id == mC2Type)
                    st.slot[id == mC1Type ? 0 : 1] = ms::Slot();
                else if (id == mGlue)
                    st.glue = d.glue;
                else if (id == mGlueStyle)
                    st.glueStyle = d.glueStyle;
                else if (id == mDuckDepth)
                    st.duckDepth = d.duckDepth;
                else if (id == mDuckRelease)
                    st.duckRelease = d.duckRelease;
                else if (id == mDuckOn)
                    st.duckOn = d.duckOn;
                else
                    done = false;
                if (done)
                    store(st);
                return;
            }
    }
    projectChanged();
}

// a list value (On / Off, names): Middle steps it, going round
bool isList(int id)
{
    switch (id)
    {
        case mSaturation:
        case mLimKey:
        case mC1Type:
        case mC2Type:
        case mGlueStyle:
        case mDuckOn:
        case mDuckTrack:
        case mDuckRelease:
        case mDuckShape:
        case mDuckNoise:
        case mDlySync:
        case mDlyPingPong:
        case mScope: return true;
        default: return false;
    }
}
} // namespace

// ---------------------------------------------------------------------------
void cGibGobMasterFx::initDisplayControls()
{
    if (s == nullptr)
    {
        s = new (s_memory) State();
        s->model.valid = false;
        for (int i = 0; i < 8; i++)
        {
            s->cursor[i] = 0;
            s->view8[i] = 0;
            s->quickBack[i] = -1;
        }
    }
    strControlProperties prop;
    prop.x = 0;
    prop.y = 0;
    prop.w = kScreenW;
    prop.h = 480;
    prop.style = controlStyleShow;
    prop.data = &s->view;
    control = display.createControl<SynthEditControl>(&prop);
}

void cGibGobMasterFx::start(uint32_t options)
{
    moduleRefresh = 1;
    screenOpened();
    ms::init();
    const int want = (int)((options >> 8) & 0xFF);
    if (want >= 1 && want <= 8)
        page = want - 1;
    // a pattern with its own colour / glue / duck opens on them
    editPattern = ms::patternHasOwn(current());
    s_message[0] = 0;
    s_lastGr = -1.0f;
    s->model.valid = false;

    SynthView& v = s->view;
    v.help.active = false;
    v.help.title = "Master - shortcuts";
    v.help.lines = kHelpMasterFx;
    v.help.count = (int)(sizeof(kHelpMasterFx) / sizeof(kHelpMasterFx[0]));
    v.avatar.names = nullptr;

    songTimer.hide();
    titleBar->hide();
    setDefaultScreenFunct();
    refresh();
    display.synchronizeRefresh();
}

void cGibGobMasterFx::stop()
{
    moduleRefresh = 0;
}

void cGibGobMasterFx::setDefaultScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();
    ip->setButtonObj(interfaceButtonPlay, functPlay);
    ip->setButtonObj(interfaceButtonUp, functUp);
    ip->setButtonObj(interfaceButtonDown, functDown);
    ip->setButtonObj(interfaceButtonLeft, functLeft);
    ip->setButtonObj(interfaceButtonRight, functRight);
    ip->setButtonObj(interfaceButtonShift, functShift);
    ip->setButtonObj(interfaceButtonMiniMiddle, functMiddle);
    ip->setButtonObj(interfaceButtonDelete, functDelete);
    ip->setButtonObj(interfaceButtonMiniMenu, functMenu);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, functTopRow);
    ip->setButtonObj(interfaceButtonNote, functColour);
    ip->setButtonObj(interfaceButtonInstr, functColour);
    ip->setButtonObj(interfaceButtonFx1, functColour);
    ip->setButtonObj(interfaceButtonFx2, functColour);
    bindModuleSwitchButtons(ip, functSwitchModule);
    ip->setButtonObj(interfaceButtonPattern, functPattern);
    ip->setPotObj(interfacePot0, functEncoder, false);
}

void cGibGobMasterFx::update()
{
    if (s_message[0] && s_messageAge > 1600)
    {
        s_message[0] = 0;
        refresh();
    }
    // the glue's gain reduction, live on its page
    if (page == 2 && s_meterAge > 120)
    {
        s_meterAge = 0;
        const float gr = ms::engine().glueReduction();
        if (fabsf(gr - s_lastGr) > 0.05f)
        {
            s_lastGr = gr;
            refresh();
        }
    }
}

void cGibGobMasterFx::say(const char* text)
{
    snprintf(s_message, sizeof(s_message), "%s", text);
    s_messageAge = 0;
}

void cGibGobMasterFx::refresh()
{
    rebuildIfNeeded();
    fillInfo();
    fillView(s->view, s->model, page, s->view8[page], s->cursor[page], s->info);
    s->cursor[page] = s->view.cursor;
    // the glue's live gain reduction under its title
    if (page == 2)
        for (int p = 0; p < s->view.layout.panelCount; p++)
            if (strncmp(s->view.panelTitle[p], "GLUE", 4) == 0)
                snprintf(s->view.panelInfo[p], sizeof(s->view.panelInfo[p]), "-%.1f dB", ms::engine().glueReduction());
    display.refreshControl(control);
}

void cGibGobMasterFx::goToPage(int p)
{
    if (p == page)
    {
        const PageModel& pm = s->model.page[page];
        if (pm.viewCount > 1)
        {
            s->view8[page] = (s->view8[page] + 1) % pm.viewCount;
            s->cursor[page] = 0;
            s->quickBack[page] = -1;
        }
    }
    else
        page = clampi(p, 0, 7);
    refresh();
}

void cGibGobMasterFx::moveCursor(int dx, int dy)
{
    const ViewLayout& l = s->view.layout;
    const int next = navigate(l, s->cursor[page], dx, dy);
    if (next >= 0 && next != s->cursor[page])
    {
        s->cursor[page] = next;
        s->quickBack[page] = -1;
        refresh();
    }
}

void cGibGobMasterFx::colourButton(int k)
{
    const ViewLayout& l = s->view.layout;
    const int target = l.quick[k];
    if (target < 0)
        return;
    if (s->cursor[page] == target && s->quickBack[page] >= 0)
    {
        s->cursor[page] = s->quickBack[page];
        s->quickBack[page] = -1;
    }
    else if (s->cursor[page] != target)
    {
        if (s->quickBack[page] < 0)
            s->quickBack[page] = s->cursor[page];
        s->cursor[page] = target;
    }
    refresh();
}

void cGibGobMasterFx::changeValue(int value)
{
    const ViewLayout& l = s->view.layout;
    if (s->cursor[page] >= l.cellCount || value == 0)
        return;
    const int id = l.cell[s->cursor[page]].id;
    if (isAction(id))
        return; // (Middle does those)
    changeItem(id, value > 0 ? 1 : -1, value > 1 || value < -1);
    refresh();
}

void cGibGobMasterFx::setDefault()
{
    const ViewLayout& l = s->view.layout;
    if (s->cursor[page] >= l.cellCount)
        return;
    defaultItem(l.cell[s->cursor[page]].id);
    refresh();
}

void cGibGobMasterFx::middle()
{
    const ViewLayout& l = s->view.layout;
    if (s->cursor[page] >= l.cellCount)
        return;
    const int id = l.cell[s->cursor[page]].id;
    if (id == mCopyToPattern)
        tool(10);
    else if (id == mBackToSong)
        tool(2);
    else if (id == mInitFx)
        tool(3);
    else if (id == mScope)
        tool(editPattern ? 0 : 1);
    else if (isList(id))
    {
        // a list: the next one, round to the first after the last
        char was[16];
        snprintf(was, sizeof(was), "%s", s->info.item[id].value);
        changeItem(id, 1, false);
        fillInfo();
        if (strcmp(was, s->info.item[id].value) == 0)
        {
            // it was the last: back to the first (step down as far as it goes)
            for (int k = 0; k < 40; k++)
                changeItem(id, -1, false);
        }
        refresh();
    }
}

void cGibGobMasterFx::tool(int button)
{
    switch (button)
    {
        case 0:
            editPattern = false;
            say("Editing the song's colour, glue and duck");
            break;
        case 1:
            editPattern = true;
            say(ms::patternHasOwn(current()) ? "Editing this pattern's own"
                                             : "This pattern: the first change makes them its own");
            break;
        case 2:
            if (ms::patternHasOwn(current()))
            {
                ms::clearPatternSettings(current());
                newFileManager.setActualPatternStructChanged();
                say("The pattern plays the song's FX again");
            }
            else
                say("This pattern has no FX of its own");
            editPattern = false;
            break;
        case 3:
            store(ms::Settings());
            say(editPattern ? "This pattern's FX: all off" : "The song's FX: all off");
            break;
        case 10:
            ms::setPatternSettings(current(), ms::songSettings());
            newFileManager.setActualPatternStructChanged();
            editPattern = true;
            say("The song's FX copied to this pattern");
            break;
        case 7: back(); return;
        default: return;
    }
    s->model.valid = false;
    refresh();
}

void cGibGobMasterFx::back()
{
    mtInterface.deactivateModule(this);
    mtInterface.activateModule(&gibgobHome, 0);
}

// ---------------------------------------------------------------------------
static void functPlay(uint8_t state)
{
    if (state != buttonPress)
        return;
    if (sequencer.getSeqState() == Sequencer::SEQ_STATE_STOP && !sequencer.isCountingIn())
        playFromStop();
    else
    {
        sequencer.stop();
        setRecArmed(false);
    }
}
static void functUp(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        MF->moveCursor(0, -1);
}
static void functDown(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        MF->moveCursor(0, 1);
}
static void functLeft(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        MF->moveCursor(-1, 0);
}
static void functRight(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
        MF->moveCursor(1, 0);
}
static void functShift(uint8_t state)
{
    if (shiftButton(state))
        MF->refresh();
}
static void functMiddle(uint8_t state)
{
    if (middleBlocked(state))
        return;
    if (state == buttonPress)
        MF->middle();
}
static void functDelete(uint8_t state)
{
    if (state == buttonPress)
        MF->setDefault();
}
static void functTopRow(uint8_t button, uint8_t state)
{
    const int idx = button - interfaceButton0;
    if (idx < 0 || idx >= 8 || state != buttonPress)
        return;
    if (shiftActive())
        MF->tool(idx);
    else
        MF->goToPage(idx);
}
static void functColour(uint8_t button, uint8_t state)
{
    if (state != buttonPress)
        return;
    int k = -1;
    if (button == interfaceButtonNote)
        k = 0;
    else if (button == interfaceButtonInstr)
        k = 1;
    else if (button == physFx1Button())
        k = 2;
    else if (button == physFx2Button())
        k = 3;
    if (k >= 0)
        MF->colourButton(k);
}
static void functEncoder(int16_t value)
{
    if (value != 0)
        MF->changeValue(value);
}
static void functPattern(uint8_t state)
{
    if (state == buttonPress)
        MF->back();
}
static void functSwitchModule(uint8_t button)
{
    MF->eventFunct(eventSwitchModule, MF, &button, 0);
}
static void functMenu(uint8_t state)
{
    if (state == buttonPress && !mtMenuPopup.isPopupVisible() && (shiftActive() || s->view.help.active))
    {
        toggleHelp(s->view.help, MF->ip);
        MF->refresh();
        return;
    }
    if (s->view.help.active)
        return;
    if (state == buttonPress)
        mtMenuPopup.showModulePopup(MF);
    else if (state == buttonRelease)
        mtMenuPopup.hideModulePopup(MF);
}
