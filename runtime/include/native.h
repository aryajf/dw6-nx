// Hand-written versions of the guest functions that took the most time on the console (NATIVE in tools/recomp/emit.py).
// Each keeps the stack and result registers of the original. Inputs are read before anything is written, because the
// game often passes the same matrix as input and output. "tools/difftest.sh native" compares them with the real x86 code.
#pragma once
#include "guest_code.h"
#include <cmath>
#ifdef __aarch64__
#include <arm_neon.h>
#endif
typedef float V4 __attribute__((vector_size(16)));
static inline V4 v4(u32 a) { V4 v; memcpy(&v, MEM + a, 16); return v; }
static inline void v4(u32 a, V4 v) { memcpy(MEM + a, &v, 16); }
#define ARG(n) rd<u32>((u32)G(esp) + 4 * (n))
#define ARGF(n) rd<float>((u32)G(esp) + 4 * (n))
#define NRET(args) do { u32 esp = (u32)G(esp); (void)esp; EIP G(esp) += 4 + 4 * (args); } while (0)
#define PUSH_ST(v) (c->top = (c->top + 7) & 7, c->st[c->top] = (v))

// out = b * a, row vectors, like D3DXMatrixMultiply(out, b, a)
static inline void mat_mul(u32 out, u32 a, u32 b) {
  V4 a0 = v4(a), a1 = v4(a + 16), a2 = v4(a + 32), a3 = v4(a + 48), r[4];
  for (u32 i = 0; i < 4; ++i) {
    V4 x = v4(b + 16 * i);
#ifdef __aarch64__
    float32x4_t q = (float32x4_t)x, t = vmulq_laneq_f32((float32x4_t)a0, q, 0); t = vfmaq_laneq_f32(t, (float32x4_t)a1, q, 1); t = vfmaq_laneq_f32(t, (float32x4_t)a2, q, 2); r[i] = (V4)vfmaq_laneq_f32(t, (float32x4_t)a3, q, 3);
#else
    r[i] = a0 * x[0] + a1 * x[1] + a2 * x[2] + a3 * x[3];
#endif
  }
  for (u32 i = 0; i < 4; ++i) v4(out + 16 * i, r[i]);
}
static inline void n_411040(CPU) { u32 out = ARG(1); mat_mul(out, ARG(2), ARG(3)); G(eax) = out; G(ecx) = 0; NRET(0); }

// Transposed copy of a matrix.
static inline void n_48e9f0(CPU) {
  u32 out = ARG(1), in = ARG(2); V4 a = v4(in), b = v4(in + 16), d = v4(in + 32), e = v4(in + 48);
  V4 p = __builtin_shufflevector(a, d, 0, 4, 1, 5), q = __builtin_shufflevector(b, e, 0, 4, 1, 5), r = __builtin_shufflevector(a, d, 2, 6, 3, 7), s = __builtin_shufflevector(b, e, 2, 6, 3, 7);
  v4(out, __builtin_shufflevector(p, q, 0, 4, 1, 5)); v4(out + 16, __builtin_shufflevector(p, q, 2, 6, 3, 7)); v4(out + 32, __builtin_shufflevector(r, s, 0, 4, 1, 5)); v4(out + 48, __builtin_shufflevector(r, s, 2, 6, 3, 7));
  G(eax) = out; G(ecx) = 0; NRET(0);
}

// Normalised copy of a quaternion.
static inline void n_48e910(CPU) {
  u32 out = ARG(1), in = ARG(2); V4 q = v4(in); double x = q[0], y = q[1], z = q[2], w = q[3];
  float len = (float)sqrt((double)(float)(x * x + y * y + z * z + w * w)), k = (float)(1.0 / (double)len);
  v4(out, q * k); G(eax) = out; G(ecx) = in; NRET(0);
}

// Matrix from scale, quaternion and position.
static inline void n_4ecb00(CPU) {
  u32 out = ARG(1), sc = ARG(2), qu = ARG(3), po = ARG(4);
  float x = rd<float>(qu), y = rd<float>(qu + 4), z = rd<float>(qu + 8), w = rd<float>(qu + 12), sx = rd<float>(sc), sy = rd<float>(sc + 4), sz = rd<float>(sc + 8), px = rd<float>(po), py = rd<float>(po + 4), pz = rd<float>(po + 8);
  float x2 = x + x, y2 = y + y, z2 = z + z, xx = x * x2, yy = y * y2, zz = z * z2, wx = w * x2, wy = w * y2, wz = w * z2, yz = z * y2, xz = x * z2, xy = y * x2;
  v4(out, V4{(1.0f - yy - zz) * sx, (xy + wz) * sx, (xz - wy) * sx, 0}); v4(out + 16, V4{(xy - wz) * sy, (1.0f - zz - xx) * sy, (yz + wx) * sy, 0});
  v4(out + 32, V4{(xz + wy) * sz, (yz - wx) * sz, (1.0f - xx - yy) * sz, 0}); v4(out + 48, V4{px, py, pz, 1.0f});
  G(eax) = out; G(ecx) = sc; NRET(0);
}

// Finds the key frame that ends the interval around t and returns the position inside the interval.
static inline float key_search(u32 n_, u32 base, float tf, u32* index) {
  i32 n = (i32)n_; double t = tf; u32 p = base + ((n - 1) >> 1) * 4; auto at = [](u32 a) { return (double)rd<float>(a); };
  while (n > 2) {
    if (at(p) > t) { n = (n - 1) >> 1; p -= 4 + 4 * (u32)(n >> 1); }
    else { n >>= 1; p += 4 * (u32)((n + 1) >> 1); }
  }
  if (n == 2 && at(p) <= t) p += 4;
  if (at(p) <= t) p += 4;
  *index = (u32)((i32)(p - base) >> 2);
  return (float)(p > base ? (t - at(p - 4)) / (at(p) - at(p - 4)) : t / at(p));
}
static inline void n_669a90(CPU) {
  u32 out = ARG(1), k; float r = key_search(ARG(2), ARG(3), ARGF(4), &k); wr<u32>(out, k);
  G(edx) = out; G(ecx) = k; PUSH_ST((double)r); NRET(4);
}
// One channel of a cubic animation curve at time t.
static inline void n_669b40(CPU) {
  u32 self = G(ecx), a = self + ARG(1) * 8, n = rd<u32>(a + 4), first = rd<u32>(a + 8), k; double t = key_search(n, ((first + n) << 4) + self, ARGF(2), &k);
  u32 e = ((first + k) << 4) + self; double v = (((double)rd<float>(e) * t + (double)rd<float>(e + 4)) * t + (double)rd<float>(e + 8)) * t + (double)rd<float>(e + 12);
  G(eax) = e; PUSH_ST((double)(float)v); NRET(2);
}

// Texture filter bits of every sampler in a list. The original copies 304 bytes and asks for the settings again per sampler.
#define NATIVE_IF_408ba0 rd<u32>(0x75C600)
static inline void n_408ba0(CPU) {
  u32 list = ARG(2), v = 0;
  if (list && rd<i32>(list + 8) > 0) {
    u32 f = rd<u32>(ARG(1) + 0x150), mode = rd<u32>(rd<u32>(0x75C600) + 0xE4), arr = rd<u32>(list + 16); i32 n = rd<i32>(list + 8);
    if (!mode) v = (f & 0x4000000 ? 2 : 1) | (f & 0x400 ? 2 : 1) << 4 | 2 << 8; else if (mode <= 2) v = 0x211;
    for (i32 i = 0; i < n; ++i) { u32 e = rd<u32>(arr + 4 * i) + 10; u16 h = rd<u16>(e), w = (u16)((h & 0xF000) | v); if (w != h) wr<u16>(e, w); }
  }
  NRET(2);
}
