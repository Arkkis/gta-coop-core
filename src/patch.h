// patch.h -- writing into the game's code: jumps, calls, bytes. Nothing here knows the game.
//
// Living beside other ASI mods (docs/PLAN-asi-compat.md): a call site another mod hooked is chained (its hook still runs, ours
// around it), a function entry another mod starts with a jump is chained the same way, and anything else another mod changed
// is left alone. What "changed" means comes from the exe file on disk: the bytes there are the original's.
//
// Features: the patches between Begin and End go in together or not at all. Each one is checked when it is asked for (the
// value it returns, a trampoline or the call's old target, is ready at once), and written at End only if every check of the
// feature passed; a failed one logs which site and why, and the feature is off. Outside a feature a patch is written at once.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "../shared/coop_types.h"	// TestEnv: nil in a release build (asi-build.sh release: no COOP_TESTHOOKS); a path, as the self-test builds patch.cpp alone

namespace patch {
// open a feature: `core` ones are what co-op cannot run without (the caller decides what a failed core means)
void Begin(const char *name, bool core = false);
// close it: true if its patches went in
bool End(void);
bool CoreFailed(void);	// a core feature's patches did not go in
const char *Changer(void);	// the mod whose change failed the last feature opened, by module name; "" when none is known

// Point the branch at `at` to `to`; returns where it led before (another mod's hook, if one sits there: ours then calls it),
// 0 if `at` is no branch. As injector's MakeCALL: `call rel32`, `jmp rel32`, `call [mem]` and `jmp [mem]` are taken (the
// pointer is read); a `jmp` that is the original's own stays a jmp, anything else becomes a call, a 6-byte form padded.
uintptr_t Call(uintptr_t at, const void *to);
// True if the bytes are the original's. Else the open feature fails as "already changed by <module>": for a patch that cannot
// run around another mod's (a vanilla-bug fix whose bytes SilentPatch or the like already changed).
bool Untouched(uintptr_t at, size_t len);
// Hook the function at `fn`: its first `len` bytes (whole instructions, >= 5, no relative operands) move to a trampoline that
// jumps back; returns the trampoline, which calls the original. An entry another mod made a jump (E9, FF 25, push/ret) is
// chained: the trampoline is that jump. 0 if the entry was changed in any other way.
void *Detour(uintptr_t fn, const void *to, size_t len);
// Hook the function at `fn` the way that leaves the most to other mods: when the original exe reaches it only through at most
// `most` `call`/`jmp rel32` sites and pointers in data (vtable slots), those are pointed at `to` and `fn` itself is returned
// (the entry stays the original's, for a mod hooking it after us); else, or when another mod already took one of those sites,
// it is `Detour(fn, to, len)`. A call from another mod's own code straight to `fn` is not seen in the first case.
void *Hook(uintptr_t fn, const void *to, size_t len, int most = 8);
// A call site we pointed at `to` early (in DllMain) that a mod loaded after us pointed elsewhere, its hook calling the original
// and not ours: point it at `to` again and return where it led (their hook: ours then calls it). 0 if it still leads to `to`.
uintptr_t Retake(uintptr_t at, const void *to);
// An entry of ours chained onto a mod whose hook takes itself out, calls the original and writes itself back on every call (ZMenu):
// that cuts ours out from the first call on. So our hook asks `Leads` before it calls what it hooked and, if true, calls `Again` after.
bool Leads(uintptr_t fn, const void *to);	// the entry is our jump to `to`
void Again(uintptr_t fn, const void *to);	// it is written again if it is not there any more
// Log every site we wrote whose bytes another mod changed since (one loaded after us); returns how many. Said once per site.
int Audit(void);
// Where a call to `fn` goes now: the hook when Hook took fn at its callers (the entry still being the original's, a call of ours
// to fn's address would skip the hook that an entry detour gave it), else fn. The game's engine thunks call through this.
uintptr_t Redirect(uintptr_t fn);
// Replace the function at `fn` with `to` (5-byte jmp at its entry); fails if another mod changed the entry (we would cut it off).
bool Jump(uintptr_t fn, const void *to);
// A call to `to` written over `len` bytes (the rest nops) that must read `was` (the original's bytes).
bool CallAt(uintptr_t at, const void *to, const char *was, size_t len);
// A pointer (a vtable slot) that must hold `was` becomes `to`.
bool Pointer(uintptr_t at, uintptr_t was, const void *to);

// Overwrite `len` bytes at `at`, unchecked and at once (data, or code no other mod is expected to touch).
void Bytes(uintptr_t at, const void *src, size_t len);
}
