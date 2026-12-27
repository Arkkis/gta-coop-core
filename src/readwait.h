// readwait.h -- the waiting for a file read, for games whose reader thread can finish a read without waking the thread that waits for it.
//
// The game's record of a read channel holds the sectors still to come and a byte that says someone waits. The waiter tests the first and
// then sets the second; the reader clears the first and then tests the second. A finish between the waiter's two steps wakes nobody and the
// game stands still for good. One lock round each side's two steps closes the gap; nothing sleeps or reads while it is held.
#pragma once

// before the first patch that leads to the stubs
void ReadWaitInit(void);
// For the reader's `left = 0; if(waits) wake`, over the store and the test, ebx the channel: does all of it and returns with the zero flag
// set, so that the game's own `je` passes over its wake-up.
void ReadDoneStub(void);
// For the waiter's `waits = 1; sleep`, over all of it, ebx the channel: sleeps only if the read is still not done.
void ReadWaitStub(void);
