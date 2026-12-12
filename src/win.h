#pragma once
// Windows helpers the crash watcher (crashwatch.cpp) and the update check (update.cpp) share: the settings file, a window's controls,
// one HTTP(S) request.
#include <windows.h>
#include <stddef.h>
#include <string>

// this DLL's settings file: coopvc.asi -> coopvc.ini
void WinIniPath(char *out, size_t size);
// UTF-8 to the wide text a window takes
std::wstring WinWide(const std::string &s);
// a child control of a window made by hand (an EDIT gets its sunken edge)
HWND WinControl(HWND parent, const wchar_t *kind, const wchar_t *text, DWORD style, int x, int y, int cx, int cy, int id, HFONT font);
// One request (redirects followed; http and https only); the body the server sent in `answer`, at most maxBytes (more is an error).
// False: no answer, `err` says why; true: an answer, whatever its `status`.
bool WinHttp(const char *method, const char *url, const wchar_t *headers, const std::string &body, int timeoutMs, size_t maxBytes,
	DWORD &status, std::string &answer, char *err, size_t errSize);
