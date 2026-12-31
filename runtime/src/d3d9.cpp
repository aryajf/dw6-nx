// Direct3D 9 as the game sees it: COM objects in guest memory, state tracking, D3DX constant tables.
#include "gpu.h"
#include "overlay.h"
#include "launcher.h"
#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <mutex>

namespace {
constexpr u32 OK = 0, INVALID = 0x8876086C;
// The game creates its device with D3DCREATE_MULTITHREADED, so every method takes this lock. It is almost never contended.
struct DeviceLock {
  std::atomic<u32> owner{0}; u32 depth = 0;
  void lock() { u32 me = cur_thread()->id, z = 0; if (owner.load(std::memory_order_relaxed) == me) { ++depth; return; } for (u32 n = 0; !owner.compare_exchange_weak(z, me, std::memory_order_acquire); z = 0) if (++n > 64) plat_yield(cur_thread() == g_main_thread); depth = 1; }
  void unlock() { if (!--depth) owner.store(0, std::memory_order_release); }
} g_lock;
Gpu* g_gpu; D3dState S; u32 g_dev, g_d3d; D3dRes *g_back, *g_depth; u32 g_params[14];
// A guest object carries the index of its host side at +8.
constexpr u32 kSlots = 1 << 17; void* g_slots[kSlots]; std::vector<u32> g_spare; u32 g_slot_n = 1;
void bind_slot(u32 guest, void* host) { u32 i; if (g_spare.empty()) { if (g_slot_n == kSlots) { host_log("d3d9: too many objects"); plat_exit(3); } i = g_slot_n++; } else { i = g_spare.back(); g_spare.pop_back(); } g_slots[i] = host; wr<u32>(guest + 8, i); }
void* slot(u32 guest) { u32 i = rd<u32>(guest + 8); return i < kSlots ? g_slots[i] : nullptr; }
u64 g_draws, g_frames, g_vertices, g_vertices_all;
D3dRes* g_seen[2048]; D3dRes*& seen(u32 p) { return g_seen[(p >> 4 ^ p >> 15) & 2047]; }   // the way over the guest object costs three cache misses
D3dRes* res(u32 p) {
  if (!p) return nullptr;
  if (D3dRes* r = seen(p); r && r->guest == p) return r;
  D3dRes* r = (D3dRes*)slot(p); return r && r->guest == p ? seen(p) = r : nullptr;
}

// ---- vtables
struct Method { const char* name; u32 nargs; HostFn fn; };
#define LOCK std::lock_guard<DeviceLock> lock_(g_lock)
u32 vtable(const char* itf, const std::vector<Method>& m) {
  u32 t = guest_alloc((u32)m.size() * 4);
  for (u32 i = 0; i < m.size(); ++i) wr<u32>(t + 4 * i, host_register((std::string(itf) + "::" + m[i].name).c_str(), m[i].fn, m[i].nargs));
  return t;
}
u32 object(u32 vt) { u32 p = guest_alloc(16); wr<u32>(p, vt); wr<u32>(p + 4, 1); return p; }
u32 addref(Args a) { LOCK; u32 n = rd<u32>(a(0) + 4) + 1; wr<u32>(a(0) + 4, n); return n; }
u32 nointerface(Args a) { wr<u32>(a(2), a(0)); addref(a); return OK; }
u32 ok(Args) { return OK; }
u32 zero(Args) { return 0; }
void post_gone(D3dRes* r);
void destroy(D3dRes* r) {
  buttons_gone(r); post_gone(r);
  if (g_gpu) g_gpu->release(r);
  if (seen(r->guest) == r) seen(r->guest) = nullptr;
  for (u32 c : r->children) if (D3dRes* k = res(c)) destroy(k);
  if (!r->parent) for (auto& l : r->levels) guest_free(l.mem);
  guest_free(r->mem); { u32 i = rd<u32>(r->guest + 8); g_slots[i] = nullptr; g_spare.push_back(i); wr<u32>(r->guest + 8, 0); } guest_free(r->guest); delete r;
}
bool bound(D3dRes* r) {
  for (auto* t : S.tex) if (t == r) return true;
  for (auto& s : S.stream) if (s.vb == r) return true;
  for (auto* t : S.rt) if (t == r || (t && t->parent == r)) return true;
  return S.vs == r || S.ps == r || S.decl == r || S.ib == r || S.ds == r || (S.ds && S.ds->parent == r);
}
std::vector<D3dRes*> g_dying;              // released by the game while still bound
u32 release(Args a) {
  LOCK; u32 n = rd<u32>(a(0) + 4); if (n) --n; wr<u32>(a(0) + 4, n);
  if (!n) if (D3dRes* r = res(a(0)); r && !r->parent && r != g_back && r != g_depth) { if (bound(r)) g_dying.push_back(r); else destroy(r); }
  return n;
}
void reap() { for (size_t i = 0; i < g_dying.size();) { D3dRes* r = g_dying[i]; if (rd<u32>(r->guest + 4)) {} else if (bound(r)) { ++i; continue; } else destroy(r); g_dying.erase(g_dying.begin() + (long)i); } }
D3dRes* make(D3dRes::Type t, u32 vt) { D3dRes* r = new D3dRes{t}; r->guest = object(vt); bind_slot(r->guest, r); return r; }
u32 vt_tex, vt_cube, vt_surf, vt_vb, vt_ib, vt_decl, vt_sh, vt_query, vt_state, vt_ct;

void level(D3dRes* r, u32 w, u32 h, bool mem) {
  bool bc; u32 b = d3d_block_bytes(r->format, &bc); D3dLevel l{};
  l.w = w; l.h = h; l.pitch = bc ? std::max(1u, (w + 3) / 4) * b : (w * b + 3) & ~3u; l.bytes = l.pitch * (bc ? std::max(1u, (h + 3) / 4) : h);
  if (mem) l.mem = guest_alloc(l.bytes);
  r->levels.push_back(l);
}
u32 lock_level(D3dRes* r, u32 i, u32 out, u32 rect, u32 flags) {
  if (!r || i >= r->levels.size()) return INVALID;
  D3dLevel& l = r->levels[i]; if (!l.mem) l.mem = guest_alloc(l.bytes); if (!l.mem) return 0x8007000E;
  bool bc; u32 b = d3d_block_bytes(r->format, &bc), off = 0;
  if (rect) { u32 x = rd<u32>(rect), y = rd<u32>(rect + 4); off = bc ? y / 4 * l.pitch + x / 4 * b : y * l.pitch + x * b; }
  wr<u32>(out, l.pitch); wr<u32>(out + 4, l.mem + off); l.locked = !(flags & 0x10); if (l.locked) l.dirty = r->dirty = true;
  return OK;
}
u32 unlock_level(D3dRes* r, u32 i) { if (r && i < r->levels.size() && r->levels[i].locked) { r->levels[i].locked = false; r->levels[i].dirty = r->dirty = true; if (!i) buttons_loaded(r); } return OK; }
// A buffer changes between Lock and Unlock. It counts as changed at both ends: another thread may draw with it in between.
void touch(D3dRes* r) {
  if (r->lock_hi <= r->lock_lo) return;
  r->dirty_lo = r->dirty ? std::min(r->dirty_lo, r->lock_lo) : r->lock_lo; r->dirty_hi = r->dirty ? std::max(r->dirty_hi, r->lock_hi) : r->lock_hi; r->dirty = true; ++r->rev;
}
void surf_desc(D3dRes* r, const D3dLevel& l, u32 p, u32 type) { u32 d[8] = {r->format, type, r->usage, r->pool, 0, 0, l.w, l.h}; memcpy(g_mem + p, d, 32); }
D3dRes* surface_of(D3dRes* t, u32 i) {
  if (i >= t->levels.size()) return nullptr;
  if (t->children.empty()) t->children.resize(t->levels.size());
  if (!t->children[i]) { D3dRes* s = make(D3dRes::Surface, vt_surf); s->parent = t; s->sub = i; s->format = t->format; s->usage = t->usage; s->pool = t->pool; s->w = t->levels[i].w; s->h = t->levels[i].h; wr<u32>(s->guest + 4, 0); t->children[i] = s->guest; }
  return res(t->children[i]);
}
u32 give(u32 out, D3dRes* r) { wr<u32>(out, r ? r->guest : 0); if (r) wr<u32>(r->guest + 4, rd<u32>(r->guest + 4) + 1); return r ? OK : INVALID; }
// See ms_clear in gpu.h. The game only knows 4 samples; msaa=2 in the ini uses 2, which costs the GPU less.
u32 samples(u32 w, u32 h) { return g_params[4] < 2 || !g_back || w != g_back->w || h != g_back->h ? 0 : config_int("msaa") == 2 ? 2 : 4; }
D3dRes* new_surface(u32 w, u32 h, u32 fmt, u32 usage, u32 pool) { D3dRes* s = make(D3dRes::Surface, vt_surf); s->w = w; s->h = h; s->format = fmt; s->usage = usage; s->pool = pool; level(s, w, h, false); return s; }

// ---- caps of a shader model 3 card
void caps(u32 p) {
  memset(g_mem + p, 0, 304); auto set = [&](u32 i, u32 v) { wr<u32>(p + 4 * i, v); }; auto setf = [&](u32 i, float v) { wr<float>(p + 4 * i, v); };
  set(0, 1); set(2, 0x00020000); set(3, 0xE0020000); set(4, 0x00000320); set(5, 0x80000001); set(6, 1); set(7, 0x0019BFF0 | 0x00100000);
  set(8, 0x000FCFF2); set(9, 0x07736191 | 0x1000000); set(10, 0xFF); set(11, 0x3FFF); set(12, 0x3FFF); set(13, 0xFF); set(14, 0x00084208); set(15, 0x0001ECC5);
  set(16, 0x07030700); set(17, 0x03030300); set(18, 0x03030300); set(19, 0x3F); set(20, 0x3F); set(21, 0x1F); set(22, 8192); set(23, 8192); set(24, 2048); set(25, 8192); set(26, 8192); set(27, 16);
  setf(28, 1e10f); setf(29, -32768); setf(30, -32768); setf(31, 32768); setf(32, 32768); setf(33, 0); set(34, 0x1FF); set(35, 0x00100008); set(36, 0x03FEFFFF); set(37, 8); set(38, 8);
  set(39, 0x0000013B | 0x40); set(40, 8); set(41, 6); set(42, 4); set(43, 0); setf(44, 8192); set(45, 0x555555); set(46, 0xFFFFFF); set(47, 16); set(48, 255);
  set(49, 0xFFFE0300); set(50, 256); set(51, 0xFFFF0300); setf(52, 65504.0f); set(53, 0x51); set(57, 0); set(58, 1); set(59, 0x3FF); set(60, 4);
  set(61, 0x03030700); set(62, 1); set(63, 24); set(64, 32); set(65, 4); set(66, 0x1F); set(67, 24); set(68, 32); set(69, 4); set(70, 512); set(71, 0x03030300); set(72, 0x7FFFFFFF); set(73, 0x7FFFFFFF); set(74, 32768); set(75, 32768);
}
void mode(u32 p) { bool hd = config_int("resolution") >= 1080; u32 m[4] = {hd ? 1920u : 1280u, hd ? 1080u : 720u, 60, 22}; memcpy(g_mem + p, m, 16); }

// ---- D3DX constant table
struct Const { u32 set, reg, count, cls, type, rows, cols, elems, def, cookie, name_mem; bool bones; std::string name; };
struct Table { std::vector<Const> c; bool pixel; u32 n; };
Table* table(u32 p) { return (Table*)slot(p); }
constexpr u32 kCookie = 0x4B4F4F43;        // a constant's handle is a guest block: mark, constant, element, its own address
Const* find(Table* t, u32 h, u32* elem) {
  *elem = 0; if (!h) return nullptr;
  if (rd<u32>(h) == kCookie && rd<u32>(h + 12) == h) { *elem = rd<u32>(h + 8); u32 i = rd<u32>(h + 4); return i < t->n ? &t->c[i] : nullptr; }
  std::string n = guest_str(h); if (size_t b = n.find('['); b != std::string::npos) { *elem = (u32)atoi(n.c_str() + b + 1); n.resize(b); }
  for (auto& c : t->c) if (c.name == n || (c.name[0] == '$' && c.name.substr(1) == n)) return &c;
  return nullptr;
}
u32 cookie(u32 idx, u32 elem) { static std::map<std::pair<u32, u32>, u32> m; u32& k = m[{idx, elem}]; if (!k) { k = guest_alloc(16); wr<u32>(k, kCookie); wr<u32>(k + 4, idx); wr<u32>(k + 8, elem); wr<u32>(k + 12, k); } return k; }
void put(bool pixel, u32 reg, const void* v, u32 n) {   // constants that stay the same cost no upload
  u32 max = pixel ? 224 : 256; if (reg >= max) return;
  float* to = pixel ? S.psf[reg] : S.vsf[reg]; u32 end = std::min(reg + n, max); n = 16 * (end - reg); if (memcmp(to, v, n)) { memcpy(to, v, n); auto& d = S.delta; d.lo[pixel] = std::min(d.lo[pixel], reg); d.hi[pixel] = std::max(d.hi[pixel], end); ++(pixel ? S.ps_rev : S.vs_rev); }
}
void put_regs(Table* t, u32 reg, const float* v, u32 n) { put(t->pixel, reg, v, n); }
// Bone matrices (3 rows each) of one model lie close together: over two battles the axes were 0.82 to 1.02 long and no bone was
// more than 490 units from the first. A broken one stretches the model across the screen, so it gets the place of a good
// neighbour, and the log says what was wrong with it.
// The common case, four rows at a time and a little stricter: true means every bone is fine.
bool fine_bones(const float* m, u32 n) {
  typedef float V __attribute__((vector_size(16))); typedef i32 I __attribute__((vector_size(16)));
  auto four = [](const float* p) { V v; memcpy(&v, p, 16); return v; }; const float* end = m + 12 * n; float a = m[3], b = m[7], c = m[11]; u32 k = 0;
  const V ref[3] = {{a, b, c, a}, {b, c, a, b}, {c, a, b, c}}; I good{-1, -1, -1, -1};
  for (const float* p = m;; p += 16, k = k == 2 ? 0 : k + 1) {
    if (p + 16 > end) { if (p >= end) break; if (n < 2) return false; k = (u32)(end - 16 - m) / 4 % 3; p = end - 16; }   // the last rows once more
    V r0 = four(p), r1 = four(p + 4), r2 = four(p + 8), r3 = four(p + 12), t0 = __builtin_shufflevector(r0, r1, 0, 4, 1, 5), t1 = __builtin_shufflevector(r2, r3, 0, 4, 1, 5), t2 = __builtin_shufflevector(r0, r1, 2, 6, 3, 7), t3 = __builtin_shufflevector(r2, r3, 2, 6, 3, 7);
    V x = __builtin_shufflevector(t0, t1, 0, 1, 4, 5), y = __builtin_shufflevector(t0, t1, 2, 3, 6, 7), z = __builtin_shufflevector(t2, t3, 0, 1, 4, 5), e = __builtin_shufflevector(t2, t3, 2, 3, 6, 7) - ref[k], l = x * x + y * y + z * z;
    good &= (I)(l <= 16.0f) & (I)(l > 0.0f) & (I)(e * e <= 740000.0f); if (p + 16 == end) break;
  }
  return good[0] & good[1] & good[2] & good[3];
}
const float* check_bones(const float* m, u32 n, u32 src) {
  auto fine = [&](const float* b, const float* ref) {
    float d = 0; bool any = false;
    for (u32 r = 0; r < 3; ++r) { const float* w = b + 4 * r; float l = w[0] * w[0] + w[1] * w[1] + w[2] * w[2], e = w[3] - ref[r]; if (!(l <= 16.0f)) return false; any |= l > 0 || w[3] != 0; d += e * e; }
    return any && d <= 1500.0f * 1500.0f;
  };
  const float first[3] = {m[3], m[7], m[11]}; if (fine_bones(m, n)) return m;
  bool ok = true; for (u32 b = 0; b < n && ok; ++b) ok = fine(m + 12 * b, first);
  if (ok) return m;
  static float fixed[256 * 4]; if (n > 85) return m;
  float mid[3], v[85]; for (u32 r = 0; r < 3; ++r) { u32 k = 0; for (u32 b = 0; b < n; ++b) if (float t = m[12 * b + 4 * r + 3]; t - t == 0) v[k++] = t; if (!k) return m; std::nth_element(v, v + k / 2, v + k); mid[r] = v[k / 2]; }
  memcpy(fixed, m, 48 * n); const float* good = nullptr; for (u32 b = 0; b < n && !good; ++b) if (fine(m + 12 * b, mid)) good = m + 12 * b;
  if (!good) return m;
  static u32 told = 0; u32 bad = 0;
  for (u32 b = 0; b < n; ++b) if (const float* w = m + 12 * b; !fine(w, mid)) {
    if (told < 40 && !bad++) { ++told; host_log("bones: %u of %u at %08x, frame %u: %g %g %g %g | %g %g %g %g | %g %g %g %g, the others are near %g %g %g", b, n, src + 48 * b, g_presents, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], mid[0], mid[1], mid[2]); }
    memcpy(fixed + 12 * b, b ? fixed + 12 * (b - 1) : good, 48); if (!fine(fixed + 12 * b, mid)) memcpy(fixed + 12 * b, good, 48);
  }
  return fixed;
}
u32 set_vectors(Args a, u32 comps, u32 n) {
  LOCK; Table* t = table(a(0)); u32 e; Const* c = find(t, a(2), &e); if (!c) return INVALID; if (c->set != 2) return OK;
  u32 src = a(3); if (comps == 4) { if (e < c->count) { n = std::min(n, c->count - e); const void* v = g_mem + src; if (c->bones && n >= 6 && n % 3 == 0) v = check_bones((const float*)v, n / 3, src); put(t->pixel, c->reg + e, v, n); } return OK; }
  for (u32 i = e, k = 0; i < c->count && k < n; ++i) { float v[4] = {}; u32 take = std::min(comps == 1 ? std::max(1u, c->cols) : 4u, comps == 1 ? n - k : 4u); for (u32 j = 0; j < take; ++j) v[j] = rd<float>(src + 4 * (comps == 1 ? k + j : 4 * k + j)); put_regs(t, c->reg + i, v, 1); k += comps == 1 ? take : 1; }
  return OK;
}
void put_bool(u32& bits, u32 reg, u32 v) { if (reg < 32) bits = (bits & ~(1u << reg)) | (v ? 1u : 0u) << reg; }
// SetBool / SetInt: the value lands in the register file the constant lives in. Integer registers are unused by this game's shaders.
u32 set_ints(Args a, bool array) {
  LOCK; Table* t = table(a(0)); u32 e; Const* c = find(t, a(2), &e); if (!c) return INVALID;
  for (u32 i = 0, n = array ? a(4) : 1; i < n && e + i < c->count; ++i) { u32 v = array ? rd<u32>(a(3) + 4 * i) : a(3); if (c->set == 0) put_bool(t->pixel ? S.psb : S.vsb, c->reg + e + i, v); else if (c->set == 2) { float f[4] = {(float)(i32)v}; put_regs(t, c->reg + e + i, f, 1); } }
  return OK;
}
u32 set_matrices(Args a, u32 n, bool transpose, bool pointers) {
  LOCK; Table* t = table(a(0)); u32 e; Const* c = find(t, a(2), &e); if (!c) return INVALID; if (c->set != 2) return OK;
  bool columns = (c->cls == 3) != transpose; u32 per = c->cls == 3 ? c->cols : c->rows; if (!per) per = 4;
  for (u32 m = 0; m < n && (e + m) * per < c->count; ++m) {
    u32 src = pointers ? rd<u32>(a(3) + 4 * m) : a(3) + 64 * m; float in[4][4], out[4][4]; memcpy(in, g_mem + src, 64);
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) out[i][j] = columns ? in[j][i] : in[i][j];
    u32 at = (e + m) * per; put_regs(t, c->reg + at, out[0], std::min(per, c->count - at));
  }
  return OK;
}
u32 table_new(u32 code) {
  Table* t = new Table{}; t->pixel = rd<u32>(code) >> 16 == 0xFFFF; u32 p = code + 4;
  while (rd<u32>(p) != 0xFFFF) {
    u32 k = rd<u32>(p); if ((k & 0xFFFF) != 0xFFFE) { p += 4 + 4 * ((k >> 24) & 15); continue; }
    u32 len = 4 * ((k >> 16) & 0x7FFF);
    if (rd<u32>(p + 4) == 0x42415443) {
      u32 b = p + 8, n = rd<u32>(b + 12), info = b + rd<u32>(b + 16);
      for (u32 i = 0; i < n; ++i, info += 20) {
        u32 ty = b + rd<u32>(info + 12), d = rd<u32>(info + 16);
        Const c{rd<u16>(info + 4), rd<u16>(info + 6), rd<u16>(info + 8), rd<u16>(ty), rd<u16>(ty + 2), rd<u16>(ty + 4), rd<u16>(ty + 6), rd<u16>(ty + 8), d ? b + d : 0, 0, 0, false, guest_str(b + rd<u32>(info))};
        c.name_mem = guest_alloc((u32)c.name.size() + 1); memcpy(g_mem + c.name_mem, c.name.c_str(), c.name.size() + 1); c.bones = !t->pixel && c.name == "mL2W"; t->c.push_back(c); t->n = (u32)t->c.size();
      }
    }
    p += 4 + len;
  }
  for (u32 i = 0; i < t->c.size(); ++i) t->c[i].cookie = cookie(i, 0);
  u32 o = object(vt_ct); bind_slot(o, t); return o;
}

void bit(u32& mask, u32 i, bool on) { mask = (mask & ~(1u << i)) | (u32)on << i; }
D3dDraw base_draw(u32 prim, u32 count) { D3dDraw d{}; d.prim = prim; d.count = count; return d; }
u32 prim_vertices(u32 prim, u32 n) { switch (prim) { case 1: return n; case 2: return 2 * n; case 3: return n + 1; case 4: return 3 * n; default: return n + 2; } }

// Menus such as SELECT STORY lay some sixty big, soft smoke pictures over each other, each blended into the whole screen. They are
// enlarged so much that half the resolution shows the same, so a long run of them is collected in a picture of a quarter of the
// pixels (colour times coverage, and coverage) and that is blended into the screen once. A run is recognised by the frame before.
struct Haze {
  D3dRes *tex = nullptr, *surf = nullptr; bool in = false; u32 quad = 0, runs = 0, n = 0; float area = 0; bool open = false, worth[8] = {}; D3dRes* seen[4] = {};
  static void word(u32 i, u32 v) { if (S.rs[i] != v) { S.rs[i] = v; S.word(i); } }
  static void put(u32& at, u32 v) { if (at != v) { at = v; S.word((u32)(&at - (u32*)&S)); } }
  // One draw of pretransformed, enlarged pictures with ordinary blending? Adds the screens it covers to `area`.
  bool soft(const D3dDraw& d) {
    if (S.vs || S.ps || S.rt[0] != g_back || !S.tex[0] || S.tex_on != 1 || !d.indexed || d.up_vertices || d.prim != 4 || d.num_vertices > 64 || d.vertices * 2 != d.num_vertices * 3 || S.stream_on != 1 || S.stream[0].stride != 28) return false;
    if (!S.decl || S.decl->code.size() < 6 || (S.decl->code[1] >> 16 & 0xFF) != 9 || (S.decl->code[5] >> 16 & 0xFF) != 5) return false;
    if (S.rs[27] != 1 || S.rs[19] != 5 || S.rs[20] != 6 || S.rs[171] != 1 || S.rs[206] || S.rs[168] != 15 || S.rs[174] || S.rs[28] || S.tss[0][1] != 4 || S.tss[0][4] != 4 || S.tss[1][1] > 1) return false;
    float w = (float)g_back->w, h = (float)g_back->h, tw = (float)S.tex[0]->w, th = (float)S.tex[0]->h, sum = 0, most = std::find(seen, seen + 4, S.tex[0]) != seen + 4 ? 1.5f : 0.6f;   // smaller copies of a picture already in the run belong to it
    if (S.viewport[0] || S.viewport[1] || S.viewport[2] != g_back->w || S.viewport[3] != g_back->h) return false;
    for (u32 q = 0; q < d.num_vertices; q += 4) {
      float v[4][7]; memcpy(v, g_mem + S.stream[0].vb->mem + S.stream[0].offset + (u32)(d.base + (i32)(d.min_index + q)) * 28, sizeof v); float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
      for (auto& p : v) for (u32 k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
      for (u32 k = 1; k < 3; ++k) { float px = hypotf(v[k][0] - v[0][0], v[k][1] - v[0][1]), tx = hypotf((v[k][5] - v[0][5]) * tw, (v[k][6] - v[0][6]) * th); if (v[k][2] != 0 || tx > most * px) return false; }
      sum += std::max(0.0f, std::min(hi[0], w) - std::max(lo[0], 0.0f)) * std::max(0.0f, std::min(hi[1], h) - std::max(lo[1], 0.0f));
    }
    if (most < 1) { for (u32 i = 3; i; --i) seen[i] = seen[i - 1]; seen[0] = S.tex[0]; }
    area += sum / (w * h); return true;
  }
  void begin() {
    if (tex && (tex->w != g_back->w || tex->h != g_back->h)) { destroy(tex); tex = nullptr; }
    if (!tex) {
      tex = make(D3dRes::Texture, vt_tex); tex->w = g_back->w; tex->h = g_back->h; tex->format = 21; tex->usage = 1; tex->haze = true; tex->gw = tex->w / 2; tex->gh = tex->h / 2; level(tex, tex->w, tex->h, false); surf = surface_of(tex, 0);
      host_log("haze: soft layers of the menus are drawn at %ux%u", tex->gw, tex->gh);
    }
    decl = S.decl; memcpy(full, S.viewport, sizeof full); in = true; into([] { g_gpu->clear(S, 1, 0, 1, 0); });
  }
  template <class F> void into(F f) {       // the same state, but drawing into the small picture and counting coverage in its alpha
    D3dRes* ds = S.ds; u32 old[3] = {S.rs[207], S.rs[208], S.rs[209]}; S.rt[0] = surf; S.ds = nullptr; word(206u, 1); word(207u, 2); word(208u, 6); word(209u, 1); ++S.rs_rev;
    f(); S.rt[0] = g_back; S.ds = ds; word(206u, 0); word(207u, old[0]); word(208u, old[1]); word(209u, old[2]); ++S.rs_rev;
  }
  void draw(const D3dDraw& d) {
    static const bool on = config_int("light_haze") != 0; if (!on) return g_gpu->draw(S, d);
    if (!soft(d)) { end(); return g_gpu->draw(S, d); }
    if (!open) { open = true; n = 0; if (runs < 8 && worth[runs]) begin(); }
    ++n; if (in) into([&] { g_gpu->draw(S, d); }); else g_gpu->draw(S, d);
  }
  void end() {                              // before anything else reaches the backend
    area = open ? area : 0; for (auto& t : seen) t = nullptr;
    if (!open) return;
    if (runs < 8) worth[runs] = area >= 3 && n >= 8; ++runs; open = false; area = 0; if (!in) return;
    in = false; float w = (float)g_back->w, h = (float)g_back->h, white; u32 one = ~0u; memcpy(&white, &one, 4); if (!quad) quad = guest_alloc(112);
    const float v[4][7] = {{-0.5f, -0.5f, 0, 1, white, 0, 0}, {w - 0.5f, -0.5f, 0, 1, white, 1, 0}, {-0.5f, h - 0.5f, 0, 1, white, 0, 1}, {w - 0.5f, h - 0.5f, 0, 1, white, 1, 1}}; memcpy(g_mem + quad, v, 112);
    // S already holds the state of the draw that ended the run; everything this one needs is set and put back
    D3dState keep = S;
    S.vs = S.ps = nullptr; S.decl = decl; S.rt[0] = g_back; S.ds = nullptr; for (auto& t : S.tex) t = nullptr; S.tex[0] = tex; S.tex_on = 1; memcpy(S.viewport, full, sizeof full); ++S.rs_rev;
    static const u32 rs[][2] = {{7, 0}, {14, 0}, {15, 0}, {19, 2}, {20, 6}, {22, 1}, {27, 1}, {28, 0}, {168, 15}, {171, 1}, {174, 0}, {206, 0}}; for (auto& r : rs) word(r[0], r[1]);
    for (u32 k : {1u, 2u}) put(S.samp[0][k], 3); for (u32 k : {5u, 6u}) put(S.samp[0][k], 2); put(S.samp[0][7], 0);
    static const u32 ts[][2] = {{1, 4}, {2, 2}, {3, 0}, {4, 4}, {5, 2}, {6, 0}, {11, 0}, {24, 0}}; for (auto& t : ts) put(S.tss[0][t[0]], t[1]); put(S.tss[1][1], 1); put(S.tss[1][4], 1);
    D3dDraw d{}; d.prim = 5; d.count = 2; d.vertices = d.num_vertices = 4; d.up_vertices = quad; d.up_stride = 28; g_gpu->draw(S, d);
    S.vs = keep.vs; S.ps = keep.ps; S.decl = keep.decl; S.rt[0] = keep.rt[0]; S.ds = keep.ds; memcpy(S.tex, keep.tex, sizeof S.tex); S.tex_on = keep.tex_on; memcpy(S.viewport, keep.viewport, sizeof S.viewport); ++S.rs_rev;
    for (auto& r : rs) word(r[0], keep.rs[r[0]]);
    for (u32 k : {1u, 2u, 5u, 6u, 7u}) put(S.samp[0][k], keep.samp[0][k]);
    for (auto& t : ts) put(S.tss[0][t[0]], keep.tss[0][t[0]]); put(S.tss[1][1], keep.tss[1][1]); put(S.tss[1][4], keep.tss[1][4]);
  }
  void frame() { end(); for (; runs < 8; ++runs) worth[runs] = false; runs = 0; }
  D3dRes* decl = nullptr; u32 full[6] = {};
} g_haze;
// Everything but the targets, taken or put back.
void keep_state(D3dState& k, bool back) {
  if (!back) { k = S; return; }
  const u32 *a = (const u32*)&k, *b = (const u32*)&S; constexpr u32 words = 256 + 20 * 16 + 8 * 34;   // rs, samp and tss
  for (u32 i = 0; i < words; ++i) if (a[i] != b[i]) S.word(i);
  memcpy((void*)&S, (const void*)&k, 4 * words);
  for (u32 i = 0; i < 256; ++i) if (memcmp(S.vsf[i], k.vsf[i], 16)) put(false, i, k.vsf[i], 1);
  for (u32 i = 0; i < 224; ++i) if (memcmp(S.psf[i], k.psf[i], 16)) put(true, i, k.psf[i], 1);
  memcpy(S.tex, k.tex, sizeof S.tex); memcpy((void*)S.stream, (const void*)k.stream, sizeof S.stream); S.vs = k.vs; S.ps = k.ps; S.decl = k.decl; S.ib = k.ib; S.fvf = k.fvf;
  S.tex_on = k.tex_on; S.stream_on = k.stream_on; S.freq_on = k.freq_on; S.vsb = k.vsb; S.psb = k.psb; memcpy(S.viewport, k.viewport, sizeof S.viewport); memcpy(S.scissor, k.scissor, sizeof S.scissor); ++S.rs_rev;
}
#include "post.h"
void post_gone(D3dRes* r) { g_post.gone(r); }
void draw(const D3dDraw& d) { ++g_draws; g_vertices += d.vertices; if (d.count && !g_post.light(d) && !g_post.draw(d)) g_haze.draw(d); }
void defaults(u32 w, u32 h) {
  static u32 rev = 1; memset(&S, 0, sizeof S); S.delta.all = true; S.vs_rev = S.ps_rev = S.rs_rev = rev += 0x1000000; auto one = [](float f) { u32 u; memcpy(&u, &f, 4); return u; };
  static const u32 v[][2] = {{7, 1}, {8, 3}, {9, 2}, {14, 1}, {15, 0}, {16, 1}, {19, 2}, {20, 1}, {22, 3}, {23, 4}, {25, 8}, {53, 1}, {54, 1}, {55, 1}, {56, 8}, {58, ~0u}, {59, ~0u}, {60, ~0u}, {136, 1}, {137, 1}, {161, 1}, {162, ~0u}, {168, 15}, {171, 1}, {186, 1}, {187, 1}, {188, 1}, {189, 8}, {190, 15}, {191, 15}, {192, 15}, {193, ~0u}, {207, 2}, {208, 1}, {209, 1}};
  for (auto& x : v) S.rs[x[0]] = x[1];
  S.rs[37] = one(1); S.rs[38] = one(1); S.rs[154] = one(1); S.rs[166] = one(64);
  for (auto& s : S.samp) { s[1] = s[2] = s[3] = 1; s[5] = s[6] = 1; s[10] = 1; }
  for (auto& s : S.stream) s.freq = 1;
  S.rt[0] = g_back; S.ds = g_depth; u32 vp[6] = {0, 0, w, h, 0, one(1)}; memcpy(S.viewport, vp, 24); S.scissor[2] = w; S.scissor[3] = h;
}
void read_params(u32 p) {
  memcpy(g_params, g_mem + p, 56); u32 w = g_params[0] ? g_params[0] : 1280, h = g_params[1] ? g_params[1] : 720;
  host_log("d3d9: device %ux%u format %u msaa %u depth %u interval %x", w, h, g_params[2], g_params[4], g_params[10], g_params[13]);
  if (!g_back || g_back->w != w || g_back->h != h) {
    for (D3dRes* r : {g_back, g_depth}) if (r && g_gpu) g_gpu->release(r);   // only the GPU memory: the game may still hold the object
    g_back = new_surface(w, h, 21, 1, 0); g_depth = new_surface(w, h, 75, 2, 0);
  }
  defaults(w, h); g_gpu->set_back(g_back);
}

std::vector<Method> device_methods();
// State blocks: only the energy flames of the mod use them, one after the other, so one copy is enough. The targets do not belong to it.
void state_block(bool back) { static D3dState k; static bool have = false; if (back && !have) return; keep_state(k, back); have = !back; }
void open_gpu() { if (!g_gpu) { g_gpu = gpu_create(); if (config_int("render_thread")) g_gpu = gpu_async(g_gpu); } }
void build_tables() {
  if (vt_tex) return;
  auto unk = [](std::vector<Method> m) { std::vector<Method> r = {{"QueryInterface", 3, nointerface}, {"AddRef", 1, addref}, {"Release", 1, release}}; r.insert(r.end(), m.begin(), m.end()); return r; };
  auto resm = [&](std::vector<Method> m) { std::vector<Method> r = {{"GetDevice", 2, [](Args a) -> u32 { wr<u32>(a(1), g_dev); return OK; }}, {"SetPrivateData", 5, ok}, {"GetPrivateData", 4, ok}, {"FreePrivateData", 2, ok}, {"SetPriority", 2, zero}, {"GetPriority", 1, zero}, {"PreLoad", 1, zero}, {"GetType", 1, [](Args a) -> u32 { static const u32 t[] = {3, 5, 1, 6, 7}; D3dRes* r = res(a(0)); return r && r->type < 5 ? t[r->type] : 0; }}}; r.insert(r.end(), m.begin(), m.end()); return unk(r); };
  std::vector<Method> tail = {{"SetLOD", 2, zero}, {"GetLOD", 1, zero}, {"GetLevelCount", 1, [](Args a) -> u32 { return res(a(0))->mips; }}, {"SetAutoGenFilterType", 2, ok}, {"GetAutoGenFilterType", 1, [](Args) -> u32 { return 2; }}, {"GenerateMipSubLevels", 1, zero},
      {"GetLevelDesc", 3, [](Args a) -> u32 { D3dRes* r = res(a(0)); if (a(1) >= r->mips) return INVALID; surf_desc(r, r->levels[a(1)], a(2), 1); return OK; }}};
  auto tex = tail, cube = tail;
  tex.insert(tex.end(), {{"GetSurfaceLevel", 3, [](Args a) -> u32 { LOCK; return give(a(2), surface_of(res(a(0)), a(1))); }}, {"LockRect", 5, [](Args a) -> u32 { LOCK; return lock_level(res(a(0)), a(1), a(2), a(3), a(4)); }}, {"UnlockRect", 2, [](Args a) -> u32 { LOCK; return unlock_level(res(a(0)), a(1)); }}, {"AddDirtyRect", 2, ok}});
  cube.insert(cube.end(), {{"GetCubeMapSurface", 4, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); return give(a(3), surface_of(r, a(1) * r->mips + a(2))); }}, {"LockRect", 6, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); return lock_level(r, a(1) * r->mips + a(2), a(3), a(4), a(5)); }}, {"UnlockRect", 3, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); return unlock_level(r, a(1) * r->mips + a(2)); }}, {"AddDirtyRect", 3, ok}});
  vt_tex = vtable("Texture9", resm(tex)); vt_cube = vtable("CubeTexture9", resm(cube));
  vt_surf = vtable("Surface9", resm({{"GetContainer", 3, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); return give(a(2), r->parent); }},
      {"GetDesc", 2, [](Args a) -> u32 { D3dRes* r = res(a(0)); D3dRes* t = r->parent ? r->parent : r; surf_desc(r, t->levels[r->sub], a(1), 1); return OK; }},
      {"LockRect", 4, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); return lock_level(r->parent ? r->parent : r, r->sub, a(1), a(2), a(3)); }}, {"UnlockRect", 1, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); return unlock_level(r->parent ? r->parent : r, r->sub); }}, {"GetDC", 2, [](Args) -> u32 { return INVALID; }}, {"ReleaseDC", 2, ok}}));
  std::vector<Method> buf = {{"Lock", 5, [](Args a) -> u32 { LOCK; D3dRes* r = res(a(0)); u32 off = a(1), n = a(2) ? a(2) : r->size - off; wr<u32>(a(3), r->mem + off); r->lock_lo = off; r->lock_hi = a(4) & 0x10 ? off : off + n; touch(r); return OK; }}, {"Unlock", 1, [](Args a) -> u32 { LOCK; touch(res(a(0))); return OK; }},
      {"GetDesc", 2, [](Args a) -> u32 { D3dRes* r = res(a(0)); u32 d[6] = {r->format, r->type == D3dRes::VertexBuffer ? 6u : 7u, r->usage, r->pool, r->size, 0}; memcpy(g_mem + a(1), d, r->type == D3dRes::VertexBuffer ? 24 : 20); return OK; }}};
  vt_vb = vtable("VertexBuffer9", resm(buf)); vt_ib = vtable("IndexBuffer9", resm(buf));
  Method getdev = {"GetDevice", 2, [](Args a) -> u32 { wr<u32>(a(1), g_dev); return OK; }};
  Method code = {"GetFunction", 3, [](Args a) -> u32 { D3dRes* r = res(a(0)); u32 n = (u32)r->code.size() * 4; if (a(1)) memcpy(g_mem + a(1), r->code.data(), std::min(n, rd<u32>(a(2)))); wr<u32>(a(2), n); return OK; }};
  vt_decl = vtable("VertexDeclaration9", unk({getdev, {"GetDeclaration", 3, [](Args a) -> u32 { D3dRes* r = res(a(0)); if (a(1)) memcpy(g_mem + a(1), r->code.data(), r->code.size() * 4); wr<u32>(a(2), (u32)r->code.size() / 2); return OK; }}}));
  vt_sh = vtable("Shader9", unk({getdev, code}));
  vt_query = vtable("Query9", unk({getdev, {"GetType", 1, [](Args a) -> u32 { return res(a(0))->format; }}, {"GetDataSize", 1, [](Args) -> u32 { return 4; }}, {"Issue", 2, ok}, {"GetData", 4, [](Args a) -> u32 { if (a(1) && a(2) >= 4) wr<u32>(a(1), 1); return OK; }}}));
  vt_state = vtable("StateBlock9", unk({getdev, {"Capture", 1, [](Args) -> u32 { LOCK; state_block(false); return OK; }}, {"Apply", 1, [](Args) -> u32 { LOCK; state_block(true); return OK; }}}));
  auto desc = [](Args a) -> u32 { LOCK; Table* t = table(a(0)); u32 e; Const* c = find(t, a(1), &e); if (!c) return INVALID; u32 d[12] = {c->name_mem, c->set, c->reg, c->count, c->cls, c->type, c->rows, c->cols, c->elems, 0, c->count * 16, c->def}; memcpy(g_mem + a(2), d, 48); if (a(3)) wr<u32>(a(3), 1); return OK; };
  vt_ct = vtable("ConstantTable", unk({{"GetBufferPointer", 1, zero}, {"GetBufferSize", 1, zero},
      {"GetDesc", 2, [](Args a) -> u32 { Table* t = table(a(0)); wr<u32>(a(1), 0); wr<u32>(a(1) + 4, t->pixel ? 0xFFFF0200 : 0xFFFE0200); wr<u32>(a(1) + 8, (u32)t->c.size()); return OK; }}, {"GetConstantDesc", 4, desc},
      {"GetSamplerIndex", 2, [](Args a) -> u32 { LOCK; u32 e; Const* c = find(table(a(0)), a(1), &e); return c && c->set == 3 ? c->reg + e : ~0u; }},
      {"GetConstant", 3, [](Args a) -> u32 { Table* t = table(a(0)); return a(1) || a(2) >= t->c.size() ? 0 : t->c[a(2)].cookie; }},
      {"GetConstantByName", 3, [](Args a) -> u32 { LOCK; u32 e; Table* t = table(a(0)); Const* c = a(1) ? nullptr : find(t, a(2), &e); return c ? cookie((u32)(c - t->c.data()), e) : 0; }},
      {"GetConstantElement", 3, [](Args a) -> u32 { LOCK; u32 e; Table* t = table(a(0)); Const* c = find(t, a(1), &e); return c && a(2) < std::max(1u, c->elems) ? cookie((u32)(c - t->c.data()), a(2)) : 0; }},
      {"SetDefaults", 2, [](Args a) -> u32 { LOCK; Table* t = table(a(0)); for (auto& c : t->c) if (c.def && c.set == 2) put_regs(t, c.reg, (float*)(g_mem + c.def), c.count); else if (c.def && c.set == 0) for (u32 i = 0; i < c.count; ++i) put_bool(t->pixel ? S.psb : S.vsb, c.reg + i, rd<u32>(c.def + 4 * i)); return OK; }},
      {"SetValue", 5, [](Args a) -> u32 { LOCK; Table* t = table(a(0)); u32 e; Const* c = find(t, a(2), &e); if (!c) return INVALID; if (c->set == 0) { for (u32 i = 0; i < a(4) / 4 && e + i < c->count; ++i) put_bool(t->pixel ? S.psb : S.vsb, c->reg + e + i, rd<u32>(a(3) + 4 * i)); return OK; } if (c->set != 2) return OK; if (c->cls == 3) return set_matrices(a, a(4) / 64, false, false); return set_vectors(a, c->cols == 4 || c->cls == 5 ? 4 : 1, c->cols == 4 || c->cls == 5 ? a(4) / 16 : a(4) / 4); }},
      {"SetBool", 4, [](Args a) -> u32 { return set_ints(a, false); }}, {"SetBoolArray", 5, [](Args a) -> u32 { return set_ints(a, true); }}, {"SetInt", 4, [](Args a) -> u32 { return set_ints(a, false); }}, {"SetIntArray", 5, [](Args a) -> u32 { return set_ints(a, true); }},
      {"SetFloat", 4, [](Args a) -> u32 { LOCK; Table* t = table(a(0)); u32 e; Const* c = find(t, a(2), &e); if (!c) return INVALID; float v[4] = {a.f(3)}; if (c->set == 2) put_regs(t, c->reg + e, v, 1); return OK; }},
      {"SetFloatArray", 5, [](Args a) -> u32 { return set_vectors(a, 1, a(4)); }}, {"SetVector", 4, [](Args a) -> u32 { return set_vectors(a, 4, 1); }}, {"SetVectorArray", 5, [](Args a) -> u32 { return set_vectors(a, 4, a(4)); }},
      {"SetMatrix", 4, [](Args a) -> u32 { return set_matrices(a, 1, false, false); }}, {"SetMatrixArray", 5, [](Args a) -> u32 { return set_matrices(a, a(4), false, false); }}, {"SetMatrixPointerArray", 5, [](Args a) -> u32 { return set_matrices(a, a(4), false, true); }},
      {"SetMatrixTranspose", 4, [](Args a) -> u32 { return set_matrices(a, 1, true, false); }}, {"SetMatrixTransposeArray", 5, [](Args a) -> u32 { return set_matrices(a, a(4), true, false); }}, {"SetMatrixTransposePointerArray", 5, [](Args a) -> u32 { return set_matrices(a, a(4), true, true); }}}));
  g_dev = object(vtable("Device9", device_methods()));
}

// The PC host saves every shader the game creates; sm2glsl.py turns them into the pack the Switch loads.
void shader_seen(const std::vector<u32>& code) {
#ifndef __SWITCH__
  char n[64]; snprintf(n, sizeof n, "shaders/%016llx.bin", (unsigned long long)shader_hash(code));
  if (FILE* f = fopen((plat_write_root() + n).c_str(), "wb")) { fwrite(code.data(), 4, code.size(), f); fclose(f); }
#else
  (void)code;
#endif
}
u32 new_shader(Args a, D3dRes::Type t) {
  LOCK; u32 p = a(1), n = 1; while (rd<u32>(p + 4 * n) != 0xFFFF) { u32 k = rd<u32>(p + 4 * n); n += (k & 0xFFFF) == 0xFFFE ? 1 + ((k >> 16) & 0x7FFF) : 1 + ((k >> 24) & 15); }
  D3dRes* r = make(t, vt_sh); r->code.resize(n + 1); memcpy(r->code.data(), g_mem + p, 4 * (n + 1)); wr<u32>(a(2), r->guest);
  r->whole = t == D3dRes::PixelShader && shader_hash(r->code) == 0x071F294E8361A50Bull; shader_seen(r->code); return OK;
}
u32 new_buffer(Args a, D3dRes::Type t) {
  LOCK; D3dRes* r = make(t, t == D3dRes::VertexBuffer ? vt_vb : vt_ib); r->size = r->dirty_hi = a(1); r->usage = a(2); r->format = t == D3dRes::VertexBuffer ? 100 : a(3); r->pool = a(4); r->mem = guest_alloc(a(1));
  if (!r->mem) return 0x8007000E;
  wr<u32>(a(5), r->guest); return OK;
}
u32 new_texture(u32 w, u32 h, u32 levels, u32 usage, u32 fmt, u32 pool, u32 out, u32 faces) {
  LOCK; bool bc; if (!d3d_block_bytes(fmt, &bc)) { host_log("d3d9: texture format %08x refused", fmt); return INVALID; }
  // the glow of the light passes: small targets, blurred four times and added to the scene; with 10 bits a colour it has no steps
  if (g_back && usage & 1 && fmt == 21 && faces == 1) for (u32 k : {4u, 8u}) for (u32 rim : {0u, 2u}) if ((k == 8 || rim) && w == g_back->w / k + rim && h == g_back->h / k + rim) fmt = 31;
  D3dRes* r = make(faces == 6 ? D3dRes::CubeTexture : D3dRes::Texture, faces == 6 ? vt_cube : vt_tex); r->w = w; r->h = h; r->usage = usage; r->format = fmt; r->pool = pool;
  u32 n = 1; while ((w >> n) || (h >> n)) ++n; r->mips = levels ? std::min(levels, n) : n;
  for (u32 f = 0; f < faces; ++f) for (u32 i = 0; i < r->mips; ++i) level(r, std::max(1u, w >> i), std::max(1u, h >> i), false);
  if (usage & 1 && faces == 1 && r->mips == 1 && (fmt == 21 || fmt == 22)) r->samples = samples(w, h);
  wr<u32>(out, r->guest); return OK;
}
void get4(const float (*src)[4], Args a) { memcpy(g_mem + a(2), src[a(1)], 16 * a(3)); }
void rect4(u32 p, u32* o) { memcpy(o, g_mem + p, 16); }

// One line every 300 frames: speed, CPU work of the game thread (without waiting) and time spent handing over the picture.
u64 g_pace_seen = 0;
void present() {
  static u64 last = 0, idle = 0, sum = 0, worst = 0, shown = 0, t0 = 0; u64 a = plat_ticks(), spent = a - last, waited = t_idle - idle, work = last && spent > waited ? spent - waited : 0;
  static u64 from = 0, busy = 0; static u32 count = 0; static float show[3]; bool fresh = false;       // the line on the screen: averages over half a second
  if (last) busy += work, ++count; else from = a;
  if (u64 span = a - from; count && span * 2 >= plat_tick_rate()) { float t = (float)((double)span * 1000 / (double)plat_tick_rate() / count); show[0] = 1000 / t; show[1] = t; show[2] = (float)((double)busy * 1000 / (double)plat_tick_rate() / count); from = a; busy = count = 0; fresh = true; }
  g_haze.frame(); static u64 drawn = 0; if (launcher_loading()) { if (g_draws != drawn) launcher_done(); else launcher_frame(); } drawn = g_draws;
  if (!launcher_loading()) overlay_draw(g_gpu, g_back, show[0], show[1], show[2], fresh, [](u32 w, u32 h) { D3dRes* r = new_surface(w, h, 21, 0, 0); r->levels[0].mem = guest_alloc(r->levels[0].bytes); return r; });
  { u64 p = g_paced - g_pace_seen; g_pace_seen = g_paced; detail_load((u32)g_vertices, last && spent > p ? (float)((double)(spent - p) * 1000 / (double)plat_tick_rate()) : 0); } g_vertices_all += g_vertices; g_vertices = 0; cheats_frame(); overhaul_frame(); buttons_frame(); g_gpu->present(); reap(); plat_frame(); u64 b = plat_ticks();
  if (last) { sum += work; worst = std::max(worst, work); shown += b - a; } else t0 = a;
  last = b; idle = t_idle;
  ++g_presents; if (++g_frames % 300) return;
  double ms = 1000.0 / (double)plat_tick_rate(); host_log("frame %llu: %.1f fps, game thread %.2f ms (worst %.2f), present %.2f ms, %llu draws and %lluk vertices per frame", (unsigned long long)g_frames, 300e3 / ((double)(b - t0) * ms), (double)sum * ms / 300, (double)worst * ms, (double)shown * ms / 300, (unsigned long long)g_draws / 300, (unsigned long long)g_vertices_all / 300000);
  call_report(300); g_vertices_all = g_draws = drawn = sum = worst = shown = 0; t0 = b;
}

std::vector<Method> device_methods() {
  auto no = [](Args) -> u32 { return INVALID; };
  return {{"QueryInterface", 3, nointerface}, {"AddRef", 1, addref}, {"Release", 1, release}, {"TestCooperativeLevel", 1, ok}, {"GetAvailableTextureMem", 1, [](Args) -> u32 { return 512u << 20; }}, {"EvictManagedResources", 1, ok},
    {"GetDirect3D", 2, [](Args a) -> u32 { wr<u32>(a(1), g_d3d); return OK; }}, {"GetDeviceCaps", 2, [](Args a) -> u32 { caps(a(1)); return OK; }}, {"GetDisplayMode", 3, [](Args a) -> u32 { mode(a(2)); return OK; }}, {"GetCreationParameters", 2, [](Args a) -> u32 { u32 p[4] = {0, 1, 0x40, 0x44}; memcpy(g_mem + a(1), p, 16); return OK; }},
    {"SetCursorProperties", 4, ok}, {"SetCursorPosition", 4, zero}, {"ShowCursor", 2, zero}, {"CreateAdditionalSwapChain", 3, no}, {"GetSwapChain", 3, no}, {"GetNumberOfSwapChains", 1, [](Args) -> u32 { return 1; }},
    {"Reset", 2, [](Args a) -> u32 { LOCK; g_haze.frame(); read_params(a(1)); g_gpu->init(g_back->w, g_back->h); return OK; }},
    {"Present", 5, [](Args) -> u32 { LOCK; present(); return OK; }},
    {"GetBackBuffer", 5, [](Args a) -> u32 { LOCK; return give(a(4), g_back); }}, {"GetRasterStatus", 3, [](Args a) -> u32 { wr<u64>(a(2), 0); return OK; }}, {"SetDialogBoxMode", 2, ok}, {"SetGammaRamp", 4, zero}, {"GetGammaRamp", 3, zero},
    {"CreateTexture", 9, [](Args a) -> u32 { return new_texture(a(1), a(2), a(3), a(4), a(5), a(6), a(7), 1); }}, {"CreateVolumeTexture", 10, no}, {"CreateCubeTexture", 8, [](Args a) -> u32 { return new_texture(a(1), a(1), a(2), a(3), a(4), a(5), a(6), 6); }},
    {"CreateVertexBuffer", 7, [](Args a) -> u32 { return new_buffer(a, D3dRes::VertexBuffer); }}, {"CreateIndexBuffer", 7, [](Args a) -> u32 { return new_buffer(a, D3dRes::IndexBuffer); }},
    {"CreateRenderTarget", 9, [](Args a) -> u32 { LOCK; wr<u32>(a(7), new_surface(a(1), a(2), a(3), 1, 0)->guest); return OK; }}, {"CreateDepthStencilSurface", 9, [](Args a) -> u32 { LOCK; D3dRes* r = new_surface(a(1), a(2), a(3), 2, 0); r->samples = samples(r->w, r->h); wr<u32>(a(7), r->guest); return OK; }},
    {"UpdateSurface", 5, ok}, {"UpdateTexture", 3, ok}, {"GetRenderTargetData", 3, ok}, {"GetFrontBufferData", 3, ok},
    {"StretchRect", 6, [](Args a) -> u32 { LOCK; u32 s[4], d[4]; if (a(2)) rect4(a(2), s); if (a(4)) rect4(a(4), d); g_haze.end(); g_gpu->copy(res(a(1)), a(2) ? s : nullptr, res(a(3)), a(4) ? d : nullptr, a(5) == 2); return OK; }}, {"ColorFill", 4, ok},
    {"CreateOffscreenPlainSurface", 7, [](Args a) -> u32 { LOCK; wr<u32>(a(5), new_surface(a(1), a(2), a(3), 0, a(4))->guest); return OK; }},
    {"SetRenderTarget", 3, [](Args a) -> u32 { LOCK; if (a(1) > 3) return INVALID; D3dRes* r = S.rt[a(1)] = res(a(2)); if (!a(1) && r) { ++S.rs_rev; u32 one = 0x3F800000, v[6] = {0, 0, r->w, r->h, 0, one}; memcpy(S.viewport, v, 24); u32 sc[4] = {0, 0, r->w, r->h}; memcpy(S.scissor, sc, 16); } return OK; }}, {"GetRenderTarget", 3, [](Args a) -> u32 { LOCK; return give(a(2), a(1) < 4 ? S.rt[a(1)] : nullptr); }},
    {"SetDepthStencilSurface", 2, [](Args a) -> u32 { LOCK; S.ds = res(a(1)); return OK; }}, {"GetDepthStencilSurface", 2, [](Args a) -> u32 { LOCK; return give(a(1), S.ds); }}, {"BeginScene", 1, ok}, {"EndScene", 1, ok},
    {"Clear", 7, [](Args a) -> u32 { LOCK; g_haze.end(); g_gpu->clear(S, a(3), a(4), a.f(5), a(6)); return OK; }}, {"SetTransform", 3, ok}, {"GetTransform", 3, ok}, {"MultiplyTransform", 3, ok},
    {"SetViewport", 2, [](Args a) -> u32 { LOCK; if (memcmp(S.viewport, g_mem + a(1), 24)) { ++S.rs_rev; memcpy(S.viewport, g_mem + a(1), 24); } return OK; }}, {"GetViewport", 2, [](Args a) -> u32 { LOCK; memcpy(g_mem + a(1), S.viewport, 24); return OK; }}, {"SetMaterial", 2, ok}, {"GetMaterial", 2, ok}, {"SetLight", 3, ok}, {"GetLight", 3, ok}, {"LightEnable", 3, ok}, {"GetLightEnable", 3, ok}, {"SetClipPlane", 3, ok}, {"GetClipPlane", 3, ok},
    {"SetRenderState", 3, [](Args a) -> u32 { LOCK; if (a(1) < 256 && S.rs[a(1)] != a(2)) S.rs[a(1)] = a(2), ++S.rs_rev, S.word(a(1)); return OK; }}, {"GetRenderState", 3, [](Args a) -> u32 { LOCK; wr<u32>(a(2), a(1) < 256 ? S.rs[a(1)] : 0); return OK; }},
    {"CreateStateBlock", 3, [](Args a) -> u32 { LOCK; wr<u32>(a(2), make(D3dRes::StateBlock, vt_state)->guest); return OK; }}, {"BeginStateBlock", 1, no}, {"EndStateBlock", 2, no}, {"SetClipStatus", 2, ok}, {"GetClipStatus", 2, ok},
    {"GetTexture", 3, [](Args a) -> u32 { LOCK; wr<u32>(a(2), 0); if (a(1) < 16 && S.tex[a(1)]) give(a(2), S.tex[a(1)]); return OK; }}, {"SetTexture", 3, [](Args a) -> u32 { LOCK; u32 s = a(1) >= 257 ? a(1) - 257 + 16 : a(1); if (s < 20) { S.tex[s] = res(a(2)); bit(S.tex_on, s, S.tex[s]); } return OK; }},
    {"GetTextureStageState", 4, [](Args a) -> u32 { LOCK; wr<u32>(a(3), a(1) < 8 && a(2) < 34 ? S.tss[a(1)][a(2)] : 0); return OK; }}, {"SetTextureStageState", 4, [](Args a) -> u32 { LOCK; if (a(1) < 8 && a(2) < 34 && S.tss[a(1)][a(2)] != a(3)) S.tss[a(1)][a(2)] = a(3), S.word(576 + 34 * a(1) + a(2)); return OK; }},
    {"GetSamplerState", 4, [](Args a) -> u32 { LOCK; wr<u32>(a(3), a(1) < 16 && a(2) < 16 ? S.samp[a(1)][a(2)] : 0); return OK; }}, {"SetSamplerState", 4, [](Args a) -> u32 { LOCK; u32 s = a(1) >= 257 ? a(1) - 257 + 16 : a(1); if (s < 20 && a(2) < 16 && S.samp[s][a(2)] != a(3)) S.samp[s][a(2)] = a(3), S.word(256 + 16 * s + a(2)); return OK; }},
    {"ValidateDevice", 2, [](Args a) -> u32 { wr<u32>(a(1), 1); return OK; }}, {"SetPaletteEntries", 3, ok}, {"GetPaletteEntries", 3, ok}, {"SetCurrentTexturePalette", 2, ok}, {"GetCurrentTexturePalette", 2, ok},
    {"SetScissorRect", 2, [](Args a) -> u32 { LOCK; ++S.rs_rev; rect4(a(1), S.scissor); return OK; }}, {"GetScissorRect", 2, [](Args a) -> u32 { LOCK; memcpy(g_mem + a(1), S.scissor, 16); return OK; }}, {"SetSoftwareVertexProcessing", 2, ok}, {"GetSoftwareVertexProcessing", 1, zero}, {"SetNPatchMode", 2, ok}, {"GetNPatchMode", 1, [](Args a) -> u32 { fpush(a.c, 0); return 0; }},
    {"DrawPrimitive", 4, [](Args a) -> u32 { LOCK; D3dDraw d = base_draw(a(1), a(3)); d.start = a(2); d.vertices = prim_vertices(a(1), a(3)); draw(d); return OK; }},
    {"DrawIndexedPrimitive", 7, [](Args a) -> u32 { LOCK; D3dDraw d = base_draw(a(1), a(6)); d.indexed = true; d.base = (i32)a(2); d.min_index = a(3); d.num_vertices = a(4); d.start = a(5); d.vertices = prim_vertices(a(1), a(6)); draw(d); overhaul_repeat(a(0), a(1), (i32)a(2), a(3), a(4), a(5), a(6)); return OK; }},
    {"DrawPrimitiveUP", 5, [](Args a) -> u32 { LOCK; D3dDraw d = base_draw(a(1), a(2)); d.up_vertices = a(3); d.up_stride = a(4); d.vertices = prim_vertices(a(1), a(2)); draw(d); S.stream[0].vb = nullptr; S.stream_on &= ~1u; return OK; }},
    {"DrawIndexedPrimitiveUP", 9, [](Args a) -> u32 { LOCK; D3dDraw d = base_draw(a(1), a(4)); d.indexed = true; d.min_index = a(2); d.num_vertices = a(3); d.up_indices = a(5); d.up_index_format = a(6); d.up_vertices = a(7); d.up_stride = a(8); d.vertices = prim_vertices(a(1), a(4)); draw(d); S.stream[0].vb = nullptr; S.stream_on &= ~1u; S.ib = nullptr; return OK; }}, {"ProcessVertices", 7, no},
    {"CreateVertexDeclaration", 3, [](Args a) -> u32 { LOCK; D3dRes* r = make(D3dRes::VertexDecl, vt_decl); for (u32 p = a(1);; p += 8) { r->code.push_back(rd<u32>(p)); r->code.push_back(rd<u32>(p + 4)); if (rd<u16>(p) == 0xFF) break; } wr<u32>(a(2), r->guest); return OK; }},
    {"SetVertexDeclaration", 2, [](Args a) -> u32 { LOCK; S.decl = res(a(1)); S.fvf = 0; return OK; }}, {"GetVertexDeclaration", 2, [](Args a) -> u32 { LOCK; wr<u32>(a(1), 0); if (S.decl) give(a(1), S.decl); return OK; }}, {"SetFVF", 2, [](Args a) -> u32 { LOCK; S.fvf = a(1); S.decl = nullptr; return OK; }}, {"GetFVF", 2, [](Args a) -> u32 { wr<u32>(a(1), S.fvf); return OK; }},
    {"CreateVertexShader", 3, [](Args a) -> u32 { return new_shader(a, D3dRes::VertexShader); }}, {"SetVertexShader", 2, [](Args a) -> u32 { LOCK; S.vs = res(a(1)); return OK; }}, {"GetVertexShader", 2, [](Args a) -> u32 { LOCK; wr<u32>(a(1), 0); if (S.vs) give(a(1), S.vs); return OK; }},
    {"SetVertexShaderConstantF", 4, [](Args a) -> u32 { LOCK; if (a(1) + a(3) > 256) return INVALID; put(false, a(1), g_mem + a(2), a(3)); return OK; }}, {"GetVertexShaderConstantF", 4, [](Args a) -> u32 { get4(S.vsf, a); return OK; }}, {"SetVertexShaderConstantI", 4, ok}, {"GetVertexShaderConstantI", 4, ok}, {"SetVertexShaderConstantB", 4, [](Args a) -> u32 { LOCK; for (u32 i = 0; i < a(3); ++i) put_bool(S.vsb, a(1) + i, rd<u32>(a(2) + 4 * i)); return OK; }}, {"GetVertexShaderConstantB", 4, ok},
    {"SetStreamSource", 5, [](Args a) -> u32 { LOCK; if (a(1) > 15) return INVALID; auto& s = S.stream[a(1)]; s.vb = res(a(2)); bit(S.stream_on, a(1), s.vb); s.offset = a(3); s.stride = a(4); return OK; }}, {"GetStreamSource", 5, [](Args a) -> u32 { LOCK; auto& s = S.stream[a(1) & 15]; wr<u32>(a(2), 0); if (s.vb) give(a(2), s.vb); wr<u32>(a(3), s.offset); wr<u32>(a(4), s.stride); return OK; }},
    {"SetStreamSourceFreq", 3, [](Args a) -> u32 { LOCK; S.stream[a(1) & 15].freq = a(2); bit(S.freq_on, a(1) & 15, a(2) & 0xC0000000); return OK; }}, {"GetStreamSourceFreq", 3, [](Args a) -> u32 { wr<u32>(a(2), S.stream[a(1) & 15].freq); return OK; }}, {"SetIndices", 2, [](Args a) -> u32 { LOCK; S.ib = res(a(1)); return OK; }}, {"GetIndices", 2, [](Args a) -> u32 { LOCK; wr<u32>(a(1), 0); if (S.ib) give(a(1), S.ib); return OK; }},
    {"CreatePixelShader", 3, [](Args a) -> u32 { return new_shader(a, D3dRes::PixelShader); }}, {"SetPixelShader", 2, [](Args a) -> u32 { LOCK; S.ps = res(a(1)); return OK; }}, {"GetPixelShader", 2, [](Args a) -> u32 { LOCK; wr<u32>(a(1), 0); if (S.ps) give(a(1), S.ps); return OK; }},
    {"SetPixelShaderConstantF", 4, [](Args a) -> u32 { LOCK; if (a(1) + a(3) > 224) return INVALID; put(true, a(1), g_mem + a(2), a(3)); return OK; }}, {"GetPixelShaderConstantF", 4, [](Args a) -> u32 { get4(S.psf, a); return OK; }}, {"SetPixelShaderConstantI", 4, ok}, {"GetPixelShaderConstantI", 4, ok}, {"SetPixelShaderConstantB", 4, [](Args a) -> u32 { LOCK; for (u32 i = 0; i < a(3); ++i) put_bool(S.psb, a(1) + i, rd<u32>(a(2) + 4 * i)); return OK; }}, {"GetPixelShaderConstantB", 4, ok},
    {"DrawRectPatch", 4, no}, {"DrawTriPatch", 4, no}, {"DeletePatch", 2, ok}, {"CreateQuery", 3, [](Args a) -> u32 { LOCK; if (a(2)) { D3dRes* r = make(D3dRes::Query, vt_query); r->format = a(1); wr<u32>(a(2), r->guest); } return OK; }}};
}
}  // namespace

bool d3d9_swap_level(u32 texture, u32* mem, u32 w, u32 h) {   // movie.cpp hands over a finished picture without copying it
  LOCK; D3dRes* r = res(texture); if (!r || r->levels.empty() || r->levels[0].w != w || r->levels[0].h != h || r->levels[0].pitch != w * 4) { static bool told = false; if (!told) host_log("movie: the texture has another size"); told = true; return false; }
  D3dLevel& l = r->levels[0]; if (!l.mem && !(l.mem = guest_alloc(l.bytes))) return false;
  std::swap(l.mem, *mem); l.dirty = r->dirty = true; g_post.movie = r; return true;
}

u32 d3d_block_bytes(u32 f, bool* bc) {
  *bc = f == 0x31545844 || f == 0x33545844 || f == 0x35545844 || f == 0x32545844 || f == 0x34545844;
  if (*bc) return f == 0x31545844 ? 8 : 16;
  switch (f) {
    case 28: case 50: return 1;
    case 23: case 24: case 25: case 26: case 51: case 60: case 80: case 81: case 111: return 2;
    case 21: case 22: case 31: case 32: case 33: case 34: case 35: case 63: case 75: case 77: case 79: case 82: case 83: case 112: case 114: return 4;
    case 36: case 113: case 115: return 8;
    case 116: return 16;
  }
  return 0;
}

u64 shader_hash(const std::vector<u32>& code) {
  u64 h = 0xCBF29CE484222325ull; const u8* p = (const u8*)code.data();
  for (size_t i = 0; i < code.size() * 4; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
  return h;
}

// The answers of a real Direct3D 9 driver. The game trusts them: told that A8B8G8R8 works as a render target, it made the images
// of the light effects in that format, found that they did not match the screen image and crashed when a battle started.
bool supported(u32 f, u32 usage) {
  bool bc, depth = f == 75 || f == 77 || f == 80 || f == 82; if (f == 32 || f == 79 || f == 83 || !d3d_block_bytes(f, &bc)) return false;
  return usage & 2 ? depth : usage & 1 ? !depth && !bc && f != 51 && f != 60 : true;
}

API(Direct3DCreate9, 1) {
  LOCK; build_tables(); if (g_d3d) return g_d3d;
  g_d3d = object(vtable("Direct3D9", {{"QueryInterface", 3, nointerface}, {"AddRef", 1, addref}, {"Release", 1, addref}, {"RegisterSoftwareDevice", 2, ok}, {"GetAdapterCount", 1, [](Args) -> u32 { return 1; }},
    {"GetAdapterIdentifier", 4, [](Args b) -> u32 { u32 p = b(3); memset(g_mem + p, 0, 1100); strcpy((char*)g_mem + p, "nvn"); strcpy((char*)g_mem + p + 512, "NVIDIA Tegra X1"); strcpy((char*)g_mem + p + 1024, "\\\\.\\DISPLAY1"); wr<u32>(p + 1064, 0x10DE); wr<u32>(p + 1068, 0x0191); return OK; }},
    {"GetAdapterModeCount", 3, [](Args b) -> u32 { return b(2) == 22 || b(2) == 21 ? 2 : 0; }}, {"EnumAdapterModes", 5, [](Args b) -> u32 { u32 m[4] = {b(3) ? 1920u : 1280u, b(3) ? 1080u : 720u, 60, b(2)}; memcpy(g_mem + b(4), m, 16); return b(3) < 2 ? OK : INVALID; }},
    {"GetAdapterDisplayMode", 3, [](Args b) -> u32 { mode(b(2)); return OK; }}, {"CheckDeviceType", 6, ok}, {"CheckDeviceFormat", 7, [](Args b) -> u32 { return supported(b(6), b(4)) ? OK : 0x8876086A; }},
    {"CheckDeviceMultiSampleType", 7, [](Args b) -> u32 { if (b(6)) wr<u32>(b(6), 1); return b(5) == 0 || b(5) == 2 || b(5) == 4 ? OK : 0x8876086A; }}, {"CheckDepthStencilMatch", 6, ok}, {"CheckDeviceFormatConversion", 5, ok}, {"GetDeviceCaps", 4, [](Args b) -> u32 { caps(b(3)); return OK; }}, {"GetAdapterMonitor", 2, [](Args) -> u32 { return 1; }},
    {"CreateDevice", 7, [](Args b) -> u32 { launcher_handoff(); LOCK; open_gpu(); read_params(b(5)); g_gpu->init(g_back->w, g_back->h); wr<u32>(g_dev + 4, rd<u32>(g_dev + 4) + 1); wr<u32>(b(6), g_dev); return OK; }}}));
  return g_d3d;
}
// ---- the launcher's picture. Until the game makes its device nobody else uses the backend, so the thread of the loading screen needs no lock.
static D3dRes* g_canvas;
u32* screen_open() {
  LOCK; build_tables(); open_gpu(); if (!g_back) { bool hd = config_int("resolution") >= 1080; g_back = new_surface(hd ? 1920 : 1280, hd ? 1080 : 720, 21, 1, 0); g_depth = new_surface(g_back->w, g_back->h, 75, 2, 0); defaults(g_back->w, g_back->h); g_gpu->set_back(g_back); g_gpu->init(g_back->w, g_back->h); }
  g_canvas = new_surface(1280, 720, 21, 0, 0); return (g_canvas->levels[0].mem = guest_alloc(g_canvas->levels[0].bytes)) ? (u32*)(g_mem + g_canvas->levels[0].mem) : nullptr;
}
void screen_draw(bool changed) { if (changed) g_canvas->levels[0].dirty = g_canvas->dirty = true; u32 a[4] = {0, 0, 1280, 720}, b[4] = {0, 0, g_back->w, g_back->h}; g_gpu->copy(g_canvas, a, g_back, b, true); }
void screen_show(bool changed) {
  static u64 next = 0; bool mine = cur_thread() != nullptr; if (mine) g_lock.lock();
  screen_draw(changed); g_gpu->present(); plat_frame(); if (mine) g_lock.unlock();
  if (!plat_vsync()) { u64 t = plat_ticks(), step = plat_tick_rate() / 60; if (next > t) plat_sleep_ms((u32)((next - t) * 1000 / plat_tick_rate())); next = std::max(next, t) + step; }
}
void screen_close() { LOCK; if (g_canvas) destroy(g_canvas); g_canvas = nullptr; }
API(D3DXGetShaderConstantTable, 2) { LOCK; build_tables(); wr<u32>(a(1), table_new(a(0))); return OK; }
