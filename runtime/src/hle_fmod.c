/* fmodex.dll and fmod_event.dll (FMOD Ex 4.44.31): silent for now.
 *
 * What it does: answers the 36 FMOD functions the game imports with FMOD_OK, handing out small dummy objects for every
 * object it asks for (event system, project, events, parameters, channel groups), so the game runs without sound.
 * The methods are MSVC C++ members declared __stdcall (QAG in the mangled names): `this` is the first stack argument,
 * so nargs counts it. FMOD_* C functions are stdcall too.
 * What it does not do: play anything. The plan (docs/PLAN.md) is the native FMOD Ex library behind these entry points.
 */
#include <string.h>

#include "hle.h"

enum { FMOD_OK = 0 };

static uint32_t dummy(const char *what) {          /* a small zeroed guest object, never freed (the game keeps them) */
    uint32_t p = gcalloc(64);
    usf_log("fmod: dummy %s at %08x\n", what, p);
    return p;
}
static uint32_t out_obj(uint32_t pp, const char *what) { if (pp) W32(pp, dummy(what)); return FMOD_OK; }
static uint32_t out_int(uint32_t p, uint32_t v) { if (p) W32(p, v); return FMOD_OK; }

#define F(name) static uint32_t name(CPU *c, uint32_t a)
F(ok) { (void)c; (void)a; return FMOD_OK; }
F(es_create) { (void)c; return out_obj(ARG(0), "EventSystem"); }                  /* FMOD_EventSystem_Create(EventSystem **) */
F(es_get_system) { (void)c; return out_obj(ARG(1), "System"); }
F(es_load) { (void)c; usf_log("fmod: load %s\n", ARG(1) ? STR(ARG(1)) : "?"); return out_obj(ARG(3), "EventProject"); }
F(es_project_by_index) { (void)c; return out_obj(ARG(2), "EventProject"); }
F(es_event_by_id) { (void)c; return out_obj(ARG(3), "Event"); }
F(ev_param_by_index) { (void)c; return out_obj(ARG(2), "EventParameter"); }
F(ev_channel_group) { (void)c; return out_obj(ARG(1), "ChannelGroup"); }
F(ev_get_info) {                                                   /* (this, int *index, char **name, FMOD_EVENT_INFO *) */
    (void)c;
    out_int(ARG(1), 0);
    if (ARG(2)) { static uint32_t empty; if (!empty) empty = gcalloc(4); W32(ARG(2), empty); }
    return FMOD_OK;
}
F(sys_one_driver) { (void)c; return out_int(ARG(1), 1); }          /* getNumDrivers */
F(sys_driver0) { (void)c; return out_int(ARG(1), 0); }             /* getDriver */
F(sys_driver_info) {                                               /* (this, id, char *name, namelen, GUID *) */
    (void)c;
    if (ARG(2) && ARG(3)) { const char n[] = "Default"; uint32_t k = ARG(3) < sizeof n ? ARG(3) : sizeof n; memcpy(HOST(ARG(2)), n, k); W8(ARG(2) + k - 1, 0); }
    if (ARG(4)) memset(HOST(ARG(4)), 0, 16);
    return FMOD_OK;
}
F(sys_driver_caps) { (void)c; out_int(ARG(2), 0); out_int(ARG(3), 48000); return out_int(ARG(4), 3); }   /* stereo */
F(sys_output) { (void)c; return out_int(ARG(1), 0); }
F(zero_out1) { (void)c; return out_int(ARG(1), 0); }               /* getNumChannels, getLength... */
F(cg_get_channel) { (void)c; return out_obj(ARG(2), "Channel"); }
F(snd_loop_points) { (void)c; out_int(ARG(1), 0); return out_int(ARG(3), 0); }

#define FX "fmodex.dll"
#define FE "fmod_event.dll"
const HleImport hle_fmod_table[] = {
    {FX, "FMOD_Memory_Initialize", 6, CONV_STDCALL, ok},
    {FX, "?getAdvancedSettings@System@FMOD@@QAG?AW4FMOD_RESULT@@PAUFMOD_ADVANCEDSETTINGS@@@Z", 2, CONV_STDCALL, ok},
    {FX, "?setAdvancedSettings@System@FMOD@@QAG?AW4FMOD_RESULT@@PAUFMOD_ADVANCEDSETTINGS@@@Z", 2, CONV_STDCALL, ok},
    {FX, "?setSpeakerMode@System@FMOD@@QAG?AW4FMOD_RESULT@@W4FMOD_SPEAKERMODE@@@Z", 2, CONV_STDCALL, ok},
    {FX, "?getDriver@System@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z", 2, CONV_STDCALL, sys_driver0},
    {FX, "?setSoftwareFormat@System@FMOD@@QAG?AW4FMOD_RESULT@@HW4FMOD_SOUND_FORMAT@@HHW4FMOD_DSP_RESAMPLER@@@Z", 6, CONV_STDCALL, ok},
    {FX, "?getDriverInfo@System@FMOD@@QAG?AW4FMOD_RESULT@@HPADHPAUFMOD_GUID@@@Z", 5, CONV_STDCALL, sys_driver_info},
    {FX, "?setDSPBufferSize@System@FMOD@@QAG?AW4FMOD_RESULT@@IH@Z", 3, CONV_STDCALL, ok},
    {FX, "?getDriverCaps@System@FMOD@@QAG?AW4FMOD_RESULT@@HPAIPAHPAW4FMOD_SPEAKERMODE@@@Z", 5, CONV_STDCALL, sys_driver_caps},
    {FX, "?setOutput@System@FMOD@@QAG?AW4FMOD_RESULT@@W4FMOD_OUTPUTTYPE@@@Z", 2, CONV_STDCALL, ok},
    {FX, "?getOutput@System@FMOD@@QAG?AW4FMOD_RESULT@@PAW4FMOD_OUTPUTTYPE@@@Z", 2, CONV_STDCALL, sys_output},
    {FX, "?getNumDrivers@System@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z", 2, CONV_STDCALL, sys_one_driver},
    {FX, "?getNumChannels@ChannelGroup@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z", 2, CONV_STDCALL, zero_out1},
    {FX, "?getChannel@ChannelGroup@FMOD@@QAG?AW4FMOD_RESULT@@HPAPAVChannel@2@@Z", 3, CONV_STDCALL, cg_get_channel},
    {FX, "?setPosition@Channel@FMOD@@QAG?AW4FMOD_RESULT@@II@Z", 3, CONV_STDCALL, ok},
    {FX, "?setLoopCount@Sound@FMOD@@QAG?AW4FMOD_RESULT@@H@Z", 2, CONV_STDCALL, ok},
    {FX, "?getLength@Sound@FMOD@@QAG?AW4FMOD_RESULT@@PAII@Z", 3, CONV_STDCALL, zero_out1},
    {FX, "?getLoopPoints@Sound@FMOD@@QAG?AW4FMOD_RESULT@@PAII0I@Z", 5, CONV_STDCALL, snd_loop_points},
    {FE, "FMOD_EventSystem_Create", 1, CONV_STDCALL, es_create},
    {FE, "?init@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@HIPAXI@Z", 5, CONV_STDCALL, ok},
    {FE, "?update@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@XZ", 1, CONV_STDCALL, ok},
    {FE, "?release@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@XZ", 1, CONV_STDCALL, ok},
    {FE, "?set3DNumListeners@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@H@Z", 2, CONV_STDCALL, ok},
    {FE, "?load@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@PBDPAUFMOD_EVENT_LOADINFO@@PAPAVEventProject@2@@Z", 4, CONV_STDCALL, es_load},
    {FE, "?getProjectByIndex@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@HPAPAVEventProject@2@@Z", 3, CONV_STDCALL, es_project_by_index},
    {FE, "?getEventBySystemID@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@IIPAPAVEvent@2@@Z", 4, CONV_STDCALL, es_event_by_id},
    {FE, "?getSystemObject@EventSystem@FMOD@@QAG?AW4FMOD_RESULT@@PAPAVSystem@2@@Z", 2, CONV_STDCALL, es_get_system},
    {FE, "?getParameterByIndex@Event@FMOD@@QAG?AW4FMOD_RESULT@@HPAPAVEventParameter@2@@Z", 3, CONV_STDCALL, ev_param_by_index},
    {FE, "?setPitch@Event@FMOD@@QAG?AW4FMOD_RESULT@@MW4FMOD_EVENT_PITCHUNITS@@@Z", 3, CONV_STDCALL, ok},
    {FE, "?setVolume@Event@FMOD@@QAG?AW4FMOD_RESULT@@M@Z", 2, CONV_STDCALL, ok},
    {FE, "?stop@Event@FMOD@@QAG?AW4FMOD_RESULT@@_N@Z", 2, CONV_STDCALL, ok},
    {FE, "?start@Event@FMOD@@QAG?AW4FMOD_RESULT@@XZ", 1, CONV_STDCALL, ok},
    {FE, "?setCallback@Event@FMOD@@QAG?AW4FMOD_RESULT@@P6G?AW43@PAUFMOD_EVENT@@W4FMOD_EVENT_CALLBACKTYPE@@PAX22@Z2@Z", 3, CONV_STDCALL, ok},
    {FE, "?getInfo@Event@FMOD@@QAG?AW4FMOD_RESULT@@PAHPAPADPAUFMOD_EVENT_INFO@@@Z", 4, CONV_STDCALL, ev_get_info},
    {FE, "?setValue@EventParameter@FMOD@@QAG?AW4FMOD_RESULT@@M@Z", 2, CONV_STDCALL, ok},
    {FE, "?setPaused@Event@FMOD@@QAG?AW4FMOD_RESULT@@_N@Z", 2, CONV_STDCALL, ok},
    {FE, "?getChannelGroup@Event@FMOD@@QAG?AW4FMOD_RESULT@@PAPAVChannelGroup@2@@Z", 2, CONV_STDCALL, ev_channel_group},
    {NULL, NULL, 0, 0, NULL},
};
