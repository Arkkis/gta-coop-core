// mouse.cpp -- mouse smoothing, for both games. A mouse that reports less often than frames are drawn (a 125 Hz mouse at 60 fps)
// hands one frame nothing and the next three counts, and the camera moves in uneven steps. The game reads the mouse once per frame,
// in CPad::UpdateMouse at its call to the DirectInput read _InputGetMouseState: every read joins a running
// total of the raw counts, and the game is handed that total averaged over the last few milliseconds instead of the raw read --
// as a fraction of a count (UpdateMouse makes whole counts floats: MouseFine writes the exact share over them after it; whole counts
// stepped a slow hand 0, 1, 0, 1 a frame, worst up and down, where the camera is slower and the hand moves less). Nothing is lost or
// added: the average returns to the whole total when the mouse rests, and the wheel and the buttons pass through untouched.
// The window is [mouse] smoothing in the plugin's ini, milliseconds (0 = off: the raw counts), and the MOUSE SMOOTHING menu row;
// the camera follows half a window late, so a window near a frame's length smooths without a felt lag.
#include "engine.h"
#include "coop.h"
#include "coop_os.h"
#include "patch.h"
#include "game.h"
#include <windows.h>

enum { COOP_MOUSE_SMOOTH_RING = 256 };	// samples of (when, totals); 256 frames is over 4 s at 60 fps, far more than the window holds
enum { COOP_MOUSE_SMOOTH_DEFAULT = 16 };	// ms: about a frame at 60 fps, so two reports one frame and three the next move the camera alike

struct MouseSmoothSample {
	int64_t t;	// when, in QueryPerformanceCounter units
	double x, y;	// the running totals at that moment
};
static MouseSmoothSample smoothRing[COOP_MOUSE_SMOOTH_RING];
static int smoothHead, smoothCount;
static double smoothTotal[2];	// every raw count since the game started, x and y
static double smoothHanded[2];	// the smoothed total the game has been handed so far, whole counts (the read's own LONGs)
static double smoothHandedFine[2];	// the same, exactly: what MouseFine gives the game
static double fineMove[2];	// this frame's exact share, for MouseFine
static bool fineReady;	// MouseReadSmooth made fineMove this frame (smoothing on, the read ok)
// CPad::UpdateMouse, thiscall: where the site led before us
static void (__fastcall *padUpdateMouse)(void *pad, void *) = (void (__fastcall *)(void *, void *))FN_CPad_UpdateMouse;
static int64_t smoothQpf, smoothWindow;	// the counter's frequency; the window in its units
static int smoothMs;	// the smoothing now and from the menu: 0 = off, the hook stays in and hands the raw counts
static int (__cdecl *inputMouseRead)(void *state);	// _InputGetMouseState: where the site led before us

// the raw total as a line in time: the counts of a read came in evenly since the read before (a read is where the line ends), and
// the line stands still before the oldest sample. A step at each read (the counts all at the read's moment) would leave the newest
// read out of any average that ends at it: the game got the last frame's total, a frame late, and nothing smoothed.
static double
SmoothedAt(const MouseSmoothSample &older, const MouseSmoothSample &newer, int64_t t, int axis)
{
	double a = axis ? older.y : older.x, b = axis ? newer.y : newer.x;
	if(newer.t <= older.t || t >= newer.t) return b;
	if(t <= older.t) return a;
	return a + (b - a) * (double)(t - older.t) / (double)(newer.t - older.t);
}

// that line averaged over the window that ends now: a steady hand moves the camera at its own speed, half a window late, and a
// frame that got two reports and the next that got three move it the same; at rest the average is the whole total again
static void
SmoothedTotal(int64_t now, double *out)
{
	if(smoothCount < 2 || smoothWindow <= 0){
		out[0] = smoothTotal[0];
		out[1] = smoothTotal[1];
		return;
	}
	int64_t from = now - smoothWindow;
	double acc[2] = { 0.0, 0.0 };
	int newest = (smoothHead + COOP_MOUSE_SMOOTH_RING - 1) % COOP_MOUSE_SMOOTH_RING;
	const MouseSmoothSample *b = &smoothRing[newest];
	int64_t end = now;
	for(int i = 1; i < smoothCount && end > from; i++){
		const MouseSmoothSample *a = &smoothRing[(newest + COOP_MOUSE_SMOOTH_RING - i) % COOP_MOUSE_SMOOTH_RING];
		int64_t lo = a->t > from ? a->t : from;
		if(end > lo){
			for(int k = 0; k < 2; k++)
				acc[k] += (SmoothedAt(*a, *b, lo, k) + SmoothedAt(*a, *b, end, k)) * 0.5 * (double)(end - lo);
			end = lo;
		}
		b = a;
	}
	if(end > from){	// before the oldest sample: it stood still
		acc[0] += b->x * (double)(end - from);
		acc[1] += b->y * (double)(end - from);
	}
	out[0] = acc[0] / (double)smoothWindow;
	out[1] = acc[1] / (double)smoothWindow;
}

// the game's read: the raw counts into the total, the smoothed share handed out
static int __cdecl
MouseReadSmooth(void *state)
{
	fineReady = false;
	int r = inputMouseRead(state);
	if(r < 0) return r;
	LONG *xy = (LONG *)state;
	smoothTotal[0] += xy[0];
	smoothTotal[1] += xy[1];
	if(!smoothMs){
		smoothHanded[0] = smoothHandedFine[0] = smoothTotal[0];
		smoothHanded[1] = smoothHandedFine[1] = smoothTotal[1];
		return r;
	}
	LARGE_INTEGER c;
	QueryPerformanceCounter(&c);
	MouseSmoothSample *s = &smoothRing[smoothHead];
	s->t = (int64_t)c.QuadPart;
	s->x = smoothTotal[0];
	s->y = smoothTotal[1];
	smoothHead = (smoothHead + 1) % COOP_MOUSE_SMOOTH_RING;
	if(smoothCount < COOP_MOUSE_SMOOTH_RING) smoothCount++;
	double avg[2];
	SmoothedTotal(s->t, avg);
	LONG dx = (LONG)(avg[0] - smoothHanded[0]);
	LONG dy = (LONG)(avg[1] - smoothHanded[1]);
	smoothHanded[0] += dx;
	smoothHanded[1] += dy;
	xy[0] = dx;
	xy[1] = dy;
	for(int k = 0; k < 2; k++){
		fineMove[k] = avg[k] - smoothHandedFine[k];
		smoothHandedFine[k] = avg[k];
	}
	fineReady = true;
	return r;
}

// CPad::UpdateMouse, then the exact share over the whole counts it made floats of, signed as it signed them (the invert options,
// only while the menu is shut)
static void __fastcall
MouseFine(void *pad, void *edx)
{
	fineReady = false;
	padUpdateMouse(pad, edx);
	if(!fineReady) return;
	fineReady = false;
	const bool *invert = (const bool *)ADDR_MousePointerStateHelper;
	bool menu = *(const bool *)ADDR_FrontEndMenuManager_m_bMenuActive;
	float *temp = (float *)ADDR_CPad_PCTempMouseControllerState_x;
	float *now = (float *)ADDR_CPad_NewMouseControllerState_x;
	for(int k = 0; k < 2; k++){
		float v = (float)fineMove[k];
		if(!menu && invert[k]) v = -v;
		temp[k] = now[k] = v;
	}
}

static void
MouseSmoothingSet(int ms)
{
	if(ms < 0) ms = 0;
	if(ms > 50) ms = 50;
	smoothMs = ms;
	smoothWindow = smoothQpf * ms / 1000;
	// the samples start over from here: ones from before an off spell hold an old total, and the first read after it handed the game
	// the whole difference (a jump of the cursor or camera, and back). What was not handed yet goes out with the next read.
	smoothHead = smoothCount = 0;
	smoothHandedFine[0] = smoothHanded[0];
	smoothHandedFine[1] = smoothHanded[1];
}

// ---- the menu's MOUSE SMOOTHING row (CO_SMS, each game's ui.cpp puts it on the GAME sub-menu): it applies at once
static const int smoothChoices[] = { 0, 8, 16, 24, 33 };	// milliseconds; 0 = off (16 the default: about a frame at 60 fps)

void
MouseSmoothingMenuNext(void)
{
	int at = 0;
	for(int i = 0; i < (int)ARRAY_SIZE(smoothChoices); i++) if(smoothChoices[i] == smoothMs) at = i;
	int ms = smoothChoices[(at + 1) % ARRAY_SIZE(smoothChoices)];
	MouseSmoothingSet(ms);
	char v[8];
	snprintf(v, sizeof(v), "%d", ms);
	CoopIniWrite("mouse", "smoothing", v);
	Log("[COOP] menu: settings: mouse smoothing %s", ms ? "on" : "off");
}

const char *
MouseSmoothingMenuText(void)
{
	if(!smoothMs) return "MOUSE SMOOTHING: OFF";
	static char txt[64];	// style-ok: function-static, the caller copies it
	snprintf(txt, sizeof(txt), "MOUSE SMOOTHING: %d MS", smoothMs);
	return txt;
}

// reads [mouse] smoothing and takes the call site (game.cpp); the hook goes in whatever the setting, so the menu can turn the
// smoothing on and off in play
void
GameMouseSmoothHook(void)
{
	char path[MAX_PATH];
	HMODULE self;
	if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		(LPCSTR)&GameMouseSmoothHook, &self)
		|| !GetModuleFileNameA(self, path, sizeof(path)))
		return;
	char *dot = strrchr(path, '.');
	if(!dot || dot + 5 > path + sizeof(path)) return;
	memcpy(dot, ".ini", 5);
	int ms = GetPrivateProfileIntA("mouse", "smoothing", COOP_MOUSE_SMOOTH_DEFAULT, path);
	MouseSmoothingSet(ms);
	LARGE_INTEGER f;
	if(!QueryPerformanceFrequency(&f) || !f.QuadPart) return;
	smoothQpf = (int64_t)f.QuadPart;
	smoothWindow = smoothQpf * smoothMs / 1000;
	patch::Begin("mouse smoothing");
	uintptr_t was = patch::Call(SITE_MouseReadSmooth_call, MouseReadSmooth);
	if(patch::End() && was){
		inputMouseRead = (int (__cdecl *)(void *))(void *)was;
		Log("[COOP] mouse smoothing %s: %d ms of movement spread over each read", ms ? "on" : "off", ms);
	}
	patch::Begin("mouse smoothing: fractions");
	was = patch::Call(SITE_MouseFine_call, MouseFine);
	if(patch::End() && was)
		padUpdateMouse = (void (__fastcall *)(void *, void *))(void *)was;
}
