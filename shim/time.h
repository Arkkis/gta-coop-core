// time.h -- the system's, plus clock_gettime(CLOCK_MONOTONIC) for the MSVC-ABI build (the shared transport reads its clock there).
#pragma once
#include_next <time.h>
#include <windows.h>

#define CLOCK_MONOTONIC 1
#define CLOCK_REALTIME 0	// one clock for both: a deadline is only ever compared with this same call (pthread_cond_timedwait)
inline int clock_gettime(int, struct timespec *ts)
{
	static LARGE_INTEGER freq;
	LARGE_INTEGER now;
	if(!freq.QuadPart) QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&now);
	ts->tv_sec = (time_t)(now.QuadPart / freq.QuadPart);
	ts->tv_nsec = (long)((now.QuadPart % freq.QuadPart) * 1000000000LL / freq.QuadPart);
	return 0;
}
