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
// On the console with the vector instructions themselves: GCC took copies made with memcpy apart and moved them through integer registers and the stack.
#ifdef __aarch64__
static inline V4 v4(u32 a) { return (V4)vld1q_f32((const float*)(MEM + a)); }
static inline void v4(u32 a, V4 v) { vst1q_f32((float*)(MEM + a), (float32x4_t)v); }
static inline V4 row(V4 x, V4 a, V4 b, V4 c_, V4 d) {   // x as a row vector times the matrix with the rows a, b, c, d
  float32x4_t q = (float32x4_t)x, t = vmulq_laneq_f32((float32x4_t)a, q, 0); t = vfmaq_laneq_f32(t, (float32x4_t)b, q, 1); t = vfmaq_laneq_f32(t, (float32x4_t)c_, q, 2); return (V4)vfmaq_laneq_f32(t, (float32x4_t)d, q, 3);
}
#else
static inline V4 v4(u32 a) { V4 v; memcpy(&v, MEM + a, 16); return v; }
static inline void v4(u32 a, V4 v) { memcpy(MEM + a, &v, 16); }
static inline V4 row(V4 x, V4 a, V4 b, V4 c_, V4 d) { return a * x[0] + b * x[1] + c_ * x[2] + d * x[3]; }
#endif
#define ARG(n) rd<u32>((u32)G(esp) + 4 * (n))
#define ARGF(n) rd<float>((u32)G(esp) + 4 * (n))
#define NRET(args) do { u32 esp = (u32)G(esp); (void)esp; EIP G(esp) += 4 + 4 * (args); } while (0)
#define PUSH_ST(v) (c->top = (c->top + 7) & 7, c->st[c->top] = (v))

// out = b * a, row vectors, like D3DXMatrixMultiply(out, b, a)
static inline void mat_mul(u32 out, u32 a, u32 b) {
  const V4 a0 = v4(a), a1 = v4(a + 16), a2 = v4(a + 32), a3 = v4(a + 48), b0 = v4(b), b1 = v4(b + 16), b2 = v4(b + 32), b3 = v4(b + 48);
  const V4 r0 = row(b0, a0, a1, a2, a3), r1 = row(b1, a0, a1, a2, a3), r2 = row(b2, a0, a1, a2, a3), r3 = row(b3, a0, a1, a2, a3);
  v4(out, r0); v4(out + 16, r1); v4(out + 32, r2); v4(out + 48, r3);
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
static inline void mat_pose(u32 out, u32 sc, u32 qu, u32 po) {
  float x = rd<float>(qu), y = rd<float>(qu + 4), z = rd<float>(qu + 8), w = rd<float>(qu + 12), sx = rd<float>(sc), sy = rd<float>(sc + 4), sz = rd<float>(sc + 8), px = rd<float>(po), py = rd<float>(po + 4), pz = rd<float>(po + 8);
  float x2 = x + x, y2 = y + y, z2 = z + z, xx = x * x2, yy = y * y2, zz = z * z2, wx = w * x2, wy = w * y2, wz = w * z2, yz = z * y2, xz = x * z2, xy = y * x2;
  v4(out, V4{(1.0f - yy - zz) * sx, (xy + wz) * sx, (xz - wy) * sx, 0}); v4(out + 16, V4{(xy - wz) * sy, (1.0f - zz - xx) * sy, (yz + wx) * sy, 0});
  v4(out + 32, V4{(xz + wy) * sz, (yz - wx) * sz, (1.0f - xx - yy) * sz, 0}); v4(out + 48, V4{px, py, pz, 1.0f});
}
static inline void n_4ecb00(CPU) { u32 out = ARG(1), sc = ARG(2); mat_pose(out, sc, ARG(3), ARG(4)); G(eax) = out; G(ecx) = sc; NRET(0); }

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

// ---- animation of the skeletons, most of the work of the game's four worker threads. All channels of a track at one time: a channel whose keys
// lie at the same times as the channel's before it needs no search of its own, so the last place is tried first.
struct Track {
  u32 at; float t; u32 k = 0; float from = 0, to = 0, part = 0;   // the last interval and the place in it: mostly the same for every channel, and a division costs more than all the rest
  float operator()(u32 ch) {
    u32 a = at + ch * 8, n = rd<u32>(a + 4), first = rd<u32>(a + 8), times = ((first + n) << 4) + at; float f;
    if (float lo, hi; k && k < n && (lo = rd<float>(times + 4 * k - 4)) <= t && (hi = rd<float>(times + 4 * k)) > t) f = lo == from && hi == to ? part : (from = lo, to = hi, part = (float)(((double)t - lo) / ((double)hi - lo)));
    else { f = key_search(n, times, t, &k); if (k && k < n) from = rd<float>(times + 4 * k - 4), to = rd<float>(times + 4 * k), part = f; }
    u32 e = ((first + k) << 4) + at; double d = f;
    return (float)((((double)rd<float>(e) * d + (double)rd<float>(e + 4)) * d + (double)rd<float>(e + 8)) * d + (double)rd<float>(e + 12));
  }
};
static inline void quat_unit(u32 at) {
  V4 q = v4(at); double x = q[0], y = q[1], z = q[2], w = q[3]; float len = (float)sqrt((double)(float)(x * x + y * y + z * z + w * w)); v4(at, q * (float)(1.0 / (double)len));
}
// Scale, rotation and position of a bone (pointers at self +38, +3C, +40): from the track, the rest from the skeleton. False: a rotation of three numbers.
static inline bool bone_track(u32 self, u32 at, u32 bone, float time) {
  wr<u32>(self + 0x44, bone); u32 kind = rd<u32>(at); if (kind > 6) return true;
  static const u8 kRot[7] = {0, 3, 4, 3, 4, 3, 4}; u32 rest = rd<u32>(rd<u32>(self + 0x30) + 4) + 48 * bone, sc = rest, qu = rest + 16, po = rest + 32, ch = 0, rot = kRot[kind]; Track v{at, time};
  if (kind >= 5) { sc = self; for (u32 i = 0; i < 3; ++i) wr<float>(self + 4 * i, v(ch++)); }
  if (rot) { qu = self + 16; for (u32 i = 0; i < rot; ++i) wr<float>(qu + 4 * i, v(ch++)); if (rot == 4) quat_unit(qu); }
  if (kind >= 3) { po = self + 32; for (u32 i = 0; i < 3; ++i) wr<float>(po + 4 * i, v(ch++)); }
  wr<u32>(self + 0x38, sc); wr<u32>(self + 0x3C, qu); wr<u32>(self + 0x40, po); return rot != 3;
}
static inline void n_666270(CPU) { G(eax) = bone_track(G(ecx), ARG(1), ARG(2), ARGF(3)); NRET(3); }
// The bones an animation moves, at a time inside its length, into the pose.
static inline void n_667c20(CPU) {
  u32 self = G(ecx), anim = rd<u32>(ARG(2) + 12); float t = ARGF(3), end = rd<float>(anim + 16); if (t < 0) t = 0; else if (end < t) t = end;
  u32 own = rd<u32>(self), set = anim + ((rd<u32>(anim + 4 * ARG(1) + 32) + 2) << 4), rest = rd<u32>(rd<u32>(rd<u32>(rd<u32>(own + 8) + 48) + 12) + 4 * rd<u32>(own));
  u32 b = (u32)G(esp) - 0x48, map = rd<u32>(rest), n = rd<u16>(set); i32 bones = rd<i16>(map + 6); wr<u32>(b + 0x30, rest);   // b: the original's local, with what an earlier track left in it
  for (u32 i = 0; i < n; ++i) {
    i32 k = rd<i32>(set + 8 * i + 4); if (k >= bones) continue;
    i32 bone = rd<i16>(map + 2 * (u32)k + 12); if (bone < 0) continue;
    bone_track(b, set + (rd<u32>(set + 8 * i + 8) << 4), (u32)bone, t); bone = (i32)rd<u32>(b + 0x44);
    u32 out = rd<u32>(self + 4) + 48 * (u32)bone, sc = rd<u32>(b + 0x38); float x = rd<float>(sc), y = rd<float>(sc + 4), z = rd<float>(sc + 8);
    wr<float>(out, x); wr<float>(out + 4, y); wr<float>(out + 8, z); wr<u32>(out + 12, 1); v4(out + 16, v4(rd<u32>(b + 0x3C))); v4(out + 32, v4(rd<u32>(b + 0x40)));
  }
  NRET(3);
}
// Bone matrices from the parent's space to the model's, parents first.
static inline void n_6674b0(CPU) {
  u32 a = ARG(1), n = rd<u16>(rd<u32>(a) + 10), bones = rd<u32>(a + 4), m = rd<u32>(G(ecx) + 16);
  for (u32 i = 1; i < n; ++i) { u32 out = m + 64 * i; mat_mul(out, m + (rd<u32>(bones + 48 * i + 12) << 6), out); }
  NRET(1);
}
// The pose as matrices. Skeletons without scales take another way in the original.
#define SKELETON(self) rd<u32>(rd<u32>(rd<u32>(rd<u32>((self) + 12) + 48) + 12) + 4 * rd<u32>((self) + 4))
#define NATIVE_IF_667190 (rd<u8>(rd<u32>(SKELETON(G(ecx)))) & 1)
static inline void n_667190(CPU) {
  u32 self = G(ecx), n = rd<u16>(rd<u32>(SKELETON(self)) + 10), pose = rd<u32>(ARG(1) + 4), m = rd<u32>(self + 16);
  for (u32 i = 0; i < n; ++i) mat_pose(m + 64 * i, pose + 48 * i, pose + 48 * i + 16, pose + 48 * i + 32);
  NRET(1);
}
// The matrices the vertex shaders read: three rows for every bone of every mesh, from the skin to where the bone is now.
static inline void n_667820(CPU) {
  u32 self = G(ecx), other = rd<u32>(self + 20), mats[2] = {rd<u32>(self + 16), other ? rd<u32>(other + 12) : 0}, own = rd<u32>(self + 12), sk = SKELETON(self), out = rd<u32>(self + 40), last = 0xFFFFFFFF;
  auto matrix = [&](u32 v) { return mats[v >> 31] + (v << 6); };
  for (u32 i = 0, parts = rd<u32>(sk + 12) + rd<u32>(sk + 8); i < parts; ++i) {
    u32 part = rd<u32>(sk + 36 + 4 * i), meshes = rd<u32>(part + 16);
    for (u32 k = 0; k < meshes; ++k) {
      u32 id = rd<u32>(rd<u32>(rd<u32>(own + 84) + 4 * rd<u32>(part + 20 + 4 * k) + 4) + 8); if (id == last) continue;
      last = id; u32 e = rd<u32>(rd<u32>(own + 68) + 4 * id + 4), n = rd<u32>(e); e += 4;
      for (; n; --n, e += 12, out += 48) {
        u32 from = rd<u32>(e), a = rd<u32>(e + 4), b = rd<u32>(e + 8), m = matrix(b); V4 r0 = v4(m), r1 = v4(m + 16), r2 = v4(m + 32), r3 = v4(m + 48);
        if (a != b) {
          const u32 skin = rd<u32>((from >> 31 ? rd<u32>(other + 8) : own) + 64) + (from << 6) + 16; const V4 x0 = v4(skin), x1 = v4(skin + 16), x2 = v4(skin + 32), x3 = v4(skin + 48);
          const V4 q0 = row(x0, r0, r1, r2, r3), q1 = row(x1, r0, r1, r2, r3), q2 = row(x2, r0, r1, r2, r3), q3 = row(x3, r0, r1, r2, r3); r0 = q0; r1 = q1; r2 = q2; r3 = q3;
        }
        V4 p = __builtin_shufflevector(r0, r2, 0, 4, 1, 5), q = __builtin_shufflevector(r1, r3, 0, 4, 1, 5), z = __builtin_shufflevector(r0, r2, 2, 6, 3, 7), w = __builtin_shufflevector(r1, r3, 2, 6, 3, 7);
        v4(out, __builtin_shufflevector(p, q, 0, 4, 1, 5)); v4(out + 16, __builtin_shufflevector(p, q, 2, 6, 3, 7)); v4(out + 32, __builtin_shufflevector(z, w, 0, 4, 1, 5));
      }
    }
  }
  NRET(0);
}
// out = v * matrix
static inline void n_410ed0(CPU) {
  u32 out = ARG(1), m = ARG(2), in = ARG(3); v4(out, row(v4(in), v4(m), v4(m + 16), v4(m + 32), v4(m + 48))); G(eax) = out; NRET(0);
}

// Texture filter bits of every sampler in a list. The original copies 304 bytes and asks for the settings again per sampler.
#define NATIVE_IF_408ba0 rd<u32>(0x75C600)
static inline void n_408ba0(CPU) {
  u32 list = ARG(2), v = 0;
  if (list && rd<i32>(list + 8) > 0) {
    u32 f = rd<u32>(ARG(1) + 0x150), mode = rd<u32>(rd<u32>(0x75C600) + 0xE4), arr = rd<u32>(list + 16); i32 n = rd<i32>(list + 8);
    if (!mode) v = (f & 0x4000000 ? 2 : 1) | (f & 0x400 ? 2 : 1) << 4 | 2 << 8; else if (mode <= 2) v = 0x211;
    for (i32 i = 0; i < n; ++i) __builtin_prefetch(MEM + rd<u32>(arr + 4 * i) + 10, 1);   // each lies somewhere else and is rarely in the cache
    for (i32 i = 0; i < n; ++i) { u32 e = rd<u32>(arr + 4 * i) + 10; u16 h = rd<u16>(e), w = (u16)((h & 0xF000) | v); if (w != h) wr<u16>(e, w); }
  }
  NRET(2);
}

// ---- boxes of the interface (text, icons, gauges): four corners in the locked vertex buffer, six indices. The original writes them one float at a
// time through a pointer in memory. Batch: +A0 first vertex, +A4 vertices, +9C triangles, +AC indices, +B0 primitive type, +C0 / +C4 write pointers.
// The first box of a batch, which locks the buffers or draws what is waiting, goes to the original.
#define QUAD_ROOM(b) (rd<u32>((b) + 0xC0) && rd<u32>((b) + 0xB0) == 4 && (i32)(rd<u32>((b) + 0xA0) + rd<u32>((b) + 0xA4)) <= 0x3FA)
#ifdef GUEST_PINNED
#define CPU_AND
#define CPU_ARG
#else
#define CPU_AND Cpu* c,
#define CPU_ARG c,
#endif
struct Corners { V4 a, b; };                // x0 y0 x1 y1, x2 y2 x3 y3
static inline void quad(CPU_AND u32 b, const Corners& p, const Corners& t, u32 z, const u32* colour) {
  u8* v = MEM + rd<u32>(b + 0xC0); u32 ip = rd<u32>(b + 0xC4), first = rd<u32>(b + 0xA0), have = rd<u32>(b + 0xA4), one = rd<u32>(0x715A3C); u16 n = (u16)(first + have);
  const float* q = (const float*)&p; const float* u = (const float*)&t;
  for (u32 i = 0; i < 4; ++i, v += 28) { memcpy(v, q + 2 * i, 8); memcpy(v + 8, &z, 4); memcpy(v + 12, &one, 4); memcpy(v + 16, colour + i, 4); memcpy(v + 20, u + 2 * i, 8); }
  const u16 x[6] = {n, (u16)(n + 2), (u16)(n + 3), n, (u16)(n + 3), (u16)(n + 1)}; memcpy(MEM + ip, x, 12);
  wr<u32>(b + 0xC0, rd<u32>(b + 0xC0) + 112); wr<u32>(b + 0xC4, ip + 12); wr<u32>(b + 0xA4, have + 4); wr<u32>(b + 0xAC, rd<u32>(b + 0xAC) + 6); wr<u32>(b + 0x9C, rd<u32>(b + 0x9C) + 2);
  G(eax) = (u32)n + 1; G(ecx) = 2; G(edx) = ip + 10;
}
static inline Corners corners(u32 a) { return {v4(a), v4(a + 16)}; }
static inline Corners half_up(Corners p) { const float h = (float)rd<double>(0x7247C0); p.a -= h; p.b -= h; return p; }   // to the centres of the pixels
static inline u32 argb(u32 c) { return (c & 0xFF00FF00) | (c & 0xFF) << 16 | (c >> 16 & 0xFF); }
#define NATIVE_IF_627500 QUAD_ROOM(G(esi))
static inline void n_627500(CPU) {
  u32 k[4] = {ARG(4), ARG(5), ARG(6), ARG(7)}; quad(CPU_ARG G(esi), corners(ARG(1)), corners(ARG(2)), ARG(3), k); NRET(7);
}
// The same with one colour, given as bytes R G B A.
#define NATIVE_IF_6272a0 QUAD_ROOM(G(esi))
static inline void n_6272a0(CPU) {
  u32 a = argb(ARG(2)); const u32 k[4] = {a, a, a, a}; quad(CPU_ARG G(esi), half_up(corners(G(eax))), corners(ARG(1)), ARG(3), k); NRET(3);
}
// A rectangle (edi: left, top, right, bottom on a screen of 1280x720) with a part of a texture (eax: the same).
#define NATIVE_IF_5662a0 rd<u32>(0x75C600) && QUAD_ROOM(ARG(1))
static inline void n_5662a0(CPU) {
  static const u16 w[11] = {640, 800, 1024, 1280, 1280, 1280, 1280, 1600, 1600, 1920, 1920}, h[11] = {360, 450, 576, 720, 720, 720, 720, 900, 900, 1080, 1080};
  u32 mode = rd<u32>(rd<u32>(0x75C600) + 0xD0); if (mode > 10) mode = 2;
  double sx = w[mode] / rd<double>(0x724E78), sy = h[mode] / rd<double>(0x724E70); u32 r = G(edi), a = argb(ARG(2)), k[4] = {a, a, a, a}; V4 t = v4(G(eax));
  float x0 = (float)(sx * rd<float>(r)), y0 = (float)(sy * rd<float>(r + 4)), x1 = (float)(sx * rd<float>(r + 8)), y1 = (float)(sy * rd<float>(r + 12));
  quad(CPU_ARG ARG(1), half_up({V4{x0, y0, x1, y0}, V4{x0, y1, x1, y1}}), {V4{t[0], t[1], t[2], t[1]}, V4{t[0], t[3], t[2], t[3]}}, ARG(3), k); NRET(0);
}

// Unpacks a compressed file (eax, behind its 16 bytes of header) to ecx: plain bytes, runs of one byte, repeats of earlier output.
static inline void n_520e80(CPU) {
  const u8* s = MEM + G(eax) + 16; u8* d = MEM + G(ecx); u32 left = G(ecx);
  while (u32 k = *s++) {
    if (k & 0x80) { u32 back = ((k & 7) << 8 | *s++) + 1, n = (k >> 3 & 15) + 3; const u8* f = d - back; if (back >= n) memcpy(d, f, n), d += n; else while (n--) *d++ = *f++; }
    else if (k & 0x40) { u32 n = ((k & 0x3F) << 8) + *s++ + 4; u8 v = *s++; memset(d, v, n); d += n; left = (left & ~0xFFu) | v; }
    else { memcpy(d, s, k); d += k; s += k; }
  }
  G(eax) = 0; G(ecx) = left; NRET(0);
}
