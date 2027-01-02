// game.h -- the line between the core (core/src: loading, patching, the log, test switches, the link) and one game's directory
// (the game repo's iii/ or vc/). The core knows no address, no engine class and no game name: everything below the
// "a game defines" line is one game's, and a new game is a new directory defining the same things.
#pragma once
#include <stdint.h>

// ---- the core gives
void Log(const char *fmt, ...);
// every other module in the process (other mods, wrappers), for crash and compatibility reports: the ones there now, then each as it loads
void LogModulesStart(void);
void LogModulesEnd(void);	// once, at the first menu frame: any not named yet, how many there are; no more are named after it
void CoreFrame(void);	// once per game frame, from the game's frame hook
void CoreBeat(void);	// once per turn of the main loop, menus too (the game's timer update): the hang watch's heartbeat
// each game frame, from the game's frame: a co-op session is on (hosting, joining or linked), so the game runs on while its window is in
// the background (the exe's main loop would stop, and the link with it)
void CoreKeepRunning(bool on);
bool CoreInBackground(void);	// a session is on and another program's window has the focus: the player's keys are not for the game
// after the hooks are placed: the test thread (focus, movies, COOP_WHERE)
bool AfterCall(unsigned long r);	// core.cpp: a return address, the bytes before it are a call
void CoreTestStart(void);
// mouse.cpp: the smoothing's hooks (off until a game asks), its menu row's pick and text
void GameMouseSmoothHook(void);
void MouseSmoothingMenuNext(void);
const char *MouseSmoothingMenuText(void);
// the CO-OP menu page's texts (CO_MENU, CO_HOST, CO_ONLN, CO_JOIN, CO_DISC, CO_BUG) for the game's text lookup, nil for any other key
const unsigned short *CoreMenuText(const char *key);
// each front-end frame, from the game's FrontendIdle hook after the original: the module log and the CO-OP page's hooks at the first,
// then the tests' starts from the menu (COOP_MENUSTART, COOP_AUTOSTART)
void CoreMenuFrame(void);
// which of the game's pools (gameInfo.pools) an address is in (" name[slot]+off free|used"), 0 chars if none: the crash log's
int CoreDescribePointer(unsigned long addr, char *out);
// the co-op HUD's scale at this screen size (coreui.cpp): 1, 1 in the plain exe; beside the widescreen fix its 4:3 proportions and HUD scale
float CoreHudScaleX(int screenWidth, int screenHeight);
float CoreHudScaleY(int screenWidth, int screenHeight);

// ---- a game defines
// one of the game's pools, for the crash log: the address of the pool's pointer, a slot's size
struct GamePool {
	const char *name;
	unsigned long at, size;
};
struct GameInfo {
	const char *name;	// "GTA III"
	int *state;	// the main loop's state variable
	int *foreground;	// the "app has the focus" flag the main loop waits on
	int movieStates[2];	// states that play a movie until a key: the test start moves on from them
	uintptr_t codeFrom, codeTo;	// the exe's code, for return addresses in COOP_WHERE
	uintptr_t entryPoints[3];	// the PE header's entry point (from the image base) of 1.0, 1.1 and Steam: the build is the index + 1
	const GamePool *pools;	// the pools the crash log names a register's place in
	int numPools;
	const char *widescreenFix;	// ThirteenAG's widescreen fix for this game, by module name: the co-op HUD line follows its HUD scale
	const char *fusionFix;	// the same fix under its later name, nil where there is none
	// what the player is told when co-op is off (coopoff.cpp); all may be nil
	const char *build;	// the exe build this plugin is for; nil: 1.0
	const char *downgradePage;	// a page that says how to get that build
	const char *otherBuild;	// a build that a second plugin of the mod is for, nil where there is one plugin only
	const char *otherZip;	// the download with both, without "-<version>.zip"
	const char *otherDll;	// that plugin's file
};
extern const GameInfo gameInfo;
bool GameHooks(int build);	// place this game's hooks (build 1 = 1.0, 2 = 1.1, 3 = Steam); false: nothing placed
const float *GamePlayerPos(void);	// the local player's position, nil before there is one
// the CO-OP menu page (ui.cpp): its hooks, placed at the first front-end frame; a test's pick through it (step 0 opens, 1 picks; false:
// the page cannot, the start goes through GameMenuCoopStart)
void GameMenuPageHooks(void);
bool GameMenuPageTest(int mode, int step);
void GameMenuCoopStart(int mode);	// CCoop::MenuStart: 1 host, 2 host online, 3 join
void GameMenuNewGame(void);	// as menu > New Game
