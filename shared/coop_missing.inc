// coop_missing.inc -- the stubs of missing.cpp both games have (included by each game directory's missing.cpp, after engine.h and
// game.h): the NOTBUILT logger, the help text fields, the screen capture's GL calls, the PS2 cheat entry.
#define NOTBUILT(name) do { static bool said; if(!said){ said = true; Log("not built: %s", name); } } while(0)

static uint8 helpFor; static uint32 helpSeq; static wchar helpRaw[256];
uint8 &CHud::m_HelpFor = helpFor; uint32 &CHud::m_HelpSeq = helpSeq; wchar (&CHud::m_HelpMessageRaw)[256] = helpRaw;
// the test capture reads the frame with OpenGL: this game draws with Direct3D 8, so a capture is black until it reads that
static void __stdcall NoReadPixels(int, int, int, int, unsigned, unsigned, void *) { NOTBUILT("screen capture (glReadPixels)"); }
extern "C" void (__stdcall *glad_glReadPixels)(int, int, int, int, unsigned, unsigned, void *) = NoReadPixels;
static void __stdcall NoGetIntegerv(unsigned, int *v) { if(v) v[0] = v[1] = v[2] = v[3] = 0; }
static void __stdcall NoReadBuffer(unsigned) {}
extern "C" void (__stdcall *glad_glGetIntegerv)(unsigned, int *) = NoGetIntegerv;
extern "C" void (__stdcall *glad_glReadBuffer)(unsigned) = NoReadBuffer;
void CPad::AddToCheatString(char) { NOTBUILT("controller cheat entry (CPad::AddToCheatString, PS2 only)"); }
