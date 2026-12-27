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

// Steering.dll keeps its state in one object, at the same offsets in both discs' builds.
static const DWORD kStampRacing = 0x46B7AF16, kStampTeam = 0x4A5E3C7D;
static const DWORD kObjectRva   = 0x70F8;
enum { OFS_SINE_A = 144, OFS_SINE_B = 160, OFS_DEVICE = 212, OFS_DAMPER = 216, OFS_SPRING = 220, OFS_CONSTANT = 224 };

enum { E_SPRING, E_DAMPER, E_SINE_A, E_SINE_B, E_COUNT };
static const char* const s_effName[E_COUNT] = { "spring", "damper", "vibration A", "vibration B" };
static void*   g_device = NULL;
static void*   g_effect[E_COUNT];
static HRESULT g_effHr[E_COUNT];
static bool    g_effSeen[E_COUNT];
static HRESULT g_acqHr = S_OK;
static bool    g_acqSeen = false;
static int     g_acqLines = 0, g_effLines = 0;

typedef HRESULT (STDMETHODCALLTYPE *PFN_Acquire)(void* self);
typedef HRESULT (STDMETHODCALLTYPE *PFN_SetParameters)(void* self, LPCDIEFFECT e, DWORD flags);
static PFN_Acquire       g_realAcquire = NULL;
static PFN_SetParameters g_realSetParameters = NULL;

static HRESULT STDMETHODCALLTYPE hook_Acquire(void* self)
{
    HRESULT hr = g_realAcquire(self);
    if (self == g_device && (!g_acqSeen || hr != g_acqHr)) {
        g_acqSeen = true; g_acqHr = hr;
        if (g_acqLines++ < 20)
            shim_log("force feedback: Steering.dll takes the wheel -> hr 0x%08lX (%s)", (unsigned long)hr,
                     SUCCEEDED(hr) ? "ok" : hr == DIERR_OTHERAPPHASPRIO ? "refused - the race is not in front, or another program holds it" : "failed");
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE hook_SetParameters(void* self, LPCDIEFFECT e, DWORD flags)
{
    HRESULT hr = g_realSetParameters(self, e, flags);
    for (int i = 0; i < E_COUNT; ++i) {
        if (self != g_effect[i] || (g_effSeen[i] && hr == g_effHr[i])) continue;
        g_effSeen[i] = true; g_effHr[i] = hr;
        if (g_effLines++ < 40)
            shim_log("force feedback: wheel's answer to %s -> hr 0x%08lX (%s)", s_effName[i], (unsigned long)hr,
                     SUCCEEDED(hr) ? "ok" : hr == DIERR_NOTEXCLUSIVEACQUIRED ? "not played - Steering.dll does not hold the wheel" : "not played");
    }
    return hr;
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
    if (stamp != kStampRacing && stamp != kStampTeam) {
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
    hook_slot(g_device, 7, (void*)hook_Acquire, (void**)&g_realAcquire);
    for (int i = 0; i < E_COUNT; ++i)
        if (g_effect[i]) { hook_slot(g_effect[i], 6, (void*)hook_SetParameters, (void**)&g_realSetParameters); break; }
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
};
enum JoltAct { J_FORWARD, J_SWALLOW, J_SEND };   // J_SEND: play outValue / outCentre

static int cap100(int v) { return v > 100 ? 100 : v < -100 ? -100 : v; }

static JoltAct jolt_start(Jolt& j, double now)
{
    int v = cap100(j.value * 2 * j.force / 100);
    if (v <= 0) return J_SWALLOW;
    j.active = true; j.until = now + j.hold;
    j.outValue = v; j.outCentre = cap100(j.centre * 100 / j.ramp);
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
        int centre = j.outCentre, m[8] = { 5, 0x1D, j.outValue, (int)(INT_PTR)&centre, 0, 0, 0, 0 };
        send(m);
        static int s_lines = 0;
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
