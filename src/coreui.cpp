// coreui.cpp -- what a player sees and types that both games do the same way: the clipboard for the join box, the HUD's scale beside
// the widescreen fix. No address and no engine class here (game.h): the game gives the screen's size and the fix's name.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game.h"

// ctrl+V in the join address box
const char *CoopClipboard(void)
{
	static char buf[256];
	buf[0] = 0;
	if(OpenClipboard(nullptr)){
		if(HANDLE h = GetClipboardData(CF_TEXT)) if(const char *s = (const char *)GlobalLock(h)){
			strncpy(buf, s, sizeof(buf) - 1);
			GlobalUnlock(h);
		}
		CloseClipboard();
	}
	return buf;
}

// the host's invite code onto the clipboard (Ctrl+C on the hosting screen)
bool
CoopClipboardSet(const char *text)
{
	size_t len = strlen(text) + 1;
	HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, len);
	if(!mem) return false;
	if(char *p = (char *)GlobalLock(mem)){
		memcpy(p, text, len);
		GlobalUnlock(mem);
	}
	bool ok = false;
	if(OpenClipboard(nullptr)){
		EmptyClipboard();
		ok = SetClipboardData(CF_TEXT, mem) != nullptr;
		CloseClipboard();
	}
	if(!ok) GlobalFree(mem);
	return ok;
}

// The widescreen fix (ThirteenAG's, gameInfo.widescreenFix: GTA3.WidescreenFix.asi and so on; gameInfo.fusionFix: GTA3.FusionFix.asi) draws
// the HUD in 4:3 proportions at any aspect, sized by HudWidthScale/HudHeightScale (0.8 its default, the exe's own size) of its .ini, of
// the Fusion Fix's .cfg (written the same way): the co-op line follows it, or it stretched across the width.
static float hudX = 0, hudY = 1;
static int hudW, hudH;
static void
HudScale(int width, int height)
{
	if(hudX && width == hudW && height == hudH) return;
	hudW = width;
	hudH = height;
	hudX = 1;
	hudY = 1;
	HMODULE fusion = gameInfo.fusionFix ? GetModuleHandleA(gameInfo.fusionFix) : nullptr;
	HMODULE m = fusion ? fusion : GetModuleHandleA(gameInfo.widescreenFix);
	if(!m || hudW <= 0 || hudH <= 0) return;
	char path[MAX_PATH], v[32];
	DWORD n = GetModuleFileNameA(m, path, sizeof(path));
	float w = 0.8f, h = 0.8f;
	if(n > 4 && n < sizeof(path)){
		snprintf(path + n - 4, 5, "%s", fusion ? ".cfg" : ".ini");
		GetPrivateProfileStringA("MAIN", "HudWidthScale", "0.8", v, sizeof(v), path);
		w = (float)atof(v);
		GetPrivateProfileStringA("MAIN", "HudHeightScale", "0.8", v, sizeof(v), path);
		h = (float)atof(v);
		if(w <= 0) w = 0.8f;
		if(h <= 0) h = 0.8f;
	}
	hudX = (4.0f/3.0f) / ((float)hudW / hudH) * w / 0.8f;
	hudY = h / 0.8f;
	printf("[COOP] HUD beside the widescreen fix: x %.3f y %.3f (%dx%d, HudWidthScale %.2f HudHeightScale %.2f)\n",
		hudX, hudY, hudW, hudH, w, h);
}
float
CoreHudScaleX(int width, int height)
{
	HudScale(width, height);
	return hudX;
}
float
CoreHudScaleY(int width, int height)
{
	HudScale(width, height);
	return hudY;
}
