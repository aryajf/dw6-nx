// Leaves out what cannot be in the picture. The game tests whole objects and squares of 2500 units of ground; the rest of them, behind the
// camera or beside the picture, costs the GPU as many vertices as what is seen. Here every draw of a known vertex shader is cut into pieces of
// 48 triangles, each with a box, and pieces outside the view are not drawn. Soldiers have one box for each bone. Nothing changes in the picture:
// DW6_CULLCHECK=1 (PC) draws what is left out and counts its points, which have to be none. Runs on the render thread.
#pragma once
#include <cmath>
#include <unordered_map>
#include "gpu.h"

namespace cull {
enum Kind : u8 { None, Model, Ground, Skin };
struct Shader { u64 hash; Kind kind; i16 world, clip; };   // registers of the 3 x 4 matrix to the world (-1: none; Skin: the switch for the palette) and of the 4 x 4 to the picture
constexpr Shader kShaders[] = {
  {0x05f64afd8da524be, Model, 8, 4}, {0x48c20811fa93d514, Model, 12, 4}, {0xb9ce0df9192e094b, Model, 4, 0}, {0x8a93d0681cd5892f, Model, 4, 0},
  {0x1dd23723e9dd2e57, Model, -1, 0}, {0xc48179be2e7af9f8, Model, -1, 0},
  {0xfa4812893875ad40, Ground, 4, 0}, {0xfc7492e4724e4ba7, Ground, 4, 0}, {0x106977ac5abef0af, Ground, 4, 0}, {0x6a85db810eaa24f4, Ground, 4, 0}, {0xb379e7331000e747, Ground, -1, 7},
  {0xd818a07ad684af77, Skin, 100, 0}, {0xaed8c0f77e927eef, Skin, 104, 0}, {0x48a06185db732761, Skin, 102, 0}};
// not 34fdb988e59869e0: cloth, its points are new in every picture
constexpr u32 kPiece = 48;                  // triangles; even, so that a strip keeps its sides

struct Box {
  float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
  void add(const float* p) { for (u32 i = 0; i < 3; ++i) lo[i] = std::min(lo[i], p[i]), hi[i] = std::max(hi[i], p[i]); }
};
struct Piece { float c[3], e[3]; };         // middle and half size
struct Morph { float lo[4], hi[4]; };       // Ground: what its height is moved by
struct Bone { u32 index; Piece box; };
struct Mesh { bool ok = false; std::vector<Piece> pieces; std::vector<Morph> morph; std::vector<Bone> bones; };
struct Key {
  u32 ib, ib_rev, start, count, offset, mode; i32 base;
  bool operator==(const Key& o) const { return !memcmp(this, &o, sizeof *this); }
};
struct Hash { size_t operator()(const Key& k) const { u64 h = 0xCBF29CE484222325ull; for (u32 v : {k.ib, k.ib_rev, k.start, k.count, k.offset, k.mode, (u32)k.base}) h = (h ^ v) * 0x100000001B3ull; return (size_t)(h ^ h >> 29); } };
using Meshes = std::unordered_map<Key, Mesh, Hash>;   // one for each vertex buffer, see Twin

inline Piece piece(const Box& b) { Piece p; for (u32 i = 0; i < 3; ++i) p.c[i] = (b.lo[i] + b.hi[i]) * 0.5f, p.e[i] = (b.hi[i] - b.lo[i]) * 0.5f; return p; }
// one element of a vertex as the shader gets it
inline bool element(const D3dRes* decl, u32 use, u32* at, u32* type) {
  for (size_t k = 0; k + 1 < decl->code.size(); k += 2) { u32 a = decl->code[k], b = decl->code[k + 1]; if ((a & 0xFFFF) == 0xFF) break; if (((b >> 16 & 0xFF) | (b >> 24) << 8) == use) { *at = a >> 16; *type = b & 0xFF; return !(a & 0xFFFF); } }
  return false;
}
inline bool fetch(u32 p, u32 type, float* v) {
  v[0] = v[1] = v[2] = 0; v[3] = 1;
  switch (type) {
    case 0: case 1: case 2: case 3: for (u32 i = 0; i <= type; ++i) v[i] = rd<float>(p + 4 * i); return true;
    case 4: for (u32 i = 0; i < 4; ++i) v[i == 3 ? 3 : 2 - i] = (float)rd<u8>(p + i) / 255; return true;
    case 5: for (u32 i = 0; i < 4; ++i) v[i] = (float)rd<u8>(p + i); return true;
    case 6: for (u32 i = 0; i < 2; ++i) v[i] = (float)rd<i16>(p + 2 * i); return true;
    case 7: for (u32 i = 0; i < 4; ++i) v[i] = (float)rd<i16>(p + 2 * i); return true;
    case 8: for (u32 i = 0; i < 4; ++i) v[i] = (float)rd<u8>(p + i) / 255; return true;
  }
  return false;
}
inline void build(Mesh& m, Kind kind, const D3dState& s, const D3dDraw& d) {
  u32 pos, post, mor = 0, mort = 0, wei = 0, weit = 0, ind = 0, indt = 0; const D3dRes *vb = s.stream[0].vb, *ib = s.ib; const u32 st = s.stream[0].stride, wide = ib->format == 102 ? 4 : 2, n = (s.vsb & 3) == 3 ? 4 : (s.vsb & 3) == 1 ? 3 : (s.vsb & 3) == 2 ? 2 : 1;
  if (!element(s.decl, 0, &pos, &post) || (kind != Ground && post != 2) || (kind == Ground && !element(s.decl, 5 | 1 << 8, &mor, &mort))) return;
  if (kind == Skin && (!element(s.decl, 2, &ind, &indt) || (n > 1 && !element(s.decl, 1, &wei, &weit)))) return;
  if ((d.start + d.vertices) * wide > ib->size) return;
  auto vertex = [&](u32 i) { const u32 a = ib->mem + (d.start + i) * wide; return s.stream[0].offset + (u32)(d.base + (i32)(wide == 4 ? rd<u32>(a) : rd<u16>(a))) * st; };
  float p[4], q[4], w[4];
  if (kind == Skin) {
    Box all[256]; bool used[256] = {};
    for (u32 i = 0; i < d.vertices; ++i) {
      const u32 v = vertex(i); if (v + st > vb->size) return;
      if (!fetch(vb->mem + v + pos, post, p) || !fetch(vb->mem + v + ind, indt, q)) return;
      if (n == 1) w[0] = 1; else { if (!fetch(vb->mem + v + wei, weit, w)) return; float left = 1; for (u32 k = 0; k + 1 < n; ++k) left -= w[k]; w[n - 1] = left; }
      for (u32 k = 0; k < n; ++k) { if (!(w[k] >= -0.001f && w[k] <= 1.001f)) return; if (fabsf(w[k]) < 1e-6f) continue; const float f = floorf(q[k] + 0.5f); if (!(f >= 0 && f < 245)) return; all[(u32)f].add(p); used[(u32)f] = true; }
    }
    for (u32 i = 0; i < 256; ++i) if (used[i]) m.bones.push_back({i, piece(all[i])});
    m.ok = !m.bones.empty(); return;
  }
  const u32 step = d.prim == 5 ? kPiece : 3 * kPiece, over = d.prim == 5 ? 2 : 0;
  for (u32 a = 0; a + over < d.vertices; a += step) {
    Box b; Morph o; for (u32 k = 0; k < 4; ++k) o.lo[k] = 1e30f, o.hi[k] = -1e30f;
    for (u32 i = a; i < std::min(a + step + over, d.vertices); ++i) {
      const u32 v = vertex(i); if (v + st > vb->size || !fetch(vb->mem + v + pos, post, p)) return;
      if (kind == Ground) {                 // packed: x and z in units of 1 / 256, the height in what is left of z and w
        const float ty = truncf(p[1] / 4), tz = truncf(p[2] / 16), h = p[3] * 16 + tz, x = (p[1] - 4 * ty) * 256 + p[0], z = (p[2] - 16 * tz) * 64 + ty; p[0] = x; p[1] = h; p[2] = z;
        if (!fetch(vb->mem + v + mor, mort, q)) return;
        for (u32 k = 0; k < 4; ++k) o.lo[k] = std::min(o.lo[k], q[k]), o.hi[k] = std::max(o.hi[k], q[k]);
      }
      b.add(p);
    }
    m.pieces.push_back(piece(b)); if (kind == Ground) m.morph.push_back(o);
  }
  m.ok = !m.pieces.empty();
}

struct Result { const D3dPart *parts, *gone; u32 n, n_gone; bool all; };   // all: nothing is left out
struct Cutter {
  std::vector<D3dPart> parts, gone; std::unordered_map<u32, const Shader*> known; u64 seen = 0, left = 0; const bool check = getenv("DW6_CULLCHECK"), on = config_int("skip_unseen") != 0;
  static bool outside(const float* pl, const Piece& b) {   // six planes, each x y z w and the sizes of x y z
    for (u32 i = 0; i < 6; ++i, pl += 4) if (pl[0] * b.c[0] + pl[1] * b.c[1] + pl[2] * b.c[2] + pl[3] + fabsf(pl[0]) * b.e[0] + fabsf(pl[1]) * b.e[1] + fabsf(pl[2]) * b.e[2] < 0) return true;
    return false;
  }
  Result cut(const D3dState& s, const D3dDraw& d, Meshes* meshes, u32 ib_serial, u32 vs_serial) {
    const Result whole{nullptr, nullptr, 0, 0, true};
    if (!on || !s.vs || !d.indexed || d.up_vertices || !s.ib || !s.decl || s.freq_on || (d.prim != 4 && d.prim != 5) || !meshes || (s.stream[0].vb->usage | s.ib->usage) & 0x200 || s.rs[136] == 0) return whole;
    auto [k, fresh] = known.try_emplace(vs_serial, nullptr); if (fresh) { const u64 h = shader_hash(s.vs->code); for (auto& x : kShaders) if (x.hash == h) k->second = &x; }
    const Shader* sh = k->second; if (!sh) return whole;
    seen += d.vertices;
    const Key key{ib_serial, s.ib->rev, d.start, d.vertices, s.stream[0].offset, (u32)sh->kind | d.prim << 4 | (sh->kind == Skin ? s.vsb & 3 : 0) << 8, d.base};
    auto [e, made] = meshes->try_emplace(key); Mesh& m = e->second; if (made) build(m, sh->kind, s, d);
    if (!m.ok) return whole;
    // the planes: left, right, bottom, top with some room for half a point, near, far
    float P[24]; const float(*c)[4] = s.vsf + sh->clip; for (u32 i = 0; i < 4; ++i) { const float w = c[3][i] * 1.01f; P[i] = w + c[0][i]; P[4 + i] = w - c[0][i]; P[8 + i] = w + c[1][i]; P[12 + i] = w - c[1][i]; P[16 + i] = c[2][i] + 0.001f * c[3][i]; P[20 + i] = c[3][i] * 1.001f - c[2][i]; }
    if (sh->kind == Skin) {
      const bool palette = s.vsf[sh->world][0] > 0; if (!palette && (s.vsb & 3)) return whole;
      u32 out = 63; for (auto& b : m.bones) {
        const float(*r)[4] = s.vsf + 4 + (palette ? b.index : 0); Piece q; for (u32 i = 0; i < 3; ++i) { q.c[i] = r[i][0] * b.box.c[0] + r[i][1] * b.box.c[1] + r[i][2] * b.box.c[2] + r[i][3]; q.e[i] = fabsf(r[i][0]) * b.box.e[0] + fabsf(r[i][1]) * b.box.e[1] + fabsf(r[i][2]) * b.box.e[2]; }
        for (u32 i = 0; i < 6; ++i) { const float* p = P + 4 * i; if (!(p[0] * q.c[0] + p[1] * q.c[1] + p[2] * q.c[2] + p[3] + fabsf(p[0]) * q.e[0] + fabsf(p[1]) * q.e[1] + fabsf(p[2]) * q.e[2] < 0)) out &= ~(1u << i); }
        if (!out) return whole;
      }
      left += d.vertices; gone.assign(1, {0, d.vertices}); return {nullptr, gone.data(), 0, 1, false};
    }
    if (sh->world >= 0) { const float(*r)[4] = s.vsf + sh->world; for (u32 i = 0; i < 6; ++i) { float* p = P + 4 * i; float q[4]; for (u32 j = 0; j < 4; ++j) q[j] = p[0] * r[0][j] + p[1] * r[1][j] + p[2] * r[2][j] + (j == 3 ? p[3] : 0); memcpy(p, q, 16); } }
    const float *m2 = s.vsf[162], keep = s.vsf[163][0]; const bool ground = sh->kind == Ground; if (ground) for (u32 i = 0; i < 6; ++i) { P[4 * i] *= s.vsf[161][0]; P[4 * i + 1] *= s.vsf[160][0]; P[4 * i + 2] *= s.vsf[161][0]; }
    parts.clear(); gone.clear(); const u32 step = d.prim == 5 ? kPiece : 3 * kPiece, over = d.prim == 5 ? 2 : 0, n = (u32)m.pieces.size(); u32 lost = 0;
    for (u32 i = 0; i < n; ++i) {
      bool out;
      if (ground) {
        Piece b = m.pieces[i]; float a = 127, z = 127; for (u32 j = 0; j < 4; ++j) { const float u = m2[j] * m.morph[i].lo[j], v = m2[j] * m.morph[i].hi[j]; a -= std::max(u, v); z -= std::min(u, v); }
        const float t = 1 - keep, lo = b.c[1] - b.e[1] + std::min(t * a, t * z), hi = b.c[1] + b.e[1] + std::max(t * a, t * z); b.c[1] = (lo + hi) * 0.5f; b.e[1] = (hi - lo) * 0.5f; out = outside(P, b);
      } else out = outside(P, m.pieces[i]);
      const u32 at = i * step, to = std::min(at + step + over, d.vertices); auto& l = out ? gone : parts; if (out) lost += to - at - over;
      if (!l.empty() && l.back().start + l.back().count == at + over) l.back().count = to - l.back().start; else l.push_back({at, to - at});
    }
    if (gone.empty()) return whole;
    left += lost; return {parts.data(), gone.data(), (u32)parts.size(), (u32)gone.size(), false};
  }
};
}  // namespace cull
