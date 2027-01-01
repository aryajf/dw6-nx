// The draw calls of the game thread run on another core. This layer sits between d3d9.cpp and a GPU backend: the game thread only
// notes what changed since the last draw and copies the data the draw reads, a second thread hands it to the backend.
// The backend sees twins of the game's resources, so nothing it reads can change under it. Copies live in a ring in guest memory,
// because the backends address everything that way.
#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <mutex>
#include "cull.h"
#include "gpu.h"

namespace {
struct Twin { D3dRes r; u32 mem = 0; bool whole = false; u64 epoch = 0; u32 rev = 0, lo = 0, hi = 0, serial = 0; cull::Meshes meshes; bool varies = false; };   // all but r and meshes (cull.h) belongs to the game thread
enum Type : u32 { Skip, Blob, Range, Level, Sync, Draw, Clear, Copy, Release, Init, Back, Present };
struct Rec { u32 size; Type type; };
struct RangeRec : Rec { Twin* t; u32 mem, lo, hi; };                    // buffer contents; mem as if the buffer began there
struct LevelRec : Rec { Twin* t; u32 level, mem; };
struct TwinRec : Rec { Twin* t; };
struct CopyRec : Rec { D3dRes *a, *b; u32 ar[4], br[4]; bool has_a, has_b, linear; };
struct InitRec : Rec { u32 w, h; };
struct Slot { D3dRes* vb; u32 offset, stride, freq; };
struct DrawRec : Rec {                      // behind it: changed words (index, value), viewport and scissor, textures, streams, constants
  D3dRes *vs, *ps, *decl, *ib, *rt[4], *ds; u32 fvf, vsb, psb, tex_on, slot_on, stream_on, freq_on; u16 words, view, lo[2], hi[2];
  D3dDraw d; u32 flags, color, stencil; float z;
};
constexpr u32 kRing = 24 << 20, kBig = kRing / 4, kWords = offsetof(D3dState, tex) / 4, kDrawMax = 24576;
u32 up16(u32 v) { return (v + 15) & ~15u; }

struct Async : Gpu {
  Gpu* in; u32 ring; u8* base;
  // positions count bytes since the start; the game thread writes at head, the render thread reads at done
  u64 pos = 0, floor = 0, epoch = 1, shown = 0, old_shown = 0; u32 since = 0, rs_rev = 0;
  alignas(64) std::atomic<u64> head{0}; alignas(64) std::atomic<u64> done{0}; std::atomic<u64> freed{0}, want{~0ull}; std::atomic<bool> asleep{false};
  std::mutex m; std::condition_variable work, idle; D3dState T{}; u64 busy = 0; u32 frames = 0; cull::Cutter cutter;

  Async(Gpu* g, u32 r) : in(g), ring(r), base(g_mem + r) { T.vs_rev = T.ps_rev = T.rs_rev = 1; for (auto& x : T.stream) x.freq = 1; }

  // ---- game thread
  void wake() { since = 0; std::atomic_thread_fence(std::memory_order_seq_cst); if (asleep.load()) { std::lock_guard l(m); work.notify_one(); } }
  void wait(u64 at) {
    wake(); if (done.load(std::memory_order_acquire) >= at) return;
    IdleTimer w; std::unique_lock l(m); want.store(at); idle.wait(l, [&] { return done.load() >= at; }); want.store(~0ull);
  }
  void room(u64 n) {                        // space for n bytes that all stay until the next frame; may drop what was kept before
    if (pos + 2 * n <= (floor = std::max(floor, freed.load(std::memory_order_acquire))) + kRing) return;
    wait(pos); floor = pos; ++epoch;
  }
  template <class R> R* put(Type t, u32 bytes) {   // bytes: with everything behind the record
    bytes = up16(bytes); u32 at = (u32)(pos % kRing);
    if (at + bytes > kRing) { *(Rec*)(base + at) = {kRing - at, Skip}; pos += kRing - at; at = 0; }
    R* r = (R*)(base + at); r->size = bytes; r->type = t; return r;
  }
  void push(const Rec* r) { pos += r->size; head.store(pos, std::memory_order_release); if (++since >= 24) wake(); }
  u32 blob(const u8* from, u32 n) {         // a copy of n bytes, returns its guest address
    Rec* r = put<Rec>(Blob, 16 + n); memcpy((u8*)r + 16, from, n); u32 a = (u32)((u8*)r - g_mem) + 16; push(r); return a;
  }
  Twin* twin(D3dRes* r) {
    if (r->twin) return (Twin*)r->twin;
    static u32 serial = 0; Twin* t = new Twin; t->serial = ++serial; D3dRes& q = t->r; r->twin = t; t->mem = r->mem;
    q.type = r->type; q.guest = r->guest; q.usage = r->usage; q.format = r->format; q.pool = r->pool; q.w = r->w; q.h = r->h; q.size = r->size; q.mem = r->mem; q.mips = r->mips; q.sub = r->sub; q.samples = r->samples; q.gw = r->gw; q.gh = r->gh; q.haze = r->haze; q.sized = r->sized; q.whole = r->whole;
    q.code = r->code; q.levels = r->levels; for (auto& l : q.levels) l.mem = 0, l.dirty = l.locked = false; q.dirty = false; q.parent = r->parent ? &twin(r->parent)->r : nullptr; return t;
  }
  D3dRes* of(D3dRes* r) { return r ? &twin(r)->r : nullptr; }
  void texture(D3dRes* r) {
    if (r->parent) r = r->parent;
    if (!r->dirty) return;
    r->dirty = false; if (r->usage & 3) return;
    u64 n = 0; for (auto& l : r->levels) if (l.dirty && l.mem) n += l.bytes + 64;
    if (!n) return;
    bool copy = n <= kBig; room((copy ? n : 0) + 4096); Twin* t = twin(r);
    for (u32 i = 0; i < r->levels.size(); ++i) { auto& l = r->levels[i]; if (!l.dirty || !l.mem) continue; l.dirty = false; u32 a = copy ? blob(g_mem + l.mem, l.bytes) : l.mem; auto* q = put<LevelRec>(Level, sizeof(LevelRec)); q->t = t; q->level = i; q->mem = a; push(q); }
    auto* q = put<TwinRec>(Sync, sizeof(TwinRec)); q->t = t; push(q); if (!copy) wait(pos);
  }
  void range(D3dRes* r, u32 lo, u32 hi, bool copy) {
    u32 a = copy ? blob(g_mem + r->mem + lo, hi - lo) - lo : r->mem; auto* q = put<RangeRec>(Range, sizeof(RangeRec)); q->t = twin(r); q->mem = a; q->lo = lo; q->hi = hi; push(q);
  }
  void fixed(D3dRes* r) {                   // a buffer that rarely changes: what changed in it, all of it the first time
    if (r->sent && !r->dirty) return;
    Twin* t = twin(r); r->sent = true;
    u32 lo = t->whole ? r->dirty_lo & ~3u : 0, hi = t->whole ? std::min((r->dirty_hi + 3) & ~3u, r->size) : r->size; t->whole = true; r->dirty = false; if (hi <= lo) return;
    bool copy = hi - lo <= kBig; room((copy ? hi - lo : 0) + 4096); range(r, lo, hi, copy); if (!copy) wait(pos);
  }
  bool held(D3dRes* r, u32 a, u32 n) { Twin* t = twin(r); return !n || (t->epoch == epoch && t->rev == r->rev && a >= t->lo && a + n <= t->hi); }
  bool dynamic(D3dRes* r, u32 a, u32 n) {   // false: too large to copy, the caller has to wait for the draw
    if (held(r, a, n)) return true;
    Twin* t = twin(r); bool copy = n <= kBig / 4; range(r, a, a + n, copy); t->epoch = copy ? epoch : 0; t->rev = r->rev; t->lo = a; t->hi = a + n; return copy;
  }
  void state(DrawRec* q, const D3dState& s) {   // fills the record and its size
    auto& e = s.delta; u8* p = (u8*)(q + 1); auto add = [&](const void* v, size_t n) { memcpy(p, v, n); p += n; };
    q->vs = of(s.vs); q->ps = of(s.ps); q->decl = of(s.decl); q->ib = of(s.ib); for (u32 i = 0; i < 4; ++i) q->rt[i] = of(s.rt[i]);
    q->ds = of(s.ds); q->fvf = s.fvf; q->vsb = s.vsb; q->psb = s.psb; q->tex_on = s.tex_on; q->stream_on = s.stream_on; q->freq_on = s.freq_on; q->slot_on = s.stream_on | s.freq_on;
    const u32* w = (const u32*)&s;
    if (e.all) { q->words = 0xFFFF; add(w, 4 * kWords); } else { q->words = (u16)e.n; u32* o = (u32*)p; for (u32 i = 0; i < e.n; ++i) { *o++ = e.at[i]; *o++ = w[e.at[i]]; } p = (u8*)o; }
    q->view = e.all || rs_rev != s.rs_rev; rs_rev = s.rs_rev; if (q->view) { add(s.viewport, sizeof s.viewport); add(s.scissor, sizeof s.scissor); }
    for (u32 b = s.tex_on; b; b &= b - 1) { D3dRes* r = of(s.tex[__builtin_ctz(b)]); add(&r, 8); }
    for (u32 b = q->slot_on; b; b &= b - 1) { auto& x = s.stream[__builtin_ctz(b)]; Slot v{of(x.vb), x.offset, x.stride, x.freq}; add(&v, sizeof v); }
    for (u32 k = 0; k < 2; ++k) { u32 lo = e.all ? 0 : e.lo[k], hi = e.all ? (k ? 224 : 256) : e.hi[k]; q->lo[k] = (u16)lo; q->hi[k] = (u16)std::max(lo, hi); if (hi > lo) add((k ? s.psf : s.vsf)[lo], 16 * (hi - lo)); e.lo[k] = 256; e.hi[k] = 0; }
    e.n = 0; e.all = false; q->size = up16((u32)(p - (u8*)q));
  }
  void draw(const D3dState& s, const D3dDraw& d) override {
    for (u32 b = s.tex_on; b; b &= b - 1) texture(s.tex[__builtin_ctz(b)]);
    struct { D3dRes* r; u32 a, n; } dyn[17]; u32 nd = 0, sz = 2, up = 0; u64 total = kDrawMax; D3dDraw o = d; bool direct = false;
    if (d.up_vertices) { up = d.up_stride * ((d.indexed ? d.num_vertices : d.vertices) + d.min_index); if (d.indexed) sz = d.up_index_format == 102 ? 4 : 2; total += up + d.vertices * sz; }
    else {
      u32 lo = d.indexed ? (u32)std::max(0, d.base + (i32)d.min_index) : d.start, cnt = d.indexed ? d.num_vertices : d.vertices, instances = 1;
      if (s.freq_on) for (auto& x : s.stream) if (x.freq & 0x40000000) instances = x.freq & 0x3FFFFFFF;
      for (u32 b = s.stream_on; b; b &= b - 1) {
        auto& x = s.stream[__builtin_ctz(b)]; D3dRes* r = x.vb; if (!(r->usage & 0x200)) { fixed(r); continue; }
        bool inst = x.freq & 0x80000000; u32 a = x.offset + (inst ? 0 : lo * x.stride), left = r->size > a ? r->size - a : 0; dyn[nd++] = {r, a, std::min(x.stride ? (inst ? instances : cnt) * x.stride : 64u, left)};
      }
      if (d.indexed && s.ib) { if (!(s.ib->usage & 0x200)) fixed(s.ib); else { sz = s.ib->format == 102 ? 4 : 2; u32 a = d.start * sz; dyn[nd++] = {s.ib, a, std::min(d.vertices * sz, s.ib->size > a ? s.ib->size - a : 0)}; } }
      for (u32 i = 0; i < nd; ++i) if (!held(dyn[i].r, dyn[i].a, dyn[i].n)) total += dyn[i].n + 128;
    }
    if (total > kBig) { host_log("render: a draw needs %llu bytes", (unsigned long long)total); return; }
    // from here on nothing may be dropped until the draw is noted; what "held" said can only change here
    { u64 was = epoch; room(total); if (epoch != was) { total = kDrawMax; for (u32 i = 0; i < nd; ++i) total += dyn[i].n + 128; room(total); } }
    for (u32 i = 0; i < nd; ++i) direct |= !dynamic(dyn[i].r, dyn[i].a, dyn[i].n);
    if (d.up_vertices) { o.up_vertices = blob(g_mem + d.up_vertices, up); if (d.indexed) o.up_indices = blob(g_mem + d.up_indices, d.vertices * sz); }
    DrawRec* q = put<DrawRec>(Draw, kDrawMax); q->d = o; state(q, s); push(q); if (direct) wait(pos);
  }
  void clear(const D3dState& s, u32 flags, u32 color, float z, u32 stencil) override { room(kDrawMax); DrawRec* q = put<DrawRec>(Clear, kDrawMax); q->flags = flags; q->color = color; q->z = z; q->stencil = stencil; state(q, s); push(q); }
  void copy(D3dRes* a, const u32* ar, D3dRes* b, const u32* br, bool linear) override {
    if (!a || !b) return;
    texture(a); room(4096); auto* q = put<CopyRec>(Copy, sizeof(CopyRec)); q->a = of(a); q->b = of(b); q->has_a = ar; q->has_b = br; q->linear = linear; if (ar) memcpy(q->ar, ar, 16); if (br) memcpy(q->br, br, 16); push(q);
  }
  void simple(Type t, Twin* w) { room(4096); auto* q = put<TwinRec>(t, sizeof(TwinRec)); q->t = w; push(q); }
  void release(D3dRes* r) override { if (r->twin) { simple(Release, (Twin*)r->twin); r->twin = nullptr; } }
  void set_back(D3dRes* b) override { simple(Back, b ? twin(b) : nullptr); }
  void init(u32 w, u32 h) override { room(4096); auto* q = put<InitRec>(Init, sizeof(InitRec)); q->w = w; q->h = h; push(q); wait(pos); }
  void present() override { simple(Present, nullptr); ++epoch; old_shown = shown; shown = pos; wake(); wait(old_shown); }   // one finished frame may be waiting

  // ---- render thread
  void apply(const DrawRec* q) {
    const u8* p = (const u8*)(q + 1); auto take = [&](void* v, size_t n) { memcpy(v, p, n); p += n; }; u32* w = (u32*)&T; bool rs = q->view;
    T.vs = q->vs; T.ps = q->ps; T.decl = q->decl; T.ib = q->ib; memcpy(T.rt, q->rt, sizeof T.rt); T.ds = q->ds; T.fvf = q->fvf; T.vsb = q->vsb; T.psb = q->psb;
    if (q->words == 0xFFFF) { take(w, 4 * kWords); rs = true; } else for (u32 i = 0; i < q->words; ++i) { u32 v[2]; take(v, 8); w[v[0]] = v[1]; rs |= v[0] < 256; }
    if (q->view) { take(T.viewport, sizeof T.viewport); take(T.scissor, sizeof T.scissor); }
    if (rs) ++T.rs_rev;
    for (u32 b = T.tex_on & ~q->tex_on; b; b &= b - 1) T.tex[__builtin_ctz(b)] = nullptr;
    for (u32 b = q->tex_on; b; b &= b - 1) take(&T.tex[__builtin_ctz(b)], 8);
    for (u32 b = (T.stream_on | T.freq_on) & ~q->slot_on; b; b &= b - 1) T.stream[__builtin_ctz(b)] = {nullptr, 0, 0, 1};
    for (u32 b = q->slot_on; b; b &= b - 1) { Slot v; take(&v, sizeof v); T.stream[__builtin_ctz(b)] = {v.vb, v.offset, v.stride, v.freq}; }
    T.tex_on = q->tex_on; T.stream_on = q->stream_on; T.freq_on = q->freq_on;
    for (u32 k = 0; k < 2; ++k) if (q->hi[k] > q->lo[k]) { take((k ? T.psf : T.vsf)[q->lo[k]], 16u * (q->hi[k] - q->lo[k])); ++(k ? T.ps_rev : T.vs_rev); }
  }
  void visible(const D3dDraw& d) {
    D3dRes* vb = T.stream[0].vb; const cull::Result c = cutter.cut(T, d, vb && !((Twin*)vb)->varies && !(T.ib && ((Twin*)T.ib)->varies) ? &((Twin*)vb)->meshes : nullptr, T.ib ? ((Twin*)T.ib)->serial : 0, T.vs ? ((Twin*)T.vs)->serial : 0); if (c.all) return in->draw(T, d);
    if (!c.n && !cutter.check) return;
    D3dDraw o = d; o.parts = c.parts; o.n_parts = c.n; o.gone = c.gone; o.n_gone = c.n_gone; in->draw(T, o);
  }
  void one(const Rec* r) {
    switch (r->type) {
      case Skip: case Blob: break;
      case Range: { auto* q = (const RangeRec*)r; D3dRes& t = q->t->r; u32 own = t.mem; t.mem = q->mem; t.dirty_lo = q->lo; t.dirty_hi = q->hi; t.dirty = true; ++t.rev; if (!q->t->meshes.empty()) q->t->varies = true, q->t->meshes.clear(); in->sync(&t); t.dirty = false; if (!(t.usage & 0x200)) t.mem = own; break; }   // a mesh of it would keep the boxes of other contents
      case Level: { auto* q = (const LevelRec*)r; auto& l = q->t->r.levels[q->level]; l.mem = q->mem; l.dirty = q->t->r.dirty = true; break; }
      case Sync: { D3dRes& t = ((const TwinRec*)r)->t->r; in->sync(&t); t.dirty = false; for (auto& l : t.levels) l.dirty = false; break; }
      case Draw: { auto* q = (const DrawRec*)r; apply(q); visible(q->d); break; }
      case Clear: { auto* q = (const DrawRec*)r; apply(q); in->clear(T, q->flags, q->color, q->z, q->stencil); break; }
      case Copy: { auto* q = (const CopyRec*)r; in->copy(q->a, q->has_a ? q->ar : nullptr, q->b, q->has_b ? q->br : nullptr, q->linear); break; }
      case Release: { Twin* t = ((const TwinRec*)r)->t; in->release(&t->r); delete t; break; }
      case Init: in->init(((const InitRec*)r)->w, ((const InitRec*)r)->h); break;
      case Back: { Twin* t = ((const TwinRec*)r)->t; in->set_back(t ? &t->r : nullptr); break; }
      case Present: in->present(); break;
    }
  }
  void run() {
    u64 at = 0, t0 = plat_ticks();
    for (;;) {
      if (at == head.load(std::memory_order_acquire)) {
        busy += plat_ticks() - t0; u32 naps = 0; while (at == head.load(std::memory_order_acquire) && ++naps < 24 && plat_nap()) {}   // waking a sleeping thread costs the game thread more than a few looks from here
        if (at != head.load(std::memory_order_acquire)) { t0 = plat_ticks(); continue; }
        std::unique_lock l(m); asleep.store(true); work.wait(l, [&] { return head.load() != at; }); asleep.store(false); l.unlock(); t0 = plat_ticks();
      }
      const Rec* r = (const Rec*)(base + at % kRing); u32 size = r->size; bool end = r->type == Present;
      if (end) busy += plat_ticks() - t0;
      one(r); at += size;
      if (end) { t0 = plat_ticks(); freed.store(at, std::memory_order_release); if (++frames % 300 == 0) { host_log("render thread: %.2f ms per frame, %.0fk of %.0fk indices outside the view", (double)busy * 1000 / (double)plat_tick_rate() / 300, (double)cutter.left / 300e3, (double)cutter.seen / 300e3); busy = cutter.left = cutter.seen = 0; } }
      done.store(at); if (at >= want.load()) { std::lock_guard l(m); idle.notify_all(); }
    }
  }
};
}  // namespace

Gpu* gpu_async(Gpu* in) {
  u32 r = guest_alloc(kRing, 4096, false); if (!r) { host_log("render: no memory for the queue, drawing on the game thread"); return in; }
  Async* a = new Async(in, r); if (plat_render_thread([](void* p) { ((Async*)p)->run(); }, a)) return a;
  host_log("render: no thread, drawing on the game thread"); return in;
}
