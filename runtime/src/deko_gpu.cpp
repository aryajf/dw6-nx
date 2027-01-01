// deko3d backend: turns the tracked Direct3D 9 state into command lists.
#include <switch.h>
#include <deko3d.h>
#include <sys/stat.h>
#include <algorithm>
#include <map>
#include <unordered_map>
#include "gpu.h"

namespace {
constexpr u32 kFrames = 2, kScreens = 3, kCmdBytes = 4 << 20, kRingBytes = 24 << 20, kImages = 8192, kSamplers = 1024, kImageBlock = 64 << 20;
u32 align(u32 v, u32 a) { return (v + a - 1) & ~(a - 1); }

struct Pool {                              // first-fit allocator over deko3d memory blocks
  u32 flags, block; DkDevice dev;
  struct Block { DkMemBlock mem; std::map<u32, u32> free; }; std::vector<Block> blocks;
  struct Slot { int b = -1; u32 off = 0, size = 0; };
  DkMemBlock add(u32 size) {
    DkMemBlockMaker m; dkMemBlockMakerDefaults(&m, dev, align(size, DK_MEMBLOCK_ALIGNMENT)); m.flags = flags;
    DkMemBlock b = dkMemBlockCreate(&m); if (b) blocks.push_back({b, {{0, align(size, DK_MEMBLOCK_ALIGNMENT)}}}); return b;
  }
  Slot take(u32 size, u32 al) {
    size = align(size, 256);
    for (int pass = 0; pass < 2; ++pass) {
      for (size_t i = 0; i < blocks.size(); ++i) for (auto it = blocks[i].free.begin(); it != blocks[i].free.end(); ++it) {
        u32 p = align(it->first, al), pad = p - it->first; if (it->second < pad + size) continue;
        u32 base = it->first, left = it->second - pad - size; blocks[i].free.erase(it);
        if (pad) blocks[i].free[base] = pad;
        if (left) blocks[i].free[p + size] = left;
        return {(int)i, p, size};
      }
      if (!add(std::max(block, size + al))) break;
    }
    host_log("deko: out of GPU memory for %u bytes", size); return {};
  }
  void give(Slot s) {
    if (s.b < 0) return;
    auto& f = blocks[(size_t)s.b].free; auto n = f.lower_bound(s.off); u32 size = s.size;
    if (n != f.end() && s.off + size == n->first) { size += n->second; n = f.erase(n); }
    if (n != f.begin()) { auto p = std::prev(n); if (p->first + p->second == s.off) { p->second += size; return; } }
    f[s.off] = size;
  }
  DkMemBlock mem(Slot s) { return blocks[(size_t)s.b].mem; }
  DkGpuAddr gpu(Slot s) { return dkMemBlockGetGpuAddr(mem(s)) + s.off; }
  u8* cpu(Slot s) { return (u8*)dkMemBlockGetCpuAddr(mem(s)) + s.off; }
};

struct Tex { DkImage image; DkImageFormat fmt; Pool::Slot slot; u32 id = 0; bool depth = false, target = false; };
constexpr u32 kFresh = DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache;
struct Buf { Pool::Slot slot; u64 frame = 0; u32 rev = 0, lo = 0, hi = 0; DkGpuAddr at = 0; };   // slot: static buffers; the rest: where [lo, hi) of a dynamic one lies in this frame's ring
struct Shd { DkShader sh; bool ok = false; u32 consts = 0; std::vector<std::pair<u32, u32>> inputs; };   // usage | index << 8 -> v register
struct Frame { DkMemBlock cmd_mem, ring; DkCmdBuf cmd; DkFence fence; u32 used = 0; bool pending = false, shown = false, scene = false; std::vector<Pool::Slot> dead_img, dead_rt, dead_buf; std::vector<u32> dead_id; std::vector<DkMemBlock> extra; };

// deko3d picks blocks two rows of GOBs tall for images 6 to 8 rows high, yet reserves memory for blocks of one. The copy engine
// then puts half of the image where the texture unit does not look and over the next image. This picks a size that fits.
void tile_size(DkImageLayoutMaker* m, u32 rows) {
  u32 g = (rows + rows / 2 + 7) / 8, t = 0; while (t < 4 && (2u << t) <= g) ++t;
  while (t && rows <= 8u << (t - 1)) --t;
  m->flags |= DkImageFlags_CustomTileSize; m->tileSize = (DkTileSize)t;
}
DkImageFormat format(u32 f) {
  switch (f) {
    case 21: return DkImageFormat_BGRA8_Unorm; case 22: return DkImageFormat_BGRX8_Unorm; case 32: return DkImageFormat_RGBA8_Unorm;
    case 23: return DkImageFormat_BGR565_Unorm; case 25: case 24: return DkImageFormat_BGR5A1_Unorm; case 26: return DkImageFormat_RGBA4_Unorm;
    case 28: case 50: return DkImageFormat_R8_Unorm; case 51: return DkImageFormat_RG8_Unorm; case 31: return DkImageFormat_RGB10A2_Unorm;
    case 34: return DkImageFormat_RG16_Unorm; case 36: return DkImageFormat_RGBA16_Unorm; case 111: return DkImageFormat_R16_Float; case 112: return DkImageFormat_RG16_Float;
    case 113: return DkImageFormat_RGBA16_Float; case 114: return DkImageFormat_R32_Float; case 115: return DkImageFormat_RG32_Float; case 116: return DkImageFormat_RGBA32_Float;
    case 75: case 77: case 79: return DkImageFormat_Z24S8; case 80: return DkImageFormat_Z16; case 82: return DkImageFormat_ZF32;
    case 0x31545844: return DkImageFormat_RGBA_BC1; case 0x32545844: case 0x33545844: return DkImageFormat_RGBA_BC2; case 0x34545844: case 0x35545844: return DkImageFormat_RGBA_BC3;
  }
  return DkImageFormat_None;
}
void swizzle(u32 f, DkImageView* v) {
  auto set = [&](DkImageSwizzle r, DkImageSwizzle g, DkImageSwizzle b, DkImageSwizzle a) { v->swizzle[0] = r; v->swizzle[1] = g; v->swizzle[2] = b; v->swizzle[3] = a; };
  const auto R = DkImageSwizzle_Red, G = DkImageSwizzle_Green, B = DkImageSwizzle_Blue, A = DkImageSwizzle_Alpha, O = DkImageSwizzle_One, Z = DkImageSwizzle_Zero;
  if (f == 28) set(Z, Z, Z, R); else if (f == 50) set(R, R, R, O); else if (f == 51) set(R, R, R, G); else if (f == 26) set(B, G, R, A); else if (f == 22 || f == 24) set(R, G, B, O);
  else if (f == 111 || f == 114) set(R, O, O, O); else if (f == 112 || f == 115 || f == 34) set(R, G, O, O); else if (f == 75 || f == 77 || f == 80) set(R, R, R, R);
}

struct Deko : Gpu {
  DkDevice dev; DkQueue queue; Pool img{}, rts{}, buf{}, code{};   // rts: render targets apart, their compressed memory must not turn into a texture later
  DkSwapchain swap = nullptr; DkImage screen[kScreens]; Pool::Slot screen_slot[kScreens]; u32 sw = 0, sh = 0;
  Frame fr[kFrames]; u32 cur = 0; Frame* f; DkCmdBuf c; Pool::Slot desc; std::vector<u32> ids; std::unordered_map<u64, u32> samplers; u32 stage_key[16][11] = {}, stage_id[16] = {};
  Shd builtin[3]; bool need_null = true; u32 draws = 0; const Shd *bound_vs = nullptr, *bound_ps = nullptr; u32 last_rs = 0, last_vsc = 0, last_psc = 0, last_vsn = 0, last_psn = 0; DkBufExtents vsc{}, psc{};
  std::unordered_map<u64, std::pair<u32, u32>> pack; FILE* pack_file = nullptr; std::map<u32, u64> skipped; D3dRes* back = nullptr; bool textures_dirty = true;
  const D3dRes* last_decl = nullptr; const Shd* last_dvs = nullptr; u32 last_nb = ~0u, vx_key[5] = {}, px_key = 0; DkGpuAddr vx_at = 0, px_at = 0; DkBufExtents last_u[4] = {}; DkVtxBufferState last_bs[16] = {}; DkResHandle last_th[16] = {}; bool th_valid = false;   // what the command list already has
  Scale scale; float fx = 1, fy = 1; double busy = 0; u32 calm = 0, hold = 0; Pool::Slot marks; struct Mark { u32 w, h, ms, draws, verts; }; std::vector<Mark> marked; u32 mark_draws = 0, mark_verts = 0; int mark_frame = -1;
  const D3dRes *bound_rt = nullptr, *bound_ds = nullptr; u64 frame_no = 0; bool target_valid = false; u64 epoch = 0, waited = 0, gpu_ticks = 0; Pool::Slot stamps; u32 last_used = 0;

  Deko() {
    DkDeviceMaker m; dkDeviceMakerDefaults(&m); m.cbDebug = [](void*, const char* where, DkResult r, const char* text) { static u32 n = 0; if (n++ < 60) host_log("deko: %s: result %d: %s", where, (int)r, text ? text : ""); }; dev = dkDeviceCreate(&m);
    DkQueueMaker q; dkQueueMakerDefaults(&q, dev); q.flags = DkQueueFlags_Graphics; queue = dkQueueCreate(&q);
    img = {DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, kImageBlock, dev, {}}; buf = {DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, 16 << 20, dev, {}};
    code = {DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, 4 << 20, dev, {}}; rts = {DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, 32 << 20, dev, {}};
    for (auto& x : fr) {
      DkMemBlockMaker b; dkMemBlockMakerDefaults(&b, dev, kCmdBytes); b.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached; x.cmd_mem = dkMemBlockCreate(&b);
      b.size = kRingBytes; x.ring = dkMemBlockCreate(&b); DkCmdBufMaker cm; dkCmdBufMakerDefaults(&cm, dev); cm.userData = this; cm.cbAddMem = more_commands; x.cmd = dkCmdBufCreate(&cm);
    }
    marks = buf.take(1024, 256); stamps = buf.take(256, 256); memset(buf.cpu(stamps), 0, 256);
    desc = buf.take(kImages * sizeof(DkImageDescriptor) + kSamplers * sizeof(DkSamplerDescriptor), 256);
    for (u32 i = kImages; i > 1; --i) ids.push_back(i - 1);
    pack_file = fopen("romfs:/shaders.pak", "rb"); if (!pack_file) pack_file = fopen((plat_root() + "shaders.pak").c_str(), "rb"); u32 n = 0;   // in the NRO, so that an update brings them along
    if (pack_file && fread(&n, 4, 1, pack_file) == 1) for (u32 i = 0; i < n; ++i) { struct { u64 h; u32 off, size; } e; if (fread(&e, 16, 1, pack_file) != 1) break; pack[e.h] = {e.off, e.size}; }
    host_log("deko: %u shaders in the pack", (u32)pack.size()); begin();
  }
  DkGpuAddr sampler_base() { return buf.gpu(desc) + kImages * sizeof(DkImageDescriptor); }
  void begin() {
    f = &fr[cur]; c = f->cmd; ++epoch;
    if (f->pending) { u64 t = armGetSystemTick(); dkFenceWait(&f->fence, -1); waited += armGetSystemTick() - t; f->pending = false; const u64* q = (const u64*)(buf.cpu(stamps) + 32 * cur); u64 now = q[3] > q[1] ? q[3] - q[1] : 0; const u64* w = (const u64*)(buf.cpu(stamps) + 128 + 32 * cur); if (f->shown && w[3] > w[1]) now -= std::min(now, w[3] - w[1]); gpu_ticks += now; if (f->shown) adapt((double)dkTimestampToNs(now) / 1e6, f->scene); f->shown = false; if (mark_frame == (int)cur) passes(); }   // counter reports: value, time
    for (auto s : f->dead_img) img.give(s);
    for (auto s : f->dead_rt) rts.give(s);
    for (auto s : f->dead_buf) buf.give(s);
    for (u32 i : f->dead_id) ids.push_back(i);
    f->dead_img.clear(); f->dead_rt.clear(); f->dead_buf.clear(); f->dead_id.clear(); f->used = 0;
    dkCmdBufClear(c); for (auto m : f->extra) dkMemBlockDestroy(m);
    f->extra.clear(); dkCmdBufAddMemory(c, f->cmd_mem, 0, kCmdBytes);
    // The CPU rewrote the ring. deko3d drops the GPU's cached copy at the end of a submission, but without waiting for the draws
    // that are still reading, so old 128-byte pieces could survive and end up in textures, vertices and bone matrices.
    dkCmdBufBarrier(c, DkBarrier_Full, kFresh);
    dkCmdBufReportCounter(c, DkCounter_Timestamp, buf.gpu(stamps) + 32 * cur); dkCmdBufBindImageDescriptorSet(c, buf.gpu(desc), kImages); dkCmdBufBindSamplerDescriptorSet(c, sampler_base(), kSamplers); target_valid = false; draws = 0; bound_vs = bound_ps = nullptr; last_decl = nullptr; last_dvs = nullptr; last_nb = ~0u; vx_at = px_at = 0; memset(last_u, 0, sizeof last_u); th_valid = false; last_rs = last_vsc = last_psc = 0; if (need_null) null_texture();
  }
  // One step down when the GPU needs more than a refresh lasts, one step up when the larger picture would fit with room to spare.
  void adapt(double ms, bool scene) {
    busy = busy > 0 ? busy + (ms - busy) * 0.15 : ms; g_gpu_ms.store((float)busy, std::memory_order_relaxed); static const u32 low = (u32)std::clamp(config_int("scene_scale_min"), 50, 100); static const bool on = config_int("dynamic_resolution") != 0;
    if (!on || !scene || hold) { if (hold) --hold; return; }   // menus go straight to the screen: a smaller scene would not help them
    u32 p = scale.pct, up = std::min(p + 5, 100u); double grow = (double)(up * up) / (double)(p * p);
    if (busy > 15.6 && p > low) { p = std::max(p - (busy > 19 ? 15 : busy > 17 ? 10 : 5), low); calm = 0; }
    else if (p < 100 && busy * grow < 15.0) { if (++calm < 60) return; p = up; calm = 0; } else { calm = 0; return; }
    scale.pct = p; g_scene_pct.store(p, std::memory_order_relaxed); busy = 0; hold = 6; static u32 n = 0; if (n++ < 200) host_log("deko: scene at %u%% (GPU %.1f ms)", p, ms);
  }
  // Now and then one frame is timed pass by pass, for the log.
  void mark(const D3dRes* r) {
    if (mark_frame != (int)cur || marked.size() >= 60) return;
    if (!marked.empty()) { marked.back().draws = mark_draws; marked.back().verts = mark_verts; }
    mark_draws = mark_verts = 0; dkCmdBufReportCounter(c, DkCounter_Timestamp, buf.gpu(marks) + 16 * marked.size()); D3dRes* o = ms_owner((D3dRes*)r); marked.push_back(r ? Mark{o->gw ? o->gw : r->w, o->gh ? o->gh : r->h, o->ms ? o->samples : 0, 0, 0} : Mark{});
  }
  void passes() {
    std::string t; const u64* q = (const u64*)buf.cpu(marks); mark_frame = -1; char n[96];
    for (size_t i = 0; i + 1 < marked.size(); ++i) { auto& m = marked[i]; snprintf(n, sizeof n, "%s %ux%u%s %.2f ms (%u draws, %uk vertices)", i ? "," : "", m.w, m.h, m.ms ? " AA" : "", (double)dkTimestampToNs(q[2 * i + 3] - q[2 * i + 1]) / 1e6, m.draws, m.verts / 1000); if (t.size() < 1500) t += n; }
    host_log("deko: passes:%s", t.c_str());
  }
  void drop(D3dRes* r) {                   // images of a render target, still used by commands of this frame
    for (void** g : {&r->gpu, &r->gpu_ms}) if (Tex* t = (Tex*)*g) { f->dead_rt.push_back(t->slot); f->dead_id.push_back(t->id); delete t; *g = nullptr; }
    r->ms_dirty = false; target_valid = false;
  }
  void follow(D3dRes* r, const D3dRes* z) {   // the same picture in the size of the depth buffer
    Tex* old = (Tex*)r->gpu; r->gpu = nullptr; u32 w = r->gw ? r->gw : r->w, h = r->gh ? r->gh : r->h; drop(r); r->gw = z->gw; r->gh = z->gh; if (!old) return;
    if (Tex* t = tex(r)) { DkImageView sv, dv; dkImageViewDefaults(&sv, &old->image); dkImageViewDefaults(&dv, &t->image); DkImageRect a{0, 0, 0, w, h, 1}, b{0, 0, 0, r->gw ? r->gw : r->w, r->gh ? r->gh : r->h, 1};
      dkCmdBufBarrier(c, DkBarrier_Fragments, DkInvalidateFlags_Image); dkCmdBufBlitImage(c, &sv, &a, &dv, &b, DkBlitFlag_FilterLinear, 0); dkCmdBufBarrier(c, DkBarrier_Primitives, DkInvalidateFlags_Image); }
    f->dead_rt.push_back(old->slot); f->dead_id.push_back(old->id); delete old;
  }
  void submit(bool wait) {
    __asm__ volatile("dsb sy" ::: "memory");   // everything written for the GPU has left the CPU
    dkCmdBufReportCounter(c, DkCounter_Timestamp, buf.gpu(stamps) + 32 * cur + 16); dkCmdBufSignalFence(c, &f->fence, true); dkQueueSubmitCommands(queue, dkCmdBufFinishList(c)); dkQueueFlush(queue); f->pending = true;
    if (wait) { dkQueueWaitIdle(queue); f->pending = false; }
  }
  static void more_commands(void* p, DkCmdBuf cb, size_t min) {   // only for unusually heavy frames
    Deko* g = (Deko*)p; DkMemBlockMaker m; dkMemBlockMakerDefaults(&m, g->dev, align((u32)std::max<size_t>(min, 1 << 20), DK_MEMBLOCK_ALIGNMENT)); m.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock b = dkMemBlockCreate(&m); g->f->extra.push_back(b); dkCmdBufAddMemory(cb, b, 0, dkMemBlockGetSize(b));
  }
  // Descriptor 0: opaque black, what Direct3D 9 returns for an empty texture stage.
  void null_texture() {
    need_null = false; DkImageLayoutMaker m; dkImageLayoutMakerDefaults(&m, dev); m.format = DkImageFormat_RGBA8_Unorm; m.dimensions[0] = m.dimensions[1] = 4; m.flags = DkImageFlags_Usage2DEngine; DkImageLayout l; dkImageLayoutInitialize(&l, &m);
    auto s = img.take((u32)dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l)); static DkImage im; dkImageInitialize(&im, &l, img.mem(s), s.off); DkImageView v; dkImageViewDefaults(&v, &im);
    Ring g = ring(64); for (u32 i = 0; i < 16; ++i) ((u32*)g.cpu)[i] = 0xFF000000; DkCopyBuf b{g.gpu, 0, 0}; DkImageRect r{0, 0, 0, 4, 4, 1}; dkCmdBufCopyBufferToImage(c, &b, &v, &r, 0);
    DkImageDescriptor d; dkImageDescriptorInitialize(&d, &v, false, false); dkCmdBufPushData(c, buf.gpu(desc), &d, sizeof d); DkSampler q; dkSamplerDefaults(&q); DkSamplerDescriptor e; dkSamplerDescriptorInitialize(&e, &q); dkCmdBufPushData(c, sampler_base(), &e, sizeof e);
    samplers[0] = 0; dkCmdBufBarrier(c, DkBarrier_Primitives, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
  }
  // A split throws away earlier ring data, so a draw asks for all it may need before it takes the first piece.
  void reserve(u32 bytes) { if (f->used + bytes + 8192 > kRingBytes) { host_log("deko: frame ring full, splitting the frame"); submit(true); begin(); } }
  struct Ring { u8* cpu; DkGpuAddr gpu; };
  Ring ring(u32 size, u32 al = 256) {
    u32 o = align(f->used, al);
    if (o + size > kRingBytes) { host_log("deko: frame ring full, splitting the frame"); submit(true); begin(); o = 0; }
    f->used = o + size; return {(u8*)dkMemBlockGetCpuAddr(f->ring) + o, dkMemBlockGetGpuAddr(f->ring) + o};
  }

  void init(u32 w, u32 h) override {
    dkQueueWaitIdle(queue); u32 nw = w > 1280 ? 1920 : 1280, nh = w > 1280 ? 1080 : 720; (void)h;
    if (swap && nw == sw) return;
    if (swap) { dkSwapchainDestroy(swap); for (auto s : screen_slot) rts.give(s); }
    sw = nw; sh = nh; DkImage const* p[kScreens]; nwindowSetDimensions(nwindowGetDefault(), sw, sh);
    for (u32 i = 0; i < kScreens; ++i) {
      DkImageLayoutMaker m; dkImageLayoutMakerDefaults(&m, dev); m.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine | DkImageFlags_HwCompression; m.format = DkImageFormat_RGBA8_Unorm; m.dimensions[0] = sw; m.dimensions[1] = sh;
      DkImageLayout l; dkImageLayoutInitialize(&l, &m); screen_slot[i] = rts.take((u32)dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l)); dkImageInitialize(&screen[i], &l, rts.mem(screen_slot[i]), screen_slot[i].off); p[i] = &screen[i];
    }
    DkSwapchainMaker s; dkSwapchainMakerDefaults(&s, dev, nwindowGetDefault(), p, kScreens); swap = dkSwapchainCreate(&s); host_log("deko: swapchain %ux%u", sw, sh);
  }

  // ---- textures
  Tex* tex(D3dRes* r) { if (r->parent) r = r->parent; return r->gpu ? (Tex*)r->gpu : make(r, 0, r->gpu); }
  Tex* target(D3dRes* r) { r = ms_owner(r); if (!r->ms) return tex(r); r->ms_dirty = true; return r->gpu_ms ? (Tex*)r->gpu_ms : make(r, r->samples, r->gpu_ms); }   // what is drawn into
  Tex* make(D3dRes* r, u32 samples, void*& slot) {
    DkImageFormat fm = format(r->format); if (fm == DkImageFormat_None) { if (!skipped[r->format]++) host_log("deko: no format for %08x", r->format); return nullptr; }
    Tex* t = new Tex; t->fmt = fm; t->depth = r->usage & 2 || r->format == 75 || r->format == 77 || r->format == 80; t->target = t->depth || (r->usage & 1);
    DkImageLayoutMaker m; dkImageLayoutMakerDefaults(&m, dev); m.type = r->type == D3dRes::CubeTexture ? DkImageType_Cubemap : samples ? DkImageType_2DMS : DkImageType_2D; if (samples) m.msMode = samples == 2 ? DkMsMode_2x : DkMsMode_4x; m.format = fm; const u32 rw = r->gw ? r->gw : r->w, rh = r->gh ? r->gh : r->h; m.dimensions[0] = rw; m.dimensions[1] = rh; m.mipLevels = r->mips;
    m.flags = (t->target ? DkImageFlags_UsageRender | DkImageFlags_HwCompression : 0) | DkImageFlags_Usage2DEngine;
    bool bc = false; d3d_block_bytes(r->format, &bc); tile_size(&m, bc ? (rh + 3) / 4 : samples == 4 ? 2 * rh : rh); DkImageLayout l; dkImageLayoutInitialize(&l, &m);
    Pool& pool = t->target ? rts : img; t->slot = pool.take((u32)dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l)); if (t->slot.b < 0 || ids.empty()) { delete t; return nullptr; }
    dkImageInitialize(&t->image, &l, pool.mem(t->slot), t->slot.off); t->id = ids.back(); ids.pop_back();
    DkImageView v; dkImageViewDefaults(&v, &t->image); swizzle(r->format, &v); DkImageDescriptor d; dkImageDescriptorInitialize(&d, &v, false, false);
    if (!samples) { dkCmdBufPushData(c, buf.gpu(desc) + t->id * sizeof d, &d, sizeof d); dkCmdBufBarrier(c, DkBarrier_Primitives, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image); }
    slot = t; return t;
  }
  void upload(D3dRes* r) {
    if (r->parent) r = r->parent;
    const bool fresh = !r->gpu; Tex* t = tex(r); if (!t || !(r->dirty || fresh)) return;
    r->dirty = false; if (t->target) return;
    bool any = false, bc; u32 b = d3d_block_bytes(r->format, &bc); if (draws) dkCmdBufBarrier(c, DkBarrier_Primitives, 0);
    for (size_t i = 0; i < r->levels.size(); ++i) {
      auto& l = r->levels[i]; const bool blank = !l.mem; if (!fresh && (!l.dirty || blank)) continue;   // nothing written yet: black, not what the memory held before
      l.dirty = false; Ring g{}; Pool::Slot big;
      if (l.bytes > kRingBytes / 4) { big = buf.take(l.bytes, 256); if (big.b < 0) continue; g = {buf.cpu(big), buf.gpu(big)}; f->dead_buf.push_back(big); } else g = ring(l.bytes);
      if (blank) memset(g.cpu, 0, l.bytes);
      else if (r->format == 24 || r->format == 25) { for (u32 k = 0; k < l.bytes; k += 2) *(u16*)(g.cpu + k) = rd<u16>(l.mem + k); } else memcpy(g.cpu, g_mem + l.mem, l.bytes);
      DkImageView v; dkImageViewDefaults(&v, &t->image); v.mipLevelOffset = (u8)(i % r->mips); if (r->type == D3dRes::CubeTexture) { v.type = DkImageType_2D; v.layerOffset = (u16)(i / r->mips); v.layerCount = 1; }
      DkCopyBuf s{g.gpu, bc ? 0 : l.pitch % b ? 0 : l.pitch, 0}; DkImageRect d{0, 0, 0, l.w, l.h, 1}; dkCmdBufCopyBufferToImage(c, &s, &v, &d, 0); any = true;
      if (r->levels.size() > 1 && r->pool != 1) { /* default-pool data stays in guest memory for later locks */ }
    }
    if (any) dkCmdBufBarrier(c, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);   // the copy engine is only waited for by a full barrier
  }
  void resolve(D3dRes* r) {                // averages the samples: the 2D engine filters four into one while it copies
    r = ms_owner(r); if (!r->ms_dirty || !r->gpu_ms) return;
    r->ms_dirty = false; Tex *s = (Tex*)r->gpu_ms, *d = tex(r); if (!d || s->depth) return;
    DkImageView sv, dv; dkImageViewDefaults(&sv, &s->image); dkImageViewDefaults(&dv, &d->image);
    dkCmdBufBarrier(c, DkBarrier_Fragments, DkInvalidateFlags_Image); dkCmdBufResolveImage(c, &sv, &dv); dkCmdBufBarrier(c, DkBarrier_Primitives, DkInvalidateFlags_Image);
    if (r == ms_owner((D3dRes*)bound_rt)) target_valid = false;   // drawing on makes it dirty again
  }
  u32 sampler(const D3dState& s, u32 i, bool mips, bool scaled) {
    const u32* q = s.samp[i]; const u32 k[11] = {q[1], q[2], q[3], q[4], scaled ? 2 : q[5], scaled ? 2 : q[6], mips ? q[7] : 0, q[8], q[9], q[10], 1}; if (!memcmp(k, stage_key[i], sizeof k)) return stage_id[i];
    u64 hk = 0xCBF29CE484222325ull; for (u32 x : k) hk = (hk ^ x) * 0x100000001B3ull;
    memcpy(stage_key[i], k, sizeof k); auto it = samplers.find(hk); if (it != samplers.end()) return stage_id[i] = it->second;
    u32 id = (u32)samplers.size(); if (id >= kSamplers) return stage_id[i] = 0;
    static const u32 aniso = (u32)std::clamp(config_int("anisotropy"), 1, 16);
    static const DkWrapMode w[] = {DkWrapMode_Repeat, DkWrapMode_Repeat, DkWrapMode_MirroredRepeat, DkWrapMode_ClampToEdge, DkWrapMode_ClampToBorder, DkWrapMode_MirrorClampToEdge};
    DkSampler d; dkSamplerDefaults(&d); for (int j = 0; j < 3; ++j) d.wrapMode[j] = w[k[(size_t)j] < 6 ? k[(size_t)j] : 1];
    d.magFilter = k[4] >= 2 ? DkFilter_Linear : DkFilter_Nearest; d.minFilter = k[5] >= 2 ? DkFilter_Linear : DkFilter_Nearest; d.mipFilter = !k[6] ? DkMipFilter_None : k[6] >= 2 ? DkMipFilter_Linear : DkMipFilter_Nearest;
    memcpy(&d.lodBias, &k[7], 4); d.lodClampMin = (float)k[8]; d.maxAnisotropy = k[5] == 3 ? (float)std::max(1u, std::min(k[9], aniso)) : 1.0f; for (int j = 0; j < 4; ++j) d.borderColor[j].value_f = (float)((k[3] >> (j == 3 ? 24 : 16 - 8 * j)) & 255) / 255.0f;
    DkSamplerDescriptor e; dkSamplerDescriptorInitialize(&e, &d); dkCmdBufPushData(c, sampler_base() + id * sizeof e, &e, sizeof e); dkCmdBufBarrier(c, DkBarrier_Primitives, DkInvalidateFlags_Descriptors);
    return stage_id[i] = samplers[hk] = id;
  }

  // ---- shaders
  bool load(Shd* s, u64 h) {
    auto it = pack.find(h); if (it == pack.end()) { host_log("deko: shader %016llx is not in shaders.pak", (unsigned long long)h); return false; }
    auto slot = code.take(it->second.second + DK_SHADER_CODE_UNUSABLE_SIZE, DK_SHADER_CODE_ALIGNMENT); if (slot.b < 0) return true;
    fseek(pack_file, (long)it->second.first, SEEK_SET); if (fread(code.cpu(slot), 1, it->second.second, pack_file) != it->second.second) return true;
    DkShaderMaker m; dkShaderMakerDefaults(&m, code.mem(slot), slot.off); dkShaderInitialize(&s->sh, &m); s->ok = dkShaderIsValid(&s->sh); return true;
  }
  Shd* fixed(u32 i) {                      // stand-ins for the fixed pipeline: 0 screen-space vertices, 1 texture * colour, 2 colour (tools/recomp/builtin/)
    Shd* s = &builtin[i]; if (!s->ok && !s->consts) { s->consts = 1; load(s, i + 1); s->inputs = {{9, 0}, {10, 1}, {5, 2}}; } return s;
  }
  Shd* shader(D3dRes* r) {
    if (r->gpu) return (Shd*)r->gpu;
    Shd* s = new Shd; r->gpu = s; u64 h = shader_hash(r->code); bool rel = false;
    if (!load(s, h)) {                      // saved so that the pack can be completed on the PC
      mkdir((plat_write_root() + "shaders_missing").c_str(), 0777); char n[64]; snprintf(n, sizeof n, "shaders_missing/%016llx.bin", (unsigned long long)h);
      if (FILE* o = fopen((plat_write_root() + n).c_str(), "wb")) { fwrite(r->code.data(), 4, r->code.size(), o); fclose(o); }
      return s;
    }
    for (size_t p = 1; p < r->code.size() && r->code[p] != 0xFFFF;) {   // how many float constants it can read
      u32 k = r->code[p], n = (k & 0xFFFF) == 0xFFFE ? (k >> 16) & 0x7FFF : (k >> 24) & 15, op = k & 0xFFFF;
      if (op != 0xFFFE && op != 81 && op != 31 && op != 47 && op != 48) for (u32 j = 1; j <= n; ++j) { u32 t = r->code[p + j]; if (t >> 31 && (((t >> 28) & 7) | ((t >> 8) & 0x18)) == 2) { s->consts = std::max(s->consts, (t & 0x7FF) + 4); if (t & 0x2000) rel = true; } }
      p += 1 + n;
    }
    if (rel) {                              // indexed: the constant table behind the version token knows the size of the array
      u32 top = 0; for (size_t p = 1; p + 7 < r->code.size() && (r->code[p] & 0xFFFF) == 0xFFFE; p += 1 + ((r->code[p] >> 16) & 0x7FFF)) if (r->code[p + 1] == 0x42415443) {
        const u8 *b = (const u8*)&r->code[p + 2], *end = (const u8*)(&r->code[p] + 1 + ((r->code[p] >> 16) & 0x7FFF)); auto u = [&](u32 o) { u32 v = 0; if (b + o + 4 <= end) memcpy(&v, b + o, 4); return v; };
        for (u32 i = 0, n = u(12), at = u(16); i < n; ++i, at += 20) if ((u(at + 4) & 0xFFFF) == 2) top = std::max(top, (u(at + 4) >> 16) + (u(at + 8) & 0xFFFF));
      }
      (void)top; s->consts = 256;             // the whole table: the game may index beyond what the shader declares (a weapon bone of a skinned shadow); Direct3D 9 then reads the registers as they stand, so the copy has to hold them all
    }
    s->consts = std::min(s->consts, 256u);
    for (size_t p = 1; p < r->code.size() && r->code[p] != 0xFFFF;) {
      u32 k = r->code[p]; if ((k & 0xFFFF) == 0xFFFE) { p += 1 + ((k >> 16) & 0x7FFF); continue; }
      if ((k & 0xFFFF) == 31) { u32 a = r->code[p + 1], b = r->code[p + 2]; if ((((b >> 28) & 7) | ((b >> 8) & 0x18)) == 1) s->inputs.push_back({(a & 31) | ((a >> 16) & 15) << 8, b & 0x7FF}); }
      p += 1 + ((k >> 24) & 15);
    }
    return s;
  }

  // ---- drawing
  static bool has_depth(const D3dState& s) { return Scale::depth_fits(s); }
  bool targets(const D3dState& s) {
    ms_back(s);
    if (target_valid && s.rt[0] == bound_rt && s.ds == bound_ds) return true;
    if (!scale.fits(s)) follow(ms_owner(s.rt[0]), s.ds);
    float nx = Scale::x(s.rt[0]), ny = Scale::y(s.rt[0]); if (nx != fx || ny != fy) { fx = nx; fy = ny; last_rs = 0; }
    mark(s.rt[0]);
    DkImageView v[5]; DkImageView const* p[4]; u32 n = 0; DkImageView const* z = nullptr;
    for (u32 i = 0; i < 4 && s.rt[i]; ++i) { Tex* t = target(s.rt[i]); if (!t) return false; dkImageViewDefaults(&v[n], &t->image); if (s.rt[i]->parent) { v[n].mipLevelOffset = (u8)(s.rt[i]->sub % s.rt[i]->parent->mips); if (s.rt[i]->parent->type == D3dRes::CubeTexture) { v[n].type = DkImageType_2D; v[n].layerOffset = (u16)(s.rt[i]->sub / s.rt[i]->parent->mips); v[n].layerCount = 1; } } p[n] = &v[n]; ++n; }
    if (has_depth(s)) if (Tex* t = target(s.ds)) { dkImageViewDefaults(&v[4], &t->image); z = &v[4]; }
    dkCmdBufBarrier(c, DkBarrier_Fragments, DkInvalidateFlags_Image); dkCmdBufBindRenderTargets(c, p, n, z);
    DkMultisampleState ms; dkMultisampleStateDefaults(&ms); ms.mode = ms.rasterizerMode = !s.rt[0] || !ms_owner(s.rt[0])->ms ? DkMsMode_1x : ms_owner(s.rt[0])->samples == 2 ? DkMsMode_2x : DkMsMode_4x; dkCmdBufBindMultisampleState(c, &ms); bound_rt = s.rt[0]; bound_ds = s.ds; target_valid = true; return n != 0;
  }
  void skip(u32 why, const char* text) { if (!skipped[why]++) host_log("deko: skipped draws: %s", text); }
  void attributes(const D3dState& s, const Shd* vs) {
    DkVtxAttribState at2[16]; u32 na = 0; for (auto& x : at2) { x = {}; x.isFixed = 1; x.size = DkVtxAttribSize_1x32; x.type = DkVtxAttribType_Float; }
    static const struct { DkVtxAttribSize s; DkVtxAttribType t; } ty[] = {{DkVtxAttribSize_1x32, DkVtxAttribType_Float}, {DkVtxAttribSize_2x32, DkVtxAttribType_Float}, {DkVtxAttribSize_3x32, DkVtxAttribType_Float}, {DkVtxAttribSize_4x32, DkVtxAttribType_Float}, {DkVtxAttribSize_4x8, DkVtxAttribType_Unorm}, {DkVtxAttribSize_4x8, DkVtxAttribType_Uscaled},
      {DkVtxAttribSize_2x16, DkVtxAttribType_Sscaled}, {DkVtxAttribSize_4x16, DkVtxAttribType_Sscaled}, {DkVtxAttribSize_4x8, DkVtxAttribType_Unorm}, {DkVtxAttribSize_2x16, DkVtxAttribType_Snorm}, {DkVtxAttribSize_4x16, DkVtxAttribType_Snorm}, {DkVtxAttribSize_2x16, DkVtxAttribType_Unorm}, {DkVtxAttribSize_4x16, DkVtxAttribType_Unorm},
      {DkVtxAttribSize_10_10_10_2, DkVtxAttribType_Uscaled}, {DkVtxAttribSize_10_10_10_2, DkVtxAttribType_Snorm}, {DkVtxAttribSize_2x16, DkVtxAttribType_Float}, {DkVtxAttribSize_4x16, DkVtxAttribType_Float}};
    for (auto& in : vs->inputs) if (in.second < 16) {
      na = std::max(na, in.second + 1);
      for (size_t k = 0; k + 1 < s.decl->code.size(); k += 2) { u32 a = s.decl->code[k], b = s.decl->code[k + 1]; if ((a & 0xFFFF) == 0xFF) break; u32 use = (b >> 16 & 0xFF) | (b >> 24) << 8; if (vs == &builtin[0] && !use) use = 9;   // see in_viewport(): the lower half of the split screen has ordinary positions
        if (use != in.first || (b & 0xFF) > 16) continue;
        auto& x = at2[in.second]; x.isFixed = 0; x.bufferId = a & 0xFFFF; x.offset = a >> 16; x.size = ty[b & 0xFF].s; x.type = ty[b & 0xFF].t; x.isBgra = (b & 0xFF) == 4; break; }
    }
    dkCmdBufBindVtxAttribState(c, at2, na);
  }
  void draw(const D3dState& s, const D3dDraw& d) override {
    if (!s.decl) return skip(3, "FVF without a declaration");
    Shd *vs = s.vs ? shader(s.vs) : fixed(0), *ps = s.ps ? shader(s.ps) : fixed(s.tss[0][1] > 1 && s.tex[0] ? 1 : 2); if (!vs->ok || !ps->ok) return skip(2, "shader missing");
    // resources first: uploads may split the frame
    DkResHandle th[16]; if (draws > 3000) { submit(true); begin(); }
    memset(th, 0, sizeof th); for (u32 m = s.tex_on & 0xFFFF; m; m &= m - 1) { u32 i = (u32)__builtin_ctz(m); D3dRes* r = s.tex[i]; if (r->ms_dirty && r != ms_owner(s.rt[0])) resolve(r); if (r->dirty || r->parent || !r->gpu) upload(r); if (Tex* t = tex(r)) th[i] = dkMakeTextureHandle(t->id, sampler(s, i, r->mips > 1, r->gw && !t->depth)); }
    u32 lo = d.indexed ? (u32)std::max(0, d.base + (i32)d.min_index) : d.start, cnt = d.indexed ? d.num_vertices : d.vertices; DkBufExtents vb[16] = {}; DkVtxBufferState bs[16] = {}; u32 nb = 0, instances = 1; i32 vbase = d.base; u32 first = d.start;
    { u32 need = 16384 + d.vertices * 4 + d.up_stride * (cnt + d.min_index); for (u32 m = s.stream_on; m; m &= m - 1) { u32 i = (u32)__builtin_ctz(m); need += std::max(s.stream[i].vb->dirty ? s.stream[i].vb->size : 0, (cnt + 1) * s.stream[i].stride) + 512; } if (s.ib && s.ib->dirty) need += s.ib->size; reserve(std::min(need, kRingBytes - 16384)); }
    if (d.up_vertices) { Ring g = ring(d.up_stride * (cnt + (d.indexed ? d.min_index : 0))); u32 n = d.up_stride * (cnt + (d.indexed ? d.min_index : 0)); memcpy(g.cpu, g_mem + d.up_vertices, n); vb[0] = {g.gpu, n}; bs[0] = {d.up_stride, 0}; nb = 1; first = 0; vbase = 0; }
    else {
      if (s.freq_on) for (u32 i = 0; i < 16; ++i) if (s.stream[i].freq & 0x40000000) instances = s.stream[i].freq & 0x3FFFFFFF;
      bool shift = false; for (u32 m = s.stream_on; m; m &= m - 1) if (s.stream[__builtin_ctz(m)].vb->usage & 0x200) shift = true;
      for (u32 m = s.stream_on; m; m &= m - 1) {
        u32 i = (u32)__builtin_ctz(m); D3dRes* r = s.stream[i].vb; u32 st = s.stream[i].stride, off = s.stream[i].offset; bool inst = s.stream[i].freq & 0x80000000;
        if (shift) { u32 a = off + (inst ? 0 : lo * st), n = std::min((inst ? instances : cnt) * std::max(st, 1u), r->size > a ? r->size - a : 0); if (!st) n = std::min(64u, r->size - off);
          if (r->usage & 0x200) vb[i] = {dynamic(r, a, n), n}; else { Buf* b = buffer(r); if (!b) return; vb[i] = {buf.gpu(b->slot) + a, r->size > a ? r->size - a : 0}; } }
        else {
          Buf* b = buffer(r); if (!b) return;
          vb[i] = {buf.gpu(b->slot) + off, r->size - off};
        }
        bs[i] = {st, inst ? std::max(1u, s.stream[i].freq & 0x3FFFFFFF) : 0}; nb = i + 1;
      }
      if (shift) { if (d.indexed) vbase = -(i32)d.min_index; else first = 0; }
    }
    DkGpuAddr ia = 0; DkIdxFormat xf = DkIdxFormat_Uint16;
    if (d.indexed) {
      u32 fm = d.up_vertices ? d.up_index_format : s.ib ? s.ib->format : 101, sz = fm == 102 ? 4 : 2, src = d.up_vertices ? d.up_indices : s.ib ? s.ib->mem + d.start * sz : 0; if (!src) return;
      if (!d.up_vertices && !(s.ib->usage & 0x200)) { Buf* b = buffer(s.ib); if (!b) return; ia = buf.gpu(b->slot) + d.start * sz; } else if (d.up_vertices) { Ring g = ring(d.vertices * sz); memcpy(g.cpu, g_mem + src, d.vertices * sz); ia = g.gpu; } else ia = dynamic(s.ib, d.start * sz, d.vertices * sz);
      xf = sz == 4 ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16;
    }
    post_sizes(s, -63.0f / 64 / (float)s.viewport[2], 63.0f / 64 / (float)s.viewport[3]);
    if (last_vsc != s.vs_rev || last_vsn < vs->consts) { u32 n = std::max(vs->consts, 4u) * 16; Ring g = ring(n); memcpy(g.cpu, s.vsf, n); vsc = {g.gpu, align(n, 256)}; last_vsc = s.vs_rev; last_vsn = vs->consts; }
    if (last_psc != s.ps_rev || last_psn < ps->consts) { u32 n = std::min(std::max(ps->consts, 4u), 224u) * 16; Ring g = ring(n); memcpy(g.cpu, s.psf, n); psc = {g.gpu, align(n, 256)}; last_psc = s.ps_rev; last_psn = ps->consts; }
    bool local = in_viewport(s); if (u32 k[5] = {local ? 0 : s.viewport[0], local ? 0 : s.viewport[1], s.viewport[2], s.viewport[3], s.vsb}; !vx_at || memcmp(k, vx_key, sizeof k)) {
      Ring g = ring(256); vx_at = g.gpu; memcpy(vx_key, k, sizeof k);
      float w = std::max((float)k[2], 1.0f), h = std::max((float)k[3], 1.0f), hp[4] = {63.0f / 64 / w, -63.0f / 64 / h, 0, 0}, vp[4] = {(float)k[0], (float)k[1], 2 / w, 2 / h}; memcpy(g.cpu, hp, 16); memcpy(g.cpu + 32, vp, 16);   // pixel centres sit at .0 in Direct3D 9
      memcpy(g.cpu + 16, &s.vsb, 4);       // the skinning shaders choose their number of bones with these
    }
    if (!px_at || px_key != s.psb) { Ring g = ring(256); px_at = g.gpu; px_key = s.psb; u32 v[3] = {0, 0, s.psb}; memcpy(g.cpu, v, 12); }
    if (ms_whole(s)) target_valid = false;
    if (!targets(s)) return;

    ++draws; ++mark_draws; mark_verts += d.vertices * instances; if (vs != bound_vs || ps != bound_ps) { DkShader const* sh[2] = {&vs->sh, &ps->sh}; dkCmdBufBindShaders(c, DkStageFlag_GraphicsMask, sh, 2); bound_vs = vs; bound_ps = ps; }
    DkBufExtents un[4] = {vsc, {vx_at, 256}, psc, {px_at, 256}}; auto differs = [](const DkBufExtents* x, const DkBufExtents* y) { return x[0].addr != y[0].addr || x[0].size != y[0].size || x[1].addr != y[1].addr; };
    if (differs(un, last_u)) dkCmdBufBindUniformBuffers(c, DkStage_Vertex, 0, un, 2);
    if (differs(un + 2, last_u + 2)) dkCmdBufBindUniformBuffers(c, DkStage_Fragment, 0, un + 2, 2);
    memcpy(last_u, un, sizeof un);
    if (!th_valid || memcmp(th, last_th, sizeof th)) { dkCmdBufBindTextures(c, DkStage_Fragment, 0, th, 16); memcpy(last_th, th, sizeof th); th_valid = true; }
    if (last_decl != s.decl || last_dvs != vs) { attributes(s, vs); last_decl = s.decl; last_dvs = vs; }
    if (last_nb != nb || memcmp(bs, last_bs, sizeof bs)) { dkCmdBufBindVtxBufferState(c, bs, nb); memcpy(last_bs, bs, sizeof bs); last_nb = nb; }
    dkCmdBufBindVtxBuffers(c, 0, vb, nb);
    if (last_rs != s.rs_rev) { state(s); last_rs = s.rs_rev; }
    static const DkPrimitive pr[] = {DkPrimitive_Triangles, DkPrimitive_Points, DkPrimitive_Lines, DkPrimitive_LineStrip, DkPrimitive_Triangles, DkPrimitive_TriangleStrip, DkPrimitive_TriangleFan}; DkPrimitive p = pr[d.prim < 7 ? d.prim : 4];
    if (d.indexed) { dkCmdBufBindIdxBuffer(c, xf, ia); if (!d.n_parts) dkCmdBufDrawIndexed(c, p, d.vertices, instances, 0, vbase, 0); else for (u32 i = 0; i < d.n_parts; ++i) dkCmdBufDrawIndexed(c, p, d.parts[i].count, instances, d.parts[i].start, vbase, 0); } else dkCmdBufDraw(c, p, d.vertices, instances, first, 0);
  }
  DkGpuAddr dynamic(D3dRes* r, u32 a, u32 n) {   // the same range is often drawn again for shadows and other passes
    Buf* b = (Buf*)r->gpu; if (!b) r->gpu = b = new Buf;
    if (b->frame == epoch && b->rev == r->rev && a >= b->lo && a + n <= b->hi && !((a - b->lo) & 3)) return b->at + (a - b->lo);
    Ring g = ring(std::max(n, 4u)); memcpy(g.cpu, g_mem + (u32)(r->mem + a), n); b->frame = epoch; b->rev = r->rev; b->lo = a; b->hi = a + n; b->at = g.gpu; return g.gpu;
  }
  Buf* buffer(D3dRes* r) {                 // vertex or index buffer that rarely changes: a GPU copy
    Buf* b = (Buf*)r->gpu; if (!b) { b = new Buf; b->slot = buf.take(r->size, 256); r->gpu = b; }   // a new buffer is dirty from end to end
    if (b->slot.b < 0) return nullptr;
    if (!r->dirty) return b;
    u32 lo = r->dirty_lo & ~3u, n = align(std::min(r->dirty_hi, r->size), 4) - lo; r->dirty = false;
    if (n > kRingBytes / 4) { dkQueueWaitIdle(queue); memcpy(buf.cpu(b->slot) + lo, g_mem + (u32)(r->mem + lo), n); }
    else if (n) { Ring g = ring(n); memcpy(g.cpu, g_mem + (u32)(r->mem + lo), n); if (draws) dkCmdBufBarrier(c, DkBarrier_Primitives, 0); dkCmdBufCopyBuffer(c, g.gpu, buf.gpu(b->slot) + lo, n); dkCmdBufBarrier(c, DkBarrier_Full, DkInvalidateFlags_L2Cache); }
    return b;
  }
  void state(const D3dState& s) {
    const u32* r = s.rs; auto fl = [](u32 v) { float x; memcpy(&x, &v, 4); return x; };
    DkRasterizerState rs; dkRasterizerStateDefaults(&rs); rs.cullMode = r[22] == 1 ? DkFace_None : r[22] == 2 ? DkFace_Front : DkFace_Back; rs.frontFace = DkFrontFace_CW; if (r[8] == 2) rs.polygonModeFront = rs.polygonModeBack = DkPolygonMode_Line;
    bool bias = r[195] || r[175]; rs.depthBiasEnableMask = bias ? DkPolygonFlag_All : 0; dkCmdBufBindRasterizerState(c, &rs); if (bias) dkCmdBufSetDepthBias(c, fl(r[195]) * 16777216.0f, 0, fl(r[175]));
    DkColorState cs; dkColorStateDefaults(&cs); cs.blendEnableMask = r[27] ? 15 : 0;
    // Direct3D 9 compares alpha as a byte. The hardware compares floats, so the reference moves half a step to the right side.
    if (r[15]) { u32 f = r[25], q = r[24] & 255; float ref = (float)q; if (f == 6 && !q) f = 5; if (f == 3 && q == 255) f = 7; ref += f == 5 || f == 4 ? 0.5f : f == 7 || f == 2 ? -0.5f : 0.0f; cs.alphaCompareOp = f >= 1 && f <= 8 ? (DkCompareOp)f : DkCompareOp_Always; dkCmdBufSetAlphaRef(c, ref / 255.0f); }
    dkCmdBufBindColorState(c, &cs);
    if (r[27]) {
      auto fc = [](u32 v) { return v >= 1 && v <= 11 ? (DkBlendFactor)v : v == 14 ? DkBlendFactor_ConstColor : v == 15 ? DkBlendFactor_InvConstColor : DkBlendFactor_One; }; auto op = [](u32 v) { return v >= 1 && v <= 5 ? (DkBlendOp)v : DkBlendOp_Add; };
      DkBlendState b[4]; dkBlendStateDefaults(&b[0]); u32 sf = r[19], df = r[20]; if (sf == 12) { sf = 5; df = 6; } if (sf == 13) { sf = 6; df = 5; }
      dkBlendStateSetOps(&b[0], op(r[171]), op(r[206] ? r[209] : r[171])); dkBlendStateSetFactors(&b[0], fc(sf), fc(df), fc(r[206] ? r[207] : sf), fc(r[206] ? r[208] : df)); b[1] = b[2] = b[3] = b[0]; dkCmdBufBindBlendStates(c, 0, b, 4);
      u32 k = r[193]; dkCmdBufSetBlendConst(c, (float)(k >> 16 & 255) / 255, (float)(k >> 8 & 255) / 255, (float)(k & 255) / 255, (float)(k >> 24) / 255);
    }
    DkColorWriteState cw; dkColorWriteStateDefaults(&cw); static const u32 wr_[] = {168, 190, 191, 192}; for (u32 i = 0; i < 4; ++i) dkColorWriteStateSetMask(&cw, i, r[wr_[i]]); dkCmdBufBindColorWriteState(c, &cw);
    DkDepthStencilState z; dkDepthStencilStateDefaults(&z); auto cmp = [](u32 v) { return v >= 1 && v <= 8 ? (DkCompareOp)v : DkCompareOp_Always; }; auto so = [](u32 v) { return v >= 1 && v <= 8 ? (DkStencilOp)v : DkStencilOp_Keep; };
    z.depthTestEnable = r[7] != 0; z.depthWriteEnable = r[7] && r[14]; z.depthCompareOp = cmp(r[23]); z.stencilTestEnable = r[52] != 0;
    z.stencilFrontFailOp = so(r[53]); z.stencilFrontDepthFailOp = so(r[54]); z.stencilFrontPassOp = so(r[55]); z.stencilFrontCompareOp = cmp(r[56]); bool two = r[185];
    z.stencilBackFailOp = so(r[two ? 186 : 53]); z.stencilBackDepthFailOp = so(r[two ? 187 : 54]); z.stencilBackPassOp = so(r[two ? 188 : 55]); z.stencilBackCompareOp = cmp(r[two ? 189 : 56]); dkCmdBufBindDepthStencilState(c, &z);
    if (r[52]) dkCmdBufSetStencil(c, DkFace_FrontAndBack, (u8)r[59], (u8)r[57], (u8)r[58]);
    DkViewport v{(float)s.viewport[0] * fx, (float)s.viewport[1] * fy, (float)s.viewport[2] * fx, (float)s.viewport[3] * fy, fl(s.viewport[4]), fl(s.viewport[5])}; dkCmdBufSetViewports(c, 0, &v, 1);
    u32 b[4] = {s.viewport[0], s.viewport[1], s.viewport[0] + s.viewport[2], s.viewport[1] + s.viewport[3]}, q[4]; Scale::rect(s.rt[0], r[174] ? s.scissor : b, q); DkScissor sc{q[0], q[1], q[2] - q[0], q[3] - q[1]}; dkCmdBufSetScissors(c, 0, &sc, 1);
  }
  void clear(const D3dState& s, u32 flags, u32 col, float z, u32 st) override {
    if (ms_clear(s, flags)) target_valid = false;
    scale.clear(s, flags, [&](D3dRes* r) { drop(r); }); if (!targets(s)) return;
    u32 a[4] = {s.viewport[0], s.viewport[1], s.viewport[0] + s.viewport[2], s.viewport[1] + s.viewport[3]}, q[4]; Scale::rect(s.rt[0], a, q); last_rs = 0; DkScissor sc{q[0], q[1], q[2] - q[0], q[3] - q[1]}; dkCmdBufSetScissors(c, 0, &sc, 1);
    if (flags & 1) dkCmdBufClearColorFloat(c, 0, DkColorMask_RGBA, (float)(col >> 16 & 255) / 255, (float)(col >> 8 & 255) / 255, (float)(col & 255) / 255, (float)(col >> 24) / 255);
    if ((flags & 6) && has_depth(s)) dkCmdBufClearDepthStencil(c, flags & 2, z, flags & 4 ? 0xFF : 0, (u8)st);
  }
  void view(D3dRes* r, Tex* t, DkImageView* v) { dkImageViewDefaults(v, &t->image); if (r->parent) v->mipLevelOffset = (u8)(r->sub % r->parent->mips); }
  void copy(D3dRes* a, const u32* ar, D3dRes* b, const u32* br, bool linear) override {
    if (!a || !b) return;
    resolve(a); resolve(b); ms_owner(b)->ms = false; upload(a); Tex *s = tex(a), *d = tex(b); if (!s || !d || s->depth || d->depth) return;
    DkImageView sv, dv; view(a, s, &sv); view(b, d, &dv); auto rc = [](D3dRes* r, const u32* in) { u32 q[4]; Scale::rect(r, in, q); return DkImageRect{q[0], q[1], 0, q[2] - q[0], q[3] - q[1], 1}; }; DkImageRect x = rc(a, ar), y = rc(b, br);
    dkCmdBufBarrier(c, DkBarrier_Fragments, DkInvalidateFlags_Image); dkCmdBufBlitImage(c, &sv, &x, &dv, &y, linear ? DkBlitFlag_FilterLinear : DkBlitFlag_FilterNearest, 0); dkCmdBufBarrier(c, DkBarrier_Primitives, DkInvalidateFlags_Image);
  }
  void release(D3dRes* r) override {
    if (r == last_decl) last_decl = nullptr;
    if (r == bound_rt || r == bound_ds) { target_valid = false; bound_rt = bound_ds = nullptr; }
    if (Tex* t = (Tex*)r->gpu_ms) { f->dead_rt.push_back(t->slot); f->dead_id.push_back(t->id); delete t; r->gpu_ms = nullptr; }
    r->ms = r->ms_dirty = false;
    if (!r->gpu) return;
    switch (r->type) {
      case D3dRes::Texture: case D3dRes::CubeTexture: case D3dRes::Surface: { Tex* t = (Tex*)r->gpu; (t->target ? f->dead_rt : f->dead_img).push_back(t->slot); f->dead_id.push_back(t->id); delete t; break; }
      case D3dRes::VertexBuffer: case D3dRes::IndexBuffer: { Buf* b = (Buf*)r->gpu; if (b->slot.b >= 0) f->dead_buf.push_back(b->slot); delete b; break; }
      default: break;                      // shader code stays loaded
    }
    r->gpu = nullptr;
  }
  void set_back(D3dRes* b) override { back = b; scale.back = b; }
  void sync(D3dRes* r) override { if (r->type == D3dRes::VertexBuffer || r->type == D3dRes::IndexBuffer) { if (!(r->usage & 0x200)) buffer(r); } else upload(r); }
  void present() override {
    int slot = -1; DkFence ready; dkSwapchainAcquireImage(swap, &slot, &ready); dkCmdBufReportCounter(c, DkCounter_Timestamp, buf.gpu(stamps) + 128 + 32 * cur); dkCmdBufWaitFence(c, &ready); dkCmdBufReportCounter(c, DkCounter_Timestamp, buf.gpu(stamps) + 128 + 32 * cur + 16); f->shown = true; f->scene = scale.used; scale.used = false;
    if (Tex* t = back ? tex(back) : nullptr) { DkImageView sv, dv; dkImageViewDefaults(&sv, &t->image); dkImageViewDefaults(&dv, &screen[slot]); DkImageRect a{0, 0, 0, back->w, back->h, 1}, b{0, 0, 0, sw, sh, 1}; dkCmdBufBarrier(c, DkBarrier_Fragments, DkInvalidateFlags_Image); dkCmdBufBlitImage(c, &sv, &a, &dv, &b, DkBlitFlag_FilterLinear, 0); }
    mark(nullptr); last_used = f->used; submit(false); dkQueuePresentImage(queue, swap, slot); cur = (cur + 1) % kFrames; begin();
    if (++frame_no % 600 == 200 && mark_frame < 0) { mark_frame = (int)cur; marked.clear(); mark(back); }
    if (frame_no % 300 == 0) { host_log("deko: GPU busy %.2f ms per frame, waited %.2f ms for it, scene at %u%%, %u KB of frame data", (double)dkTimestampToNs(gpu_ticks) / 3e8, (double)waited * 1000.0 / (double)armGetSystemTickFreq() / 300, scale.pct, last_used >> 10); waited = gpu_ticks = 0; }
    if (frame_no % 600 == 0) for (auto& k : skipped) if (k.second) { host_log("deko: skip reason %x: %llu so far", k.first, (unsigned long long)k.second); }
  }
};
}  // namespace
Gpu* gpu_create() { return new Deko; }
