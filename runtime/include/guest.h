// Guest CPU state and helpers used by the generated code.
// Guest memory is one host block; a guest address is a 32-bit offset into it.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;

typedef float Vec4 __attribute__((vector_size(16)));
union alignas(16) Xmm { Vec4 v; u8 b[16]; u16 w[8]; u32 d[4]; i32 i[4]; u64 q[2]; float f[4]; double e[2]; };

struct Cpu {
  u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
  Xmm x[8];
  double st[8];
  u32 top;        // x87 stack top
  u32 fsw;        // condition bits only: C0 0x100, C2 0x400, C3 0x4000
  u32 fcw, mxcsr;
  u32 df;         // 0 or 1
  u32 fs_base;    // guest address of this thread's TEB
  u32 eip;        // last return address, checked in debug builds
  u32 fl;         // flags, only for the stubs of the module that take or return them (Emitter.flagged)
};

extern "C" { extern u8* g_mem; }
#ifdef GUEST_PINNED                       // AArch64 translated code: the guest registers live in x19-x26 across calls (guest_code.h)
register u32 R_eax asm("w19"); register u32 R_ecx asm("w20"); register u32 R_edx asm("w21"); register u32 R_ebx asm("w22");
register u32 R_esp asm("w23"); register u32 R_ebp asm("w24"); register u32 R_esi asm("w25"); register u32 R_edi asm("w26");
register u8* R_mem asm("x27"); register Cpu* R_cpu asm("x28");
#define MEM R_mem
#else
#define MEM g_mem
#endif
typedef void (*GuestFn)(Cpu*);
struct GuestEntry { u32 va; GuestFn fn; };
extern const GuestEntry g_functions[];                          // sorted by va
extern const u32 g_function_count;
void guest_dispatch(Cpu* c, u32 target);                       // indirect call or jump
[[noreturn]] void guest_trap(Cpu* c, u32 at, const char* why);  // untranslated or impossible code

template <typename T> static inline T rd(u64 a) { T v; memcpy(&v, MEM + a, sizeof v); return v; }
template <typename T> static inline void wr(u64 a, T v) { memcpy(MEM + a, &v, sizeof v); }
static inline u64 A(u32 base, i64 offset) { return base + (u64)offset; }
static inline u64 A(u64 base, i64 offset) { return base + (u64)offset; }

static inline u32 parity(u32 v) { return !(__builtin_popcount(v & 0xFF) & 1); }

// x86 float to int gives 0x80000000 for NaN and out of range; AArch64 saturates.
static inline u32 cvt_i32(double v) { return v > -2147483649.0 && v < 2147483648.0 ? (u32)(i32)v : 0x80000000u; }
static inline i64 cvt_i64(double v) { return v >= -9223372036854775808.0 && v < 9223372036854775808.0 ? (i64)v : INT64_MIN; }
static inline double round_mode(double v, u32 rc) {
  switch (rc & 3) { case 1: return floor(v); case 2: return ceil(v); case 3: return trunc(v); }
  double r = floor(v), d = v - r;                              // nearest, ties to even
  if (d > 0.5 || (d == 0.5 && fmod(r, 2.0) != 0.0)) r += 1.0;
  return r;
}
static inline u32 round_i32(double v, u32 rc) { return cvt_i32(round_mode(v, rc)); }

// SSE min/max/compare rules: the second operand wins on NaN and on equal zeros.
template <typename T> static inline T sse_min(T a, T b) { return a < b ? a : b; }
template <typename T> static inline T sse_max(T a, T b) { return a > b ? a : b; }
template <typename T> static inline bool sse_cmp(T a, T b, int p) {
  bool r = false;
  switch (p & 3) { case 0: r = a == b; break; case 1: r = a < b; break; case 2: r = a <= b; break; case 3: r = a != a || b != b; }
  return (p & 4) ? !r : r;
}

// x87
static inline double& ST(Cpu* c, u32 i) { return c->st[(c->top + i) & 7]; }
static inline void fpush(Cpu* c, double v) { c->top = (c->top - 1) & 7; c->st[c->top] = v; }
static inline double fpop(Cpu* c) { double v = c->st[c->top]; c->top = (c->top + 1) & 7; return v; }
static inline u32 fstsw(Cpu* c) { return (c->fsw & 0x4700) | (c->top << 11); }
static inline void fcom(Cpu* c, double a, double b) {
  c->fsw = (a != a || b != b) ? 0x4500 : a < b ? 0x100 : a == b ? 0x4000 : 0;
}
static inline double fprem1_(double a, double b) { return remainder(a, b); }

// 80-bit memory operands (C runtime math only), through double
static inline double rd_m80(u32 a) {
  u64 m = rd<u64>(a); u32 se = rd<u16>(a + 8); int e = (int)(se & 0x7FFF); double v;
  if (e == 0x7FFF) v = (m << 1) ? NAN : INFINITY; else v = m ? ldexp((double)m, e - 16446) : 0.0;
  return (se & 0x8000) ? -v : v;
}
static inline void wr_m80(u32 a, double v) {
  u32 s = std::signbit(v) ? 0x8000 : 0; u64 m; int e;
  if (v != v) { m = 0xC000000000000000ull; e = 0x7FFF; } else if (std::isinf(v)) { m = 1ull << 63; e = 0x7FFF; }
  else if (v == 0) { m = 0; e = 0; } else { m = (u64)ldexp(frexp(fabs(v), &e), 64); e += 16382; }
  wr<u64>(a, m); wr<u16>(a + 8, (u16)(s | (u32)e));
}

// String instructions
template <typename T> static inline void s_movs(Cpu* c, u32& di, u32& si, u32& n, bool rep) {
  u32 k = rep ? n : 1, bytes = k * (u32)sizeof(T);
  if (!c->df && (di + bytes <= si || si + bytes <= di)) { memcpy(MEM + di, MEM + si, bytes); di += bytes; si += bytes; }
  else { i32 s = c->df ? -(i32)sizeof(T) : (i32)sizeof(T); for (; k; --k) { wr<T>(di, rd<T>(si)); di += s; si += s; } }
  if (rep) n = 0;
}
template <typename T> static inline void s_stos(Cpu* c, u32& di, u32 v, u32& n, bool rep) {
  i32 s = c->df ? -(i32)sizeof(T) : (i32)sizeof(T);
  for (u32 k = rep ? n : 1; k; --k) { wr<T>(di, (T)v); di += s; }
  if (rep) n = 0;
}
template <typename T> static inline u32 s_lods(Cpu* c, u32& si) {
  T v = rd<T>(si); si += c->df ? -(i32)sizeof(T) : (i32)sizeof(T); return v;
}
// rep: 0 none, 1 repe, 2 repne. Leaves the last compared pair in a, b; false when nothing was compared.
template <typename T> static inline bool s_cmps(Cpu* c, u32& di, u32& si, u32& n, int rep, T& a, T& b) {
  i32 s = c->df ? -(i32)sizeof(T) : (i32)sizeof(T);
  if (!rep) { a = rd<T>(si); b = rd<T>(di); si += s; di += s; return true; }
  bool any = false;
  while (n) { a = rd<T>(si); b = rd<T>(di); si += s; di += s; --n; any = true; if ((a == b) != (rep == 1)) break; }
  return any;
}
template <typename T> static inline bool s_scas(Cpu* c, u32& di, T a, u32& n, int rep, T& b) {
  i32 s = c->df ? -(i32)sizeof(T) : (i32)sizeof(T);
  if (!rep) { b = rd<T>(di); di += s; return true; }
  bool any = false;
  while (n) { b = rd<T>(di); di += s; --n; any = true; if ((a == b) != (rep == 1)) break; }
  return any;
}
