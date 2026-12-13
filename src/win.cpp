// win.cpp -- the Windows helpers of win.h
#include <winsock2.h>	// before windows.h
#include <windows.h>
#include <winhttp.h>	// before coop_os.h, which takes away the `far` its FAR stands for
#include <stdio.h>
#include <string.h>
#include "win.h"

#define WIN_HTTP_AGENT L"gta-coop-mod/1"	// GitHub's API answers no request without one

extern "C" IMAGE_DOS_HEADER __ImageBase;

void
WinIniPath(char *out, size_t size)
{
	GetModuleFileNameA((HMODULE)&__ImageBase, out, (DWORD)size);
	char *dot = strrchr(out, '.');
	if(dot) snprintf(dot, size - (size_t)(dot - out), ".ini");
}

std::wstring
WinWide(const std::string &s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}

HWND
WinControl(HWND parent, const wchar_t *kind, const wchar_t *text, DWORD style, int x, int y, int cx, int cy, int id, HFONT font)
{
	HWND h = CreateWindowExW(!wcscmp(kind, L"EDIT") ? WS_EX_CLIENTEDGE : 0, kind, text, WS_CHILD | WS_VISIBLE | style, x, y, cx, cy, parent,
		(HMENU)(INT_PTR)id, (HINSTANCE)&__ImageBase, nullptr);
	SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
	return h;
}

// the answer's body, at most maxBytes
static bool
ReadBody(HINTERNET r, size_t maxBytes, std::string &answer, char *err, size_t errSize)
{
	char buf[16384];
	for(;;){
		DWORD got = 0;
		if(!WinHttpReadData(r, buf, sizeof(buf), &got)){
			snprintf(err, errSize, "the answer broke off (error %lu)", (unsigned long)GetLastError());
			return false;
		}
		if(!got) return true;
		if(answer.size() + got > maxBytes){
			snprintf(err, errSize, "the answer is bigger than %lu bytes", (unsigned long)maxBytes);
			return false;
		}
		answer.append(buf, got);
	}
}

bool
WinHttp(const char *method, const char *url, const wchar_t *headers, const std::string &body, int timeoutMs, size_t maxBytes,
	DWORD &status, std::string &answer, char *err, size_t errSize)
{
	status = 0;
	answer.clear();
	wchar_t wurl[2048], host[256], path[2048], extra[1024], wmethod[16];
	snprintf(err, errSize, "the address %s is not a web address", url);
	if(!MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 2048) || !MultiByteToWideChar(CP_UTF8, 0, method, -1, wmethod, 16)) return false;
	URL_COMPONENTS u = {};
	u.dwStructSize = sizeof(u);
	u.lpszHostName = host;
	u.dwHostNameLength = 256;
	u.lpszUrlPath = path;
	u.dwUrlPathLength = 2048;
	u.lpszExtraInfo = extra;	// the query: the path alone lost "?per_page=30"
	u.dwExtraInfoLength = 1024;
	if(!WinHttpCrackUrl(wurl, 0, 0, &u) || (u.nScheme != INTERNET_SCHEME_HTTP && u.nScheme != INTERNET_SCHEME_HTTPS)) return false;
	std::wstring target = std::wstring(path) + extra;
	bool ok = false;
	HINTERNET s = WinHttpOpen(WIN_HTTP_AGENT, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if(s){	// TLS 1.2 by name: Windows 7's WinHTTP offers only TLS 1.0 unless asked, and GitHub takes 1.2 and up
		DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
		WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof(tls));
	}
	HINTERNET c = s ? WinHttpConnect(s, host, u.nPort, 0) : nullptr;
	HINTERNET r = c ? WinHttpOpenRequest(c, wmethod, target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
	if(!r) snprintf(err, errSize, "no connection (error %lu)", (unsigned long)GetLastError());
	else{
		WinHttpSetTimeouts(r, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
		if(WinHttpSendRequest(r, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1 : 0,
			body.empty() ? WINHTTP_NO_REQUEST_DATA : (void*)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0)
			&& WinHttpReceiveResponse(r, nullptr)){
			DWORD len = sizeof(status);
			WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
				WINHTTP_NO_HEADER_INDEX);
			ok = ReadBody(r, maxBytes, answer, err, errSize);
		}else snprintf(err, errSize, "no answer from the server (error %lu)", (unsigned long)GetLastError());
	}
	if(r) WinHttpCloseHandle(r);
	if(c) WinHttpCloseHandle(c);
	if(s) WinHttpCloseHandle(s);
	return ok;
}

// the shared coop_natlink.cpp's HTTP (shared/coop_contract.h): the signal server's poll and post
bool
CoopHttpRequest(const char *method, const char *url, const char *body, int timeoutMs, int *status, char *answer, int answerSize)
{
	DWORD code = 0;
	std::string got;
	char err[160];
	bool ok = WinHttp(method, url, body ? L"Content-Type: text/plain\r\n" : nullptr, body ? body : "", timeoutMs,
		(size_t)(answerSize > 1 ? answerSize - 1 : 0), code, got, err, sizeof(err));
	*status = (int)code;
	snprintf(answer, answerSize, "%s", got.c_str());
	return ok;
}
