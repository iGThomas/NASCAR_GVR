// ============================================================================
//  GvrIOFfb.cpp - collision jolts at cabinet strength, and a log of the force feedback.
//
//  Jolts. A collision is a spring with its centre moved, sent for ONE race frame. The cabinet's
//  own motor path in Steering.dll doubles the strength and divides the offset by the spring ramp
//  (msg 0x56, 70 = 0.70); its DirectInput path does neither. A wall hit (centre 35, strength 25)
//  is 25 % of full torque on the cabinet and 9 % on a PC wheel, for 5 ms at 190 frames per
//  second. ffb_filter restores both steps and holds the jolt for [Wheel] CollisionTime.
//  CollisionForce: 100 = as on the cabinet. The steady spring is not changed.
//
//  Direct forces ([Wheel] ForceStyle, automatic on the Logitech G920 and the Xbox G923).
//  Steering.dll creates every effect at full strength and turns it down with the overall gain
//  only. A wheel that ignores that gain holds the spring at full strength and hides the rest.
//  In this mode the strength goes into the effect itself, a jolt is a push (constant force)
//  instead of a moved spring, and the wheel is reset and its motor switched on once.
//
//  Taken back. Windows removes the effects from a wheel that is taken away (Alt+Tab) and
//  Steering.dll sends them again only when they change. They are sent again here, on every wheel.
//
//  Log.
//  The race sends its forces to GvrIO device 5 and the original Steering.dll plays them on the
//  wheel through DirectInput. Steering.dll ignores every DirectInput error, so without this log
//  a wheel that refuses the forces looks the same as a race that sends none. Two things are
//  logged, both only when they change:
//    * what the race sends: 0x1d spring (strength, centre), 0x35 damper, 0x19 / 0x1b vibration
//      (strength, period). A collision is a spring with its centre moved.
//    * what the wheel answers: the DirectInput result of taking the wheel and of each effect.
// ============================================================================
#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <stdlib.h>
#include "GvrIOPad.h"
#include "GvrIOFfb.h"

// Steering.dll keeps its state in one object, at the same offsets in the 1.1, 1.5 and 2.0.2 builds.
static const DWORD kStampRacing = 0x46B7AF16, kStampTeam = 0x4A5E3C7D, kStamp15 = 0x4803BA81;
static const DWORD kObjectRva   = 0x70F8;
enum { OFS_SINE_A = 144, OFS_SINE_B = 160, OFS_DEVICE = 212, OFS_DAMPER = 216, OFS_SPRING = 220, OFS_CONSTANT = 224 };

enum { E_SPRING, E_DAMPER, E_SINE_A, E_SINE_B, E_PUSH, E_COUNT };
static const char* const s_effName[E_COUNT] = { "spring", "damper", "vibration A", "vibration B", "push" };
static void*   g_device = NULL;
static void*   g_effect[E_COUNT];
static HRESULT g_effHr[E_COUNT];
static bool    g_effSeen[E_COUNT];
static HRESULT g_acqHr = S_OK;
static bool    g_acqSeen = false;
static int     g_acqLines = 0, g_effLines = 0;

typedef HRESULT (STDMETHODCALLTYPE *PFN_Acquire)(void* self);
typedef HRESULT (STDMETHODCALLTYPE *PFN_SetParameters)(void* self, LPCDIEFFECT e, DWORD flags);
typedef HRESULT (STDMETHODCALLTYPE *PFN_Stop)(void* self);
static PFN_Acquire       g_realAcquire = NULL;
static PFN_SetParameters g_realSetParameters = NULL;
static PFN_Stop          g_realStop = NULL;

// ---------------------------------------------------------------- direct forces
static bool g_direct = false, g_started = false;

// What each effect should be playing, to send it again when the wheel comes back.
struct Playing {
    bool on;
    DIEFFECT e; DWORD flags;
    union { DICONDITION c; DIPERIODIC p; DICONSTANTFORCE f; BYTE raw[32]; } u;
};
static Playing g_play[E_COUNT];

static LONG scaled(LONG v, DWORD gain) { return (LONG)((LONGLONG)v * (LONG)gain / 10000); }

// The same force with the strength inside the effect and the overall gain at full.
static void make_direct(int i, Playing& p)
{
    if (!(p.flags & DIEP_GAIN) || !(p.flags & DIEP_TYPESPECIFICPARAMS)) return;
    DWORD g = p.e.dwGain > 10000 ? 10000 : p.e.dwGain;
    if ((i == E_SPRING || i == E_DAMPER) && p.e.cbTypeSpecificParams == sizeof(DICONDITION)) {
        p.u.c.lPositiveCoefficient = scaled(p.u.c.lPositiveCoefficient, g);
        p.u.c.lNegativeCoefficient = scaled(p.u.c.lNegativeCoefficient, g);
        p.u.c.dwPositiveSaturation = scaled(p.u.c.dwPositiveSaturation, g);
        p.u.c.dwNegativeSaturation = scaled(p.u.c.dwNegativeSaturation, g);
    } else if ((i == E_SINE_A || i == E_SINE_B) && p.e.cbTypeSpecificParams == sizeof(DIPERIODIC)) {
        p.u.p.dwMagnitude = scaled(p.u.p.dwMagnitude, g);
        p.u.p.lOffset = 0;               // full swing plus an offset is more than a wheel can play
    } else return;
    p.e.dwGain = 10000;
}

static void log_answer(int i, HRESULT hr)
{
    if (g_effSeen[i] && hr == g_effHr[i]) return;
    g_effSeen[i] = true; g_effHr[i] = hr;
    if (g_effLines++ < 40)
        shim_log("force feedback: wheel's answer to %s -> hr 0x%08lX (%s)", s_effName[i], (unsigned long)hr,
                 SUCCEEDED(hr) ? "ok" : hr == DIERR_NOTEXCLUSIVEACQUIRED ? "not played - Steering.dll does not hold the wheel" : "not played");
}

// Once, the first time the wheel is really held. Before that no effect has played, and later
// a reset would remove effects that are playing.
static void start_wheel(void)
{
    if (g_started || !g_direct) return;
    g_started = true;
    LPDIRECTINPUTDEVICE8A d = (LPDIRECTINPUTDEVICE8A)g_device;
    HRESULT reset = d->SendForceFeedbackCommand(DISFFC_RESET);
    HRESULT motor = d->SendForceFeedbackCommand(DISFFC_SETACTUATORSON);
    DIPROPDWORD g; g.diph.dwSize = sizeof g; g.diph.dwHeaderSize = sizeof g.diph;
    g.diph.dwObj = 0; g.diph.dwHow = DIPH_DEVICE; g.dwData = DI_FFNOMINALMAX;
    HRESULT gain = d->SetProperty(DIPROP_FFGAIN, &g.diph);
    shim_log("force feedback: wheel reset -> hr 0x%08lX, motor on -> hr 0x%08lX, full gain -> hr 0x%08lX",
             (unsigned long)reset, (unsigned long)motor, (unsigned long)gain);
}

static void play_again(void)
{
    int n = 0;
    for (int i = 0; i < E_COUNT; ++i) {
        if (!g_play[i].on || i == E_PUSH) continue;          // a jolt is over by now
        log_answer(i, g_realSetParameters(g_effect[i], &g_play[i].e, g_play[i].flags));
        ++n;
    }
    static int s_lines = 0;
    if (n && s_lines++ < 20) shim_log("force feedback: wheel taken back - %d effect(s) sent again", n);
}

static HRESULT STDMETHODCALLTYPE hook_Acquire(void* self)
{
    HRESULT hr = g_realAcquire(self);
    if (self == g_device && (!g_acqSeen || hr != g_acqHr)) {
        g_acqSeen = true; g_acqHr = hr;
        if (g_acqLines++ < 20)
            shim_log("force feedback: Steering.dll takes the wheel -> hr 0x%08lX (%s)", (unsigned long)hr,
                     SUCCEEDED(hr) ? "ok" : hr == DIERR_OTHERAPPHASPRIO ? "refused - the race is not in front, or another program holds it" : "failed");
    }
    // DI_OK: it was not held before this call (S_FALSE: it already was)
    if (self == g_device && hr == DI_OK) { start_wheel(); play_again(); }
    return hr;
}

static HRESULT STDMETHODCALLTYPE hook_SetParameters(void* self, LPCDIEFFECT e, DWORD flags)
{
    for (int i = 0; i < E_COUNT; ++i) {
        if (!self || self != g_effect[i]) continue;
        Playing& p = g_play[i];
        if (!e || e->dwSize != sizeof(DIEFFECT) || !e->lpvTypeSpecificParams || e->cbTypeSpecificParams > sizeof p.u) break;
        p.e = *e; p.flags = flags;
        memcpy(&p.u, e->lpvTypeSpecificParams, e->cbTypeSpecificParams);
        p.e.lpvTypeSpecificParams = &p.u;
        p.e.rgdwAxes = NULL; p.e.rglDirection = NULL; p.e.lpEnvelope = NULL;      // not in the flags it uses
        p.on = (flags & DIEP_START) != 0 && !(flags & ~(DWORD)(DIEP_START | DIEP_GAIN | DIEP_TYPESPECIFICPARAMS));
        if (g_direct && p.on) make_direct(i, p);
        HRESULT hr = g_realSetParameters(self, p.on ? &p.e : e, flags);
        log_answer(i, hr);
        return hr;
    }
    return g_realSetParameters(self, e, flags);
}

static HRESULT STDMETHODCALLTYPE hook_Stop(void* self)
{
    for (int i = 0; i < E_COUNT; ++i) if (self && self == g_effect[i]) g_play[i].on = false;
    return g_realStop(self);
}

// A push that ends by itself after `ms`, so it can never stay on. percent: -100..100.
static bool push(int percent, int ms)
{
    if (!g_effect[E_PUSH]) return false;
    DICONSTANTFORCE f; f.lMagnitude = percent * 100;
    DIEFFECT e; memset(&e, 0, sizeof e);
    e.dwSize = sizeof e; e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    e.dwDuration = ms * 1000; e.dwGain = 10000; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cbTypeSpecificParams = sizeof f; e.lpvTypeSpecificParams = &f;
    HRESULT hr = g_realSetParameters(g_effect[E_PUSH], &e, DIEP_DURATION | DIEP_GAIN | DIEP_TYPESPECIFICPARAMS | DIEP_START);
    log_answer(E_PUSH, hr);
    return SUCCEEDED(hr);
}

static bool direct_wanted(void)
{
    char ini[MAX_PATH], v[32] = "";
    if (shim_settings_path(ini, sizeof ini)) GetPrivateProfileStringA("Wheel", "ForceStyle", "auto", v, sizeof v, ini);
    DIPROPDWORD id; id.diph.dwSize = sizeof id; id.diph.dwHeaderSize = sizeof id.diph;
    id.diph.dwObj = 0; id.diph.dwHow = DIPH_DEVICE; id.dwData = 0;
    ((LPDIRECTINPUTDEVICE8A)g_device)->GetProperty(DIPROP_VIDPID, &id.diph);
    DWORD vid = LOWORD(id.dwData), pid = HIWORD(id.dwData);
    bool g920 = vid == 0x046D && (pid == 0xC262 || pid == 0xC26D || pid == 0xC26E);
    bool on = _stricmp(v, "direct") == 0 || (_stricmp(v, "arcade") != 0 && g920);
    shim_log("force feedback: style %s (wheel %04lx:%04lx, ForceStyle = %s)", on ? "direct" : "arcade", vid, pid, v[0] ? v : "auto");
    return on;
}

static bool hook_slot(void* object, int slot, void* hook, void** orig)
{
    void** vt = *(void***)object;
    if (vt[slot] == hook) return true;
    DWORD old = 0;
    if (!VirtualProtect(&vt[slot], sizeof(void*), PAGE_READWRITE, &old)) return false;
    *orig = vt[slot];
    InterlockedExchangePointer(&vt[slot], hook);
    VirtualProtect(&vt[slot], sizeof(void*), old, &old);
    return true;
}

// Once: find the wheel and the effects Steering.dll opened, and watch their answers.
static bool s_steering = false;                  // Steering.dll was there to look at
static void attach(void)
{
    static bool s_done = false;
    if (s_done) return;
    BYTE* base = (BYTE*)GetModuleHandleA("Steering.dll");
    if (!base) return;
    s_done = s_steering = true;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    DWORD stamp = nt->FileHeader.TimeDateStamp;
    if (stamp != kStampRacing && stamp != kStampTeam && stamp != kStamp15) {
        shim_log("force feedback: unknown Steering.dll (%08lX) - the wheel's answers are not logged", stamp);
        return;
    }
    BYTE* o = *(BYTE**)(base + kObjectRva);
    if (!o) return;
    g_device = *(void**)(o + OFS_DEVICE);
    if (!g_device) {
        shim_log("force feedback: Steering.dll found no force feedback wheel");
        return;
    }
    g_effect[E_SPRING] = *(void**)(o + OFS_SPRING);
    g_effect[E_DAMPER] = *(void**)(o + OFS_DAMPER);
    g_effect[E_SINE_A] = *(void**)(o + OFS_SINE_A);
    g_effect[E_SINE_B] = *(void**)(o + OFS_SINE_B);
    shim_log("force feedback: Steering.dll opened the wheel - spring %s, damper %s, vibration A %s, B %s, constant force %s",
             g_effect[E_SPRING] ? "ok" : "MISSING", g_effect[E_DAMPER] ? "ok" : "MISSING",
             g_effect[E_SINE_A] ? "ok" : "MISSING", g_effect[E_SINE_B] ? "ok" : "MISSING",
             *(void**)(o + OFS_CONSTANT) ? "ok" : "MISSING");
    g_effect[E_PUSH] = *(void**)(o + OFS_CONSTANT);
    hook_slot(g_device, 7, (void*)hook_Acquire, (void**)&g_realAcquire);
    for (int i = 0; i < E_COUNT; ++i)
        if (g_effect[i]) {
            hook_slot(g_effect[i], 6, (void*)hook_SetParameters, (void**)&g_realSetParameters);
            hook_slot(g_effect[i], 8, (void*)hook_Stop, (void**)&g_realStop);
            break;
        }
    if (!g_realAcquire || !g_realSetParameters) return;
    g_direct = direct_wanted();
    // Steering.dll took the wheel when it opened it. If it holds it, this changes nothing.
    if (g_direct && SUCCEEDED(hook_Acquire(g_device))) start_wheel();
}

// ---------------------------------------------------------------- collision jolts
struct Jolt {
    int  force, hold;            // settings: percent of the cabinet's strength, ms
    int  ramp;                   // the race's spring ramp, percent (msg 0x56)
    int  steady;                 // the race's normal spring
    int  value, centre;          // the race's latest spring (centre 0: no contact)
    bool active; double until;   // a jolt is playing
    double gap;                  // no new jolt before this time
    int  outValue, outCentre;    // what is playing
    int  push;                   // the same jolt as one push, percent of full torque
};
enum JoltAct { J_FORWARD, J_SWALLOW, J_SEND };   // J_SEND: play outValue / outCentre

static int cap100(int v) { return v > 100 ? 100 : v < -100 ? -100 : v; }

static JoltAct jolt_start(Jolt& j, double now)
{
    int v = cap100(j.value * 2 * j.force / 100);
    if (v <= 0) return J_SWALLOW;
    j.active = true; j.until = now + j.hold;
    j.outValue = v; j.outCentre = cap100(j.centre * 100 / j.ramp);
    j.push = cap100(j.value * 2 * j.force / 100 * j.centre / j.ramp);
    return J_SEND;
}

static JoltAct jolt_spring(Jolt& j, int value, int centre, double now)
{
    j.value = value; j.centre = centre;
    if (!centre) {
        j.steady = value;
        return j.active ? J_SWALLOW : J_FORWARD;     // jolt_tick plays it when the jolt ends
    }
    return j.active || now < j.gap ? J_SWALLOW : jolt_start(j, now);
}

// Every race frame. A jolt never outlasts its time: scraping along a wall gives separate knocks
// with half that time between them, not a steady pull that would turn the wheel.
static JoltAct jolt_tick(Jolt& j, double now)
{
    if (j.active) {
        if (now < j.until) return J_SWALLOW;
        j.active = false; j.gap = now + j.hold / 2;
        j.outValue = j.steady; j.outCentre = 0;
        return J_SEND;
    }
    return j.centre && now >= j.gap ? jolt_start(j, now) : J_SWALLOW;
}

static double now_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / f.QuadPart;
}

static int setting(const char* ini, const char* key, int def, int max)
{
    int v = (int)GetPrivateProfileIntA("Wheel", key, def, ini);
    return v < 0 ? 0 : v > max ? max : v;
}

bool ffb_filter(const int* msg, FfbSend send)
{
    static Jolt j;
    static bool s_ready = false, s_off = false;
    if (!msg) return false;
    int id = msg[1];
    if (msg[0] != 5 && !(id == 1 && (j.active || j.centre))) return false;
    if (!s_ready) {
        attach();
        if (!s_steering) return false;
        s_ready = true;
        if (!g_device) { s_off = true; return false; }       // no PC wheel: the cabinet's motor needs no help
        char ini[MAX_PATH], v[32] = "";
        j.force = 100; j.hold = 100; j.ramp = 70;
        if (shim_settings_path(ini, sizeof ini)) {
            j.force = setting(ini, "CollisionForce", 100, 400);
            j.hold  = setting(ini, "CollisionTime", 100, 1000);
            GetPrivateProfileStringA("Wheel", "ForceFeedback", "arcade", v, sizeof v, ini);
        }
        s_off = _stricmp(v, "off") == 0;
        shim_log("force feedback: collision jolts at %d %% of the cabinet's strength, held %d ms%s", j.force, j.hold,
                 s_off ? " - not used, ForceFeedback = off" : "");
    }
    if (s_off) return false;
    JoltAct act = J_FORWARD;
    if (id == 0x56 && msg[2] >= 10 && msg[2] <= 100) j.ramp = msg[2];
    else if (id == 0x1E) { j.active = false; j.centre = 0; }                  // the race stops the spring
    else if (id == 0x1D) act = jolt_spring(j, msg[2], msg[3] ? *(const int*)msg[3] : 0, now_ms());
    else if (id == 1) { if (jolt_tick(j, now_ms()) != J_SEND) return false; act = J_SEND; }
    if (act == J_SEND) {
        static int s_lines = 0;
        // the spring keeps playing under a push
        if (g_direct && j.outCentre && push(-j.push, j.hold)) {
            if (s_lines++ < 60) shim_log("force feedback: played push %d %%, %d ms", j.push, j.hold);
            return id != 1;
        }
        int centre = j.outCentre, m[8] = { 5, 0x1D, j.outValue, (int)(INT_PTR)&centre, 0, 0, 0, 0 };
        send(m);
        if (s_lines++ < 60) shim_log("force feedback: played spring %d, centre %d", j.outValue, centre);
    }
    return act != J_FORWARD && id != 1;                      // the frame message always goes on
}

void ffb_trace(const int* msg)
{
    if (!msg || msg[0] != 5) return;
    int id = msg[1];
    if (id != 0x1D && id != 0x35 && id != 0x19 && id != 0x1B) return;
    attach();
    int value = msg[2], extra = msg[3] ? *(const int*)msg[3] : 0;
    if (id == 0x1D) {
        static int s_steady = -1, s_jolts = 0, s_centre = 0, s_strength = 0;
        static double s_since = 0;
        double now = now_ms();
        if (s_centre && !extra && s_jolts++ < 40)
            shim_log("force feedback: collision jolt - centre %d, strength %d, lasted %.0f ms", s_centre, s_strength, now - s_since);
        if (extra && !s_centre) s_since = now;
        if (extra) s_strength = value;
        s_centre = extra;
        // the spring ramps up over 3 s: log where it settles
        if (!extra && value != s_steady && (value == 0 || value % 10 == 0 || value == 25)) {
            static int s_lines = 0;
            if (s_lines++ < 12) shim_log("force feedback: race sends spring %d", value);
            s_steady = value;
        }
    } else if (id == 0x19 || id == 0x1B) {
        static int s_on[2], s_lines = 0;
        int k = id == 0x1B;
        if ((value > 0) != (s_on[k] != 0) && s_lines++ < 60) {
            if (value > 0) shim_log("force feedback: race sends vibration %c %d, period %d us", 'A' + k, value, extra);
            else           shim_log("force feedback: vibration %c off", 'A' + k);
        }
        s_on[k] = value > 0;
    }
}
