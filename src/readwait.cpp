// readwait.cpp -- the lock round the game's wait for a file read (readwait.h)
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include "readwait.h"

// the game's record of one read channel, as far as the wait goes
struct ReadChannel {
	int32_t sector;
	volatile int32_t left;	// sectors still to come; 0: done
	void *buffer;
	uint8_t pad;
	volatile uint8_t waits;	// someone sleeps on `done`; set and cleared under `lock` (a new read also clears it, when nobody can sleep on it)
	uint8_t busy;	// the reader has it in hand
	uint8_t pad2;
	int32_t status;
	HANDLE done;
};
static_assert(offsetof(ReadChannel, left) == 0x4, "ReadChannel::left");
static_assert(offsetof(ReadChannel, waits) == 0xD, "ReadChannel::waits");
static_assert(offsetof(ReadChannel, done) == 0x14, "ReadChannel::done");

static CRITICAL_SECTION lock;	// the innermost one: only a ReleaseSemaphore happens under it

void
ReadWaitInit(void)
{
	InitializeCriticalSection(&lock);
}

// `left` is cleared under the lock too: a waiter that passed on seeing 0 may start and wait for a new read at once, and its mark would
// then draw a wake-up from this one that a later wait takes for its own.
static void __cdecl
ReadDone(ReadChannel *channel)
{
	EnterCriticalSection(&lock);
	channel->left = 0;
	if(channel->waits){
		channel->waits = 0;
		ReleaseSemaphore(channel->done, 1, nullptr);
	}
	LeaveCriticalSection(&lock);
}

static void __cdecl
ReadWait(ReadChannel *channel)
{
	EnterCriticalSection(&lock);
	bool sleep = channel->left != 0;
	if(sleep) channel->waits = 1;
	LeaveCriticalSection(&lock);
	if(sleep) WaitForSingleObject(channel->done, INFINITE);
}

__declspec(naked) void
ReadDoneStub(void)
{
	__asm {
		push ebx
		call ReadDone
		add esp, 4
		cmp eax, eax
		ret
	}
}

__declspec(naked) void
ReadWaitStub(void)
{
	__asm {
		push ebx
		call ReadWait
		add esp, 4
		ret
	}
}
