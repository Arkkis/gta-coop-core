// prefix.h -- force-included in every shared co-op file of the MSVC-ABI build. coop_os.h undefines `near` and `far` (the co-op
// code has variables of those names) and the Windows SDK headers included after it still say FAR and NEAR: they are made empty here.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0601
#define _CRT_SECURE_NO_WARNINGS
#include <winsock2.h>
#include <ws2tcpip.h>
#undef FAR
#undef NEAR
#define FAR
#define NEAR

// the shared files are written for POSIX and MinGW: the names MSVC spells otherwise
#undef GetObject
#define _USE_MATH_DEFINES
#include <math.h>
#include <stdio.h>
#include <io.h>
#include <process.h>
#ifndef F_OK
#define F_OK 0
#endif
#define access _access
#define popen _popen
#define pclose _pclose
#define dup2 _dup2
#define fileno _fileno
#define strcasecmp _stricmp
#define strncasecmp _strnicmp

// the VC pillion's crosshair (shared/vc/coop_game.h; asi/vc/sync.cpp draws it and frames its own camera so the rider sits below it): near the middle
#define COOP_PILLION_CHAIR_X 0.5f
#define COOP_PILLION_CHAIR_Y 0.45f
