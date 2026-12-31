// Host side of tools/recomp/difftest.py: calls one translated function on a given register state.
#include <cstdio>
#include "guest.h"

#ifdef __aarch64__                          // run inside Unicorn: no operating system, no output
#define EXPORT extern "C"
extern "C" { u8* g_mem; void _exit(int) { for (;;) __builtin_trap(); } struct _reent; static long long reent[256]; struct _reent* __getreent() { return (struct _reent*)reent; } }
#define SAY(...) (void)0
#else
#define EXPORT extern "C" __declspec(dllexport)
#define SAY(...) fprintf(stderr, __VA_ARGS__)
extern "C" { __declspec(dllexport) u8* g_mem; }
#endif
#ifdef __aarch64__
extern "C" { void guest_enter(Cpu* c, GuestFn fn); GuestFn *g_direct, *g_direct2; }
#else
static void guest_enter(Cpu* c, GuestFn fn) { fn(c); }
#endif
static void* g_trap[5];

static GuestFn find(u32 va) {
  u32 lo = 0, hi = g_function_count;
  while (lo < hi) { u32 m = (lo + hi) / 2; if (g_functions[m].va < va) lo = m + 1; else hi = m; }
  return lo < g_function_count && g_functions[lo].va == va ? g_functions[lo].fn : nullptr;
}
void hook_41d230(Cpu* c, GuestFn original) { original(c); }
void hook_60d350(Cpu* c, GuestFn original) { original(c); }
void hook_612290(Cpu* c, GuestFn original) { original(c); }
void hook_616a50(Cpu* c, GuestFn original) { original(c); }
void guest_trap(Cpu*, [[maybe_unused]] u32 at, [[maybe_unused]] const char* why) { SAY("trap %x %s\n", at, why); __builtin_longjmp(g_trap, 1); }
void guest_dispatch(Cpu* c, u32 t) { if (GuestFn f = find(t)) guest_enter(c, f); else guest_trap(c, t, "dispatch"); }
void guest_cpuid(Cpu* c) { c->eax = c->ebx = c->ecx = c->edx = 0; }

EXPORT int test_call(u32 va, u32* r) {
  static Cpu c;
#ifdef __aarch64__
  static GuestFn direct[0x6E3000 - 0x401000];
  if (!g_direct) { static GuestFn mod[0x80000]; g_direct2 = mod; for (u32 i = 0; i < g_function_count; ++i) if (g_functions[i].va - 0x401000 < 0x6E3000 - 0x401000) direct[g_functions[i].va - 0x401000] = g_functions[i].fn; else if (g_functions[i].va - 0xC01000 < 0x80000) mod[g_functions[i].va - 0xC01000] = g_functions[i].fn; g_direct = direct; }
#endif
  memset(&c, 0, sizeof c);
  memcpy(&c.eax, r, 32);
  c.fcw = 0x27F; c.mxcsr = 0x1F80;
  if (__builtin_setjmp(g_trap)) return 1;
  guest_dispatch(&c, va);
  memcpy(r, &c.eax, 32);
  return 0;
}
