// textguard.h -- a text with an unclosed ~code~ on its way to the game's font.
//
// The font functions of GTA III and Vice City look for the closing '~' of a code past the end of the text and on through memory: mostly
// they meet one, but a mod that replaces them (the Chinese translation, wm_lcchs.asi) ran off the end of the stack. So the text is looked
// through before it gets there, and where a '~' has no partner a copy is drawn that has a space in its place. Any other text goes on as it
// is. The guard goes in after the other mods' hooks, in front of them.
//
// It also remembers the last text drawn for the crash log. What co-op draws itself (chat, name tags, the status panel, the menu's name
// row) can hold a player's name or an invite code: of that only the length is kept.
#pragma once
#include <stdint.h>
#include <stddef.h>

struct TextGuardSites {
	uintptr_t printString;	// CFont::PrintString(float x, float y, wchar *text)
	size_t printLen;	// its first whole instructions (patch::Detour)
	uintptr_t stringWidth;	// CFont::GetStringWidth(wchar *text, bool whole)
	size_t widthLen;
};
void TextGuardHooks(const TextGuardSites &sites);

// For as long as it lives `text` is one the font can read. Inside another one it does nothing: the outer one's text is clean.
class TextGuard {
public:
	TextGuard(uint16_t *&text, const char *function, const void *caller);
	~TextGuard();
	TextGuard(const TextGuard &) = delete;
	TextGuard &operator=(const TextGuard &) = delete;
};

// the last text, for the crash log: "last text ..." in `out`, at most `size`; false when none was drawn
bool TextGuardLast(char *out, size_t size);
bool TextGuardInside(void);	// the font is at work on a text, on the game's thread
