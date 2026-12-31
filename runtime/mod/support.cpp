// The guest side of the mod's features: the part of the mod's core (hooks, log, settings, virtual files) and of the C library that they
// use, on top of a few host functions (runtime/src/overhaul.cpp). Compiled for x86 and translated together with the game.
#include <cstdarg>
#include <functional>
#include <mutex>
#include <new>
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "game/challenges.h"
#include "game/game.h"
#include "game/battle_memory.h"
#include "game/battle_sound.h"
#include "game/full_stats.h"
#include "game/movesets.h"
#include "game/music_menu.h"
#include "game/mythic_weapons.h"
#include "game/officer_texts.h"
#include "game/ps2content.h"
#include "game/slot42.h"
#include "game/slot42_voice.h"
#include "gfx/aura_glow.h"
#include "gfx/scene_msaa.h"

extern "C" {
#define HOST(r) __declspec(dllimport) r __stdcall
HOST(void) ModPatch(void* at, const void* data, uint32_t size);
HOST(void) ModDetour(void* target, void* detour, void* trampoline, const char* name);
HOST(void) ModLog(const char* text);
HOST(void) ModToast(const char* text);
HOST(uint32_t) ModFormat(void* out, uint32_t room, const void* format, va_list args, uint32_t wide);
HOST(uint32_t) ModSetting(const char* name, uint32_t normal);
HOST(int) ModVirtual(const wchar_t* path);
HOST(uint32_t) ModVirtualRange(int id, uint32_t* offset, uint32_t* size);
HOST(uint32_t) ModVirtualPlaced();
HOST(void) ModWhenOpened(void (*call)());
HOST(void*) ModAlloc(uint32_t size);
HOST(void) ModFree(void* p);
HOST(void) ModLock(void* lock);
HOST(void) ModUnlock(void* lock);
HOST(void) ModFail(const char* what);
extern uint8_t ovl_trampolines[], ovl_stubs[];
}
__asm__(".section .text$zz,\"xr\"\n.globl _ovl_trampolines\n.balign 16\n_ovl_trampolines:\n.space 4096,0xCC\n.globl _ovl_stubs\n_ovl_stubs:\n.space 16384,0xCC\n.text");

// ---- the mod's core
namespace dw6 {
namespace hooks {
bool Init() { return true; }
void Shutdown() {}
bool Detour(void* target, void* detour, void** original, const char* name) {
  static uint32_t n = 0; uint8_t* t = ovl_trampolines + 32 * n++; ModDetour(target, detour, t, name); if (original) *original = t; return true;
}
bool WriteMemory(void* at, const void* data, size_t size) { ModPatch(at, data, size); return true; }
bool Matches(uintptr_t at, const uint8_t* want, size_t size) { return !std::memcmp(reinterpret_cast<const void*>(at), want, size); }
}  // namespace hooks
namespace log {
void Write(const char* format, ...) { char s[1024]; va_list a; va_start(a, format); ModFormat(s, sizeof s, format, a, 0); va_end(a); ModLog(s); }
}  // namespace log
namespace overlay {
void Toast(const char* format, ...) { char s[512]; va_list a; va_start(a, format); ModFormat(s, sizeof s, format, a, 0); va_end(a); ModToast(s); }
}  // namespace overlay
namespace pacing { void AddExtraReport(void (*)(double)) {} }
namespace config {
DW6OV_Settings g_settings;
const std::wstring& GameDir() { static const std::wstring dir = L"C:\\DW6\\"; return dir; }
DW6OV_Settings& Get() { return g_settings; }
void Changed() { ++g_settings.generation; }
void Live() {                               // can change at any time (OvlSettings)
  auto& s = g_settings; s.renbu_aura = ModSetting("renbu_aura", 1); s.evolved_aura = ModSetting("evolved_aura", 1); s.transform = ModSetting("transform", 0);
  s.challenges = ModSetting("challenges", 0); s.renbu_mode = ModSetting("renbu_hold", 1); s.musou_glow = ModSetting("musou_glow", 0); s.tome_aura = ModSetting("tome_aura", 1);
}
void Load() {                               // what changes the program's code is fixed; the rest comes from dw6-nx.ini
  auto& s = g_settings; s.struct_size = sizeof s;
  s.ps2_content = 3; s.ps2_maps = 2; s.ps2_roster = 1; s.extra_outfits = 1; s.music_menu = 1;
  s.menghuo = s.orochi = s.jiangwei = s.daqiao = s.orochix = s.daji = s.kiyomori = s.wukong = s.tadakatsu = s.keiji = 1;
  Live(); s.outfit_unlock = ModSetting("outfit_unlock", 1);
  s.transform = 3; s.keep_life_bars = 1; s.fog_scale = s.draw_distance = s.render_scale = s.shadow_scale = s.fov_scale = 1;
}
}  // namespace config
namespace game {
bool IsSupportedBuild() { return true; }
int RegisterVirtualFile(const std::wstring& path) { return ModVirtual(path.c_str()); }
bool VirtualFileRange(int id, uint32_t* offset, uint32_t* size) { return ModVirtualRange(id, offset, size); }
bool VirtualFilesPlaced() { return ModVirtualPlaced(); }
void OnArchiveOpened(void (*call)()) { ModWhenOpened(call); }
template <class T> static T Rd(uintptr_t a) { return *reinterpret_cast<const volatile T*>(a); }
int BattleScreenState(int* menu_mode) {     // controls.cpp of the mod
  uintptr_t m = Rd<uintptr_t>(0x75C408), scene = m ? Rd<uintptr_t>(m + 0x30) : 0; int sub = scene && Rd<uint32_t>(scene) == 0x7175A4 ? Rd<int>(scene + 0x10) : -1, mode = -1;
  if (uintptr_t c = sub == 1 || sub == 2 ? Rd<uintptr_t>(0x75C5EC) : 0) mode = Rd<int>(c + 0xC);
  if (menu_mode) *menu_mode = mode;
  return sub;
}
}  // namespace game
}  // namespace dw6

// ---- what the energy flames (gfx/aura_glow.cpp) use of the mod's device code
namespace dw6::gfx {
long SetSamplerStateDirect(IDirect3DDevice9* dev, unsigned long sampler, unsigned long type, unsigned long value) { return dev->SetSamplerState(sampler, (D3DSAMPLERSTATETYPE)type, value); }
namespace scene_msaa {
constexpr uintptr_t kDevice = 0x0075C650;
static void __declspec(naked) __fastcall ApplyTargets(uintptr_t) { __asm { mov eax, ecx
 mov edx, 0x006251B0
 jmp edx } }
bool SyncEngine() {                         // the game collects draws and changes of the target: out with them
  const uintptr_t k = *(const uintptr_t*)kDevice; if (!k || !*(const uint8_t*)(k + 0x92) || *(const uint8_t*)(k + 0xB4)) return false;
  if (*(const uint32_t*)(k + 0xC0)) ((void(__fastcall*)(uintptr_t))0x00627CE0)(k);
  if (*(const uint8_t*)(k + 0x91)) ApplyTargets(k);
  return true;
}
IDirect3DDevice9* EngineDevice() { const uintptr_t k = *(const uintptr_t*)kDevice; return k ? *(IDirect3DDevice9* const*)(k + 0xF8) : nullptr; }
bool EngineIsKnown() { return true; }
}  // namespace scene_msaa
namespace aura_glow { void Install(); extern int g_player; }
}  // namespace dw6::gfx

// ---- entry points for the runtime; the order of the features is the one of the mod's DllMain
typedef void (*Ctor)();
extern "C" Ctor __CTOR_LIST__[];
// The game turns DYNAMIC LIGHTING off and locks its row while ANTI-ALIASING is on, because Direct3D 9 cannot smooth the pictures its lighting is
// made from. This program can (the scene itself is multisampled, not the screen), so both may be on: seven "jne" become "jmp".
static void InstallFreeLighting() {
  for (uintptr_t at : {0x5C5011u, 0x5C5718u, 0x5C668Fu, 0x5C6737u, 0x5C67F0u, 0x5C69F8u, 0x5C6B7Bu}) { const uint8_t jmp = 0xEB; ModPatch(reinterpret_cast<void*>(at), &jmp, 1); }
}
extern "C" __declspec(dllexport) void __cdecl OvlInit() {
  Ctor* p = __CTOR_LIST__ + 1; while (*p) ++p;
  while (--p > __CTOR_LIST__) (*p)();
  using namespace dw6::game; dw6::config::Load();
  InstallRenbuAura(); InstallRenbuMusou(); InstallPs2Roster(); InstallPs2WeaponNames(); InstallMovesets(); InstallVoiceBank(); InstallPs2Maps(2); InstallPs2Battles(2); InstallPs2Content(); InstallSlot42(); InstallOfficerTexts();
  InstallMovesetSounds(InstallSetSounds); InstallBattleSound(); InstallPs2Hits(3); InstallExtraOutfits(); InstallEvolvedAura(); InstallKingHorses(); InstallMythicWeapons(); InstallChallenges(); InstallMusicMenu();
  InstallTestOrochi(); InstallFreeLighting(); InstallEngineFixes(); InstallBattleMemory(); dw6::gfx::aura_glow::Install(); dw6::config::Live();
}
extern "C" __declspec(dllexport) void __cdecl OvlFrame() {
  dw6::game::ChallengesFrame(dw6::game::BattleScreenState(nullptr));
  if (IDirect3DDevice9* dev = dw6::gfx::scene_msaa::EngineDevice()) dw6::gfx::aura_glow::OnPresent(dev);
}
extern "C" __declspec(dllexport) void __cdecl OvlSettings() { dw6::config::Live(); }
extern "C" __declspec(dllexport) int* __cdecl OvlGlow() { return &dw6::gfx::aura_glow::g_player; }   // 0 or above: the draw that was just made belongs to a body with flames
extern "C" __declspec(dllexport) void __cdecl OvlRepeat(IDirect3DDevice9* dev, uint32_t type, int base, uint32_t min, uint32_t num, uint32_t start, uint32_t count) { dw6::gfx::aura_glow::RepeatDraw(dev, (D3DPRIMITIVETYPE)type, base, min, num, start, count); }

// ---- C++ library
void* operator new(size_t n) { return ModAlloc(n); }
void* operator new[](size_t n) { return ModAlloc(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return ModAlloc(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return ModAlloc(n); }
void operator delete(void* p) noexcept { ModFree(p); }
void operator delete[](void* p) noexcept { ModFree(p); }
void operator delete(void* p, size_t) noexcept { ModFree(p); }
void operator delete[](void* p, size_t) noexcept { ModFree(p); }
namespace std {
const nothrow_t nothrow{};
#define THROW(name, ...) void name(__VA_ARGS__) { ModFail(#name); for (;;) {} }
THROW(__throw_invalid_argument, const char*) THROW(__throw_length_error, const char*) THROW(__throw_logic_error, const char*) THROW(__throw_out_of_range, const char*) THROW(__throw_out_of_range_fmt, const char*, ...)
THROW(__throw_system_error, int) THROW(__throw_bad_alloc) THROW(__throw_bad_array_new_length) THROW(__throw_bad_function_call)
}  // namespace std

template class std::basic_string<char>;
template class std::basic_string<wchar_t>;

// ---- C library
extern "C" {
void* __cdecl memcpy(void* d, const void* s, size_t n) { void* r = d; __asm { mov edi, d
 mov esi, s
 mov ecx, n
 rep movsb } return r; }
void* __cdecl memmove(void* d, const void* s, size_t n) {
  if ((uintptr_t)d - (uintptr_t)s >= n) return memcpy(d, s, n);
  for (volatile char* q = (char*)d; n--;) q[n] = ((const char*)s)[n];
  return d;
}
void* __cdecl memset(void* d, int v, size_t n) { void* r = d; __asm { mov edi, d
 mov eax, v
 mov ecx, n
 rep stosb } return r; }
int __cdecl memcmp(const void* a, const void* b, size_t n) { auto *x = (const uint8_t*)a, *y = (const uint8_t*)b; for (; n; --n, ++x, ++y) if (*x != *y) return *x < *y ? -1 : 1; return 0; }
void* __cdecl ovl_memchr(const void*, int, size_t) __asm__("_memchr");
void* __cdecl ovl_memchr(const void* a, int c, size_t n) { auto* x = (const uint8_t*)a; for (; n; --n, ++x) if (*x == (uint8_t)c) return (void*)x; return nullptr; }
size_t __cdecl strlen(const char* s) { const volatile char* p = s; while (*p) ++p; return p - s; }
size_t __cdecl strnlen(const char* s, size_t n) { size_t k = 0; while (k < n && ((const volatile char*)s)[k]) ++k; return k; }
int __cdecl strncmp(const char* a, const char* b, size_t n) { for (; n; --n, ++a, ++b) if (*a != *b || !*a) return (int)(uint8_t)*a - (uint8_t)*b; return 0; }
int __cdecl strcmp(const char* a, const char* b) { return strncmp(a, b, ~0u); }
static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int __cdecl _strnicmp(const char* a, const char* b, size_t n) { for (; n; --n, ++a, ++b) if (low((uint8_t)*a) != low((uint8_t)*b) || !*a) return low((uint8_t)*a) - low((uint8_t)*b); return 0; }
int __cdecl _stricmp(const char* a, const char* b) { return _strnicmp(a, b, ~0u); }
errno_t __cdecl strcat_s(char* d, size_t room, const char* s) { size_t k = strlen(d); while (*s && k + 1 < room) d[k++] = *s++; d[k] = 0; return *s; }
size_t __cdecl wcslen(const wchar_t* s) { const volatile wchar_t* p = s; while (*p) ++p; return p - s; }
int __cdecl wcsncmp(const wchar_t* a, const wchar_t* b, size_t n) { for (; n; --n, ++a, ++b) if (*a != *b || !*a) return (int)*a - *b; return 0; }
int __cdecl wcscmp(const wchar_t* a, const wchar_t* b) { return wcsncmp(a, b, ~0u); }
wchar_t* __cdecl ovl_wcsrchr(const wchar_t*, wchar_t) __asm__("_wcsrchr");
wchar_t* __cdecl ovl_wcsrchr(const wchar_t* s, wchar_t c) { const wchar_t* r = nullptr; do if (*s == c) r = s; while (*s++); return (wchar_t*)r; }
wint_t __cdecl towlower(wint_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
unsigned long __cdecl strtoul(const char* s, char** end, int base) {
  while (*s == ' ' || *s == '\t') ++s;
  bool neg = *s == '-'; if (*s == '-' || *s == '+') ++s;
  if ((base == 0 || base == 16) && s[0] == '0' && low(s[1]) == 'x') s += 2, base = 16;
  if (!base) base = *s == '0' ? 8 : 10;
  unsigned long v = 0; for (;; ++s) { int c = low((uint8_t)*s), k = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 99; if (k >= base) break; v = v * base + k; }
  if (end) *end = (char*)s;
  return neg ? 0 - v : v;
}
int __cdecl atoi(const char* s) { return (int)strtoul(s, nullptr, 10); }
int* __cdecl _errno() { static int e; return &e; }
int __cdecl atexit(void(__cdecl*)()) { return 0; }
double __cdecl pow(double x, double y) { double r = 1; for (int n = (int)y; n > 0; --n) r *= x; return r; }   // the module only squares and takes the fourth power
float __cdecl fmodf(float x, float y) { return x - (float)(int)(x / y) * y; }
float __cdecl sinf(float x) { __asm { fld x
 fsin
 fstp x } return x; }
float __cdecl cosf(float x) { __asm { fld x
 fcos
 fstp x } return x; }
float __cdecl acosf(float x) { float y = 1 - x * x; __asm { fld y
 fsqrt
 fld x
 fpatan
 fstp x } return x; }
int __cdecl __mingw_vsnprintf(char* o, size_t n, const char* f, va_list a) { return ModFormat(o, n, f, a, 0); }
int __cdecl __mingw_snprintf(char* o, size_t n, const char* f, ...) { va_list a; va_start(a, f); int r = ModFormat(o, n, f, a, 0); va_end(a); return r; }
int __cdecl __mingw_swprintf(wchar_t* o, size_t n, const wchar_t* f, ...) { va_list a; va_start(a, f); int r = ModFormat(o, n, f, a, 1); va_end(a); return r; }
int __cdecl vswprintf_s(wchar_t* o, size_t n, const wchar_t* f, va_list a) { return ModFormat(o, n, f, a, 1); }

struct Open { uint32_t f, at, size; };      // FILE of the few functions that use the C library's files
FILE* __cdecl _wfopen(const wchar_t* path, const wchar_t*) { uint32_t f = ovl::ModOpen(path); return f ? (FILE*)new Open{f, 0, ovl::ModSize(f)} : nullptr; }
int __cdecl fclose(FILE* p) { Open* o = (Open*)p; ovl::ModClose(o->f); delete o; return 0; }
size_t __cdecl fread(void* to, size_t size, size_t n, FILE* p) { Open* o = (Open*)p; if (!size || !n) return 0; uint32_t k = ovl::ModRead(o->f, o->at, to, size * n); o->at += k; return k / size; }
int __cdecl _fseeki64(FILE* p, long long at, int from) { Open* o = (Open*)p; o->at = (uint32_t)at + (from == 2 ? o->size : from == 1 ? o->at : 0); return 0; }
long long __cdecl _ftelli64(FILE* p) { return ((Open*)p)->at; }
int __cdecl fseek(FILE* p, long at, int from) { return _fseeki64(p, at, from); }
long __cdecl ftell(FILE* p) { return ((Open*)p)->at; }

// locks: one per address, kept by the host
void WINAPI AcquireSRWLockExclusive(PSRWLOCK l) { ModLock(l); }
void WINAPI AcquireSRWLockShared(PSRWLOCK l) { ModLock(l); }
void WINAPI ReleaseSRWLockExclusive(PSRWLOCK l) { ModUnlock(l); }
void WINAPI ReleaseSRWLockShared(PSRWLOCK l) { ModUnlock(l); }
int pthread_mutex_init(pthread_mutex_t*, const pthread_mutexattr_t*) { return 0; }
int pthread_mutex_destroy(pthread_mutex_t*) { return 0; }
int pthread_mutex_lock(pthread_mutex_t* m) { ModLock(m); return 0; }
int pthread_mutex_unlock(pthread_mutex_t* m) { ModUnlock(m); return 0; }
}
