// pthread.h -- the few pthread calls the shared co-op files use, on Win32, for the MSVC-ABI build (it has no pthreads).
#pragma once
#include <windows.h>
#include <process.h>
#include <time.h>

typedef HANDLE pthread_t;
typedef SRWLOCK pthread_mutex_t;
#define PTHREAD_MUTEX_INITIALIZER SRWLOCK_INIT

inline int pthread_mutex_lock(pthread_mutex_t *m) { AcquireSRWLockExclusive(m); return 0; }
inline int pthread_mutex_unlock(pthread_mutex_t *m) { ReleaseSRWLockExclusive(m); return 0; }

struct PthreadStart { void *(*fn)(void*); void *arg; };
inline unsigned __stdcall PthreadRun(void *p)
{
	PthreadStart s = *(PthreadStart*)p;
	delete (PthreadStart*)p;
	s.fn(s.arg);
	return 0;
}
inline int pthread_create(pthread_t *t, const void*, void *(*fn)(void*), void *arg)
{
	PthreadStart *s = new PthreadStart{ fn, arg };
	*t = (HANDLE)_beginthreadex(nullptr, 0, PthreadRun, s, 0, nullptr);
	if(!*t){ delete s; return 1; }
	return 0;
}
inline int pthread_join(pthread_t t, void**) { WaitForSingleObject(t, INFINITE); CloseHandle(t); return 0; }
inline int pthread_detach(pthread_t t) { CloseHandle(t); return 0; }

typedef CONDITION_VARIABLE pthread_cond_t;
#define PTHREAD_COND_INITIALIZER CONDITION_VARIABLE_INIT
inline int pthread_cond_signal(pthread_cond_t *c) { WakeConditionVariable(c); return 0; }
inline int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *until)	// until: from clock_gettime (time.h shim)
{
	struct timespec now; clock_gettime(CLOCK_REALTIME, &now);
	long long ms = (long long)(until->tv_sec - now.tv_sec) * 1000 + (until->tv_nsec - now.tv_nsec) / 1000000;
	if(ms <= 0) return 138;	// ETIMEDOUT
	return SleepConditionVariableSRW(c, m, (DWORD)ms, 0) ? 0 : 138;
}
