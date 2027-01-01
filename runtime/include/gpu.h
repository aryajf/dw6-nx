// What the Direct3D 9 layer tracks and what a GPU backend has to provide.
#pragma once
#include "host.h"

struct D3dLevel { u32 mem, pitch, bytes, w, h; bool dirty, locked; };
struct alignas(64) D3dRes {                             // texture, surface, buffer, shader, declaration, query
  enum Type { Texture, CubeTexture, Surface, VertexBuffer, IndexBuffer, VertexDecl, VertexShader, PixelShader, Query, StateBlock } type;
  u32 guest = 0, usage = 0, format = 0, pool = 0, w = 0, h = 0, size = 0, mem = 0;
  bool dirty = true, sent = false, whole = false; u32 rev = 0; D3dRes* parent = nullptr; void* twin = nullptr;   // up to here one cache line: what every draw reads. sent: a buffer the render thread has
  std::vector<D3dLevel> levels;             // faces * mips
  u32 mips = 1; u32 sub = 0; std::vector<u32> children;
  std::vector<u32> code;                    // shader tokens or declaration elements
  u32 dirty_lo = 0, dirty_hi = 0, lock_lo = 0, lock_hi = 0; void* gpu = nullptr; u32 samples = 0; bool ms = false, ms_dirty = false; void* gpu_ms = nullptr; u32 gw = 0, gh = 0; bool haze = false, sized = false;   // gw, gh: size of the image when it is not w x h (Scale below); twin: see render_thread.cpp; rev counts locks; lock_* is the range of the last one
};
// Anti-aliasing: the game draws the scene into a texture of the screen's size and only then on the screen, so a multisampled back
// buffer would smooth nothing but the menus. Instead the scene itself gets an image with `samples` samples (gpu_ms). It is used from
// a clear of colour and depth on (ms) and averaged into the texture when something reads that (ms_dirty).
struct D3dState {
  u32 rs[256], samp[20][16], tss[8][34]; D3dRes* tex[20]; D3dRes *vs, *ps, *decl, *ib; u32 fvf;
  struct { D3dRes* vb; u32 offset, stride, freq; } stream[16];
  u32 tex_on, stream_on, freq_on;           // one bit for each slot in use: textures 0-15, streams, streams with instancing
  u32 vsb, psb;                             // boolean constants, one bit each
  u32 vs_rev, ps_rev, rs_rev;               // bumped when float constants / render states, viewport or scissor change
  float vsf[256][4], psf[224][4]; D3dRes *rt[4], *ds; u32 viewport[6], scissor[4];
  // what changed since the last draw, for render_thread.cpp: words of rs, samp and tss by index, ranges of vertex and pixel constants
  mutable struct { u32 n; bool all; u16 at[64]; u32 lo[2], hi[2]; } delta;
  void word(u32 i) { if (delta.n < 64) delta.at[delta.n++] = (u16)i; else delta.all = true; }
};
inline D3dRes* ms_owner(D3dRes* r) { return r && r->parent ? r->parent : r; }
// Shaders that write every pixel of the target (D3dRes::whole): nothing that was in it matters and there are no edges in it, so the image
// with several samples is not needed any more. True: other images are to be bound. Not when the depth has several samples: the names and
// life bars over the heads come next, and without a fitting depth they would show through gates and houses.
inline std::atomic<bool> g_ms_off{false};   // the edges are smoothed afterwards (edge_smoothing): several samples as well would be work for nothing
inline bool ms_whole(const D3dState& s) { D3dRes* c = ms_owner(s.rt[0]); if (!c || !s.ps || !s.ps->whole || !c->ms || (s.ds && s.ds->ms)) return false; c->ms = c->ms_dirty = false; return true; }
inline bool ms_clear(const D3dState& s, u32 flags) {   // true: other images are to be bound
  D3dRes *c = ms_owner(s.rt[0]), *z = s.ds; if (!c || !(flags & 1)) return false;
  bool on = !g_ms_off.load(std::memory_order_relaxed) && flags & 2 && z && c->samples && c->samples == z->samples, was = c->ms || (z && z->ms); if (!on && !c->ms) { bool other = z && flags & 2 && z->ms; if (other) z->ms = false; return other; }
  c->ms = on; c->ms_dirty = false; if (z && flags & 2) z->ms = on;
  return on != was || !on;
}
// The water's mirror (256 x 256, one sample) is drawn in between with the depth surface of the scene: ms_clear gives it the image of that
// surface with one sample, and here the scene gets its own back, which still holds what it had.
inline void ms_back(const D3dState& s) { D3dRes *c = ms_owner(s.rt[0]), *z = s.ds; if (c && z && c->ms && !z->ms && z->samples == c->samples) z->ms = true; }
// 2D quads for a viewport that does not start at (0,0), the lower half of the split screen: the game then sets a declaration with
// untransformed positions and one matrix that means "pixels counted from the corner of the viewport" (guest 623770, its only SetTransform).
inline bool in_viewport(const D3dState& s) { return !s.vs && s.decl && s.decl->code.size() > 1 && (s.decl->code[1] >> 16 & 0xFF) != 9; }
// Dynamic resolution: the images the scene is drawn into (size of the screen, or half of it for two players) can be smaller than the
// game believes. The game samples them with coordinates from 0 to 1, so only viewports, scissors and copies have to follow. The size
// changes when the image is cleared; the interface is drawn on the screen itself and stays sharp.
inline std::atomic<float> g_gpu_ms{0}; inline std::atomic<u32> g_scene_pct{100};
struct Scale {
  u32 pct = 100; D3dRes* back = nullptr; bool used = false;   // used: this frame draws the scene, so its size matters
  bool scene(const D3dRes* r) const { return r && back && r != back && !r->haze && (r->usage & 3 || r->format == 75 || r->format == 77 || r->format == 79) && r->mips == 1 && r->type != D3dRes::CubeTexture && r->w == back->w && (r->h == back->h || 2 * r->h == back->h); }
  template <class F> void set(D3dRes* r, u32 p, F drop) { u32 w = p >= 100 ? 0 : (r->w * p / 100) & ~7u, h = w ? (r->h * p / 100) & ~3u : 0; if (r->gw == w) return; drop(r); r->gw = w; r->gh = h; }
  template <class F> void clear(const D3dState& s, u32 flags, F drop) {   // drop: forget the images of a target
    D3dRes *c = ms_owner(s.rt[0]), *z = s.ds; if (!c || s.viewport[0] || s.viewport[1] || s.viewport[2] < c->w || s.viewport[3] < c->h) return;
    bool zs = z && scene(z) && z->h == c->h && z->w == c->w; if (zs && !(flags & 2)) return;   // the colour follows the depth, see fits()
    u32 p = scene(c) ? pct : 100; used |= scene(c); if (zs) set(z, p, drop); if (scene(c) && flags & 1) set(c, p, drop);
  }
  bool fits(const D3dState& s) const { D3dRes *c = ms_owner(s.rt[0]), *z = s.ds; return !scene(c) || !scene(z) || c->h != z->h || c->gw == z->gw || c->ms; }   // false: the colour image has to be made again in the size of the depth
  static float x(const D3dRes* r) { r = r && r->parent ? r->parent : r; return r && r->gw ? (float)r->gw / (float)r->w : 1.0f; }
  static float y(const D3dRes* r) { r = r && r->parent ? r->parent : r; return r && r->gw ? (float)r->gh / (float)r->h : 1.0f; }
  static void rect(const D3dRes* r, const u32* in, u32* out) { u32 all[4] = {0, 0, r->w, r->h}; if (!in) in = all; for (u32 i = 0; i < 4; ++i) out[i] = (u32)((float)in[i] * (i & 1 ? y(r) : x(r)) + 0.5f); }   // left, top, right, bottom
  static bool depth_fits(const D3dState& s) { D3dRes *c = s.rt[0], *z = s.ds; return c && z && (float)z->w * x(z) >= (float)c->w * x(c) && (float)z->h * y(z) >= (float)c->h * y(c) && z->ms == ms_owner(c)->ms; }
};
// Shaders of post.h (D3dRes::sized) are told by the backend how large the pictures really are: only it knows the size of the scene.
// sx, sy: what moves a vertex by half a pixel of the target in this backend.
inline void post_sizes(const D3dState& s, float sx, float sy) {
  if (!s.ps || !s.ps->sized || !s.tex[0]) return;
  D3dState& t = const_cast<D3dState&>(s); const D3dRes* r = s.tex[0]; float w = (float)r->w * Scale::x(r), h = (float)r->h * Scale::y(r), v[4] = {1 / w, 1 / h, w, h}, o[4] = {sx, sy, 0, 0};
  memcpy(t.vsf[0], o, 16); memcpy(t.vsf[1], v, 16); memcpy(t.psf[0], v, 16); ++t.vs_rev; ++t.ps_rev;
}
struct D3dPart { u32 start, count; };       // indices, counted from D3dDraw::start
struct D3dDraw {
  u32 prim, count, start; i32 base; bool indexed; u32 min_index, num_vertices; u32 vertices, up_vertices, up_stride, up_indices, up_index_format;
  const D3dPart* parts; u32 n_parts; const D3dPart* gone; u32 n_gone;   // from cull.h. parts: only these are drawn; gone: what was left out, for the check
};

struct Gpu {
  virtual ~Gpu() {}
  virtual void init(u32 w, u32 h) = 0;
  virtual void draw(const D3dState& s, const D3dDraw& d) = 0;
  virtual void clear(const D3dState& s, u32 flags, u32 color, float z, u32 stencil) = 0;
  virtual void copy(D3dRes* src, const u32* sr, D3dRes* dst, const u32* dr, bool linear) = 0;
  virtual void release(D3dRes* r) = 0;
  virtual void present() = 0;
  virtual void set_back(D3dRes* back) { (void)back; }
  virtual void sync(D3dRes* r) { (void)r; }   // take over the changed contents now
};
void buttons_loaded(D3dRes* r); void buttons_gone(D3dRes* r); void buttons_frame();   // buttons.cpp
Gpu* gpu_async(Gpu* backend);               // the same backend, run by its own thread (render_thread.cpp)
Gpu* gpu_create();                          // null_gpu.cpp or deko_gpu.cpp
u32 d3d_block_bytes(u32 format, bool* compressed);
u64 shader_hash(const std::vector<u32>& code);   // FNV-1a 64 of the tokens, the key used by tools/recomp/sm2glsl.py
