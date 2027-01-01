// PC test host only: draws with the real Direct3D 9, so that screenshots show what the translated game does.
//   DW6_SHOT=<ms>  save a picture to <write root>/shots/ at this interval      DW6_SHOW=1  show the window
//   DW6_TRACE=<frame>[,<x>,<y>,<w>,<h>]  list every draw of that frame in <write root>/trace.txt; with a rectangle also a picture of it after each draw
#define gpu_create gpu_create_null
#include "null_gpu.cpp"                     // draw statistics
#undef gpu_create
#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <map>
namespace {
template <class T> void drop(T*& p) { if (p) p->Release(); p = nullptr; }
// Loop counts of a pixel shader: (integer register, float register) of the constants that have both; the game sets them by name.
std::vector<std::pair<u32, u32>> loop_counts(const std::vector<u32>& code) {
  std::vector<std::pair<u32, u32>> out; const u8* b = (const u8*)code.data(); size_t n = code.size() * 4, at = 0; while (at + 32 < n && memcmp(b + at, "CTAB", 4)) at += 4;
  if (at + 32 >= n) return out;
  b += at + 4; const u32* h = (const u32*)b; struct C { u32 name; u16 set, reg, count, pad; u32 type, def; }; const C* c = (const C*)(b + h[4]);
  for (u32 i = 0; i < h[3]; ++i) for (u32 k = 0; k < h[3]; ++k) if (c[i].set == 1 && c[k].set == 2 && !strcmp((const char*)b + c[i].name, (const char*)b + c[k].name)) out.push_back({c[i].reg, c[k].reg});
  return out;
}

struct D9 : NullGpu {
  std::map<void*, std::vector<std::pair<u32, u32>>> loops;
  IDirect3D9* d3d = nullptr; IDirect3DDevice9* d = nullptr; HWND wnd = nullptr; D3dRes* back = nullptr; Scale scale; u32 w = 0, h = 0, shot_ms = 0, shot_n = 0; u64 next_shot = 0; std::map<std::string, u32> errors;
  u32 rs[256], samp[20][16], tss[8][34]; bool fresh = true;
  bool check(HRESULT r, const char* what) { if (FAILED(r) && !errors[what]++) host_log("gpu: %s failed: %08lx", what, r); return SUCCEEDED(r); }
  void init(u32 nw, u32 nh) override {
    if (d) return;
    w = nw; h = nh; if (const char* e = getenv("DW6_SHOT")) shot_ms = (u32)atoi(e);
    WNDCLASSA c{}; c.lpfnWndProc = DefWindowProcA; c.hInstance = GetModuleHandleA(nullptr); c.lpszClassName = "dw6host"; RegisterClassA(&c);
    wnd = CreateWindowA("dw6host", "DW6-NX PC test", WS_POPUP | (getenv("DW6_SHOW") ? WS_VISIBLE : 0), 0, 0, (int)w, (int)h, nullptr, nullptr, c.hInstance, nullptr);
    d3d = Direct3DCreate9(D3D_SDK_VERSION); D3DPRESENT_PARAMETERS p{}; p.BackBufferWidth = w; p.BackBufferHeight = h; p.BackBufferFormat = D3DFMT_X8R8G8B8; p.BackBufferCount = 1; p.SwapEffect = D3DSWAPEFFECT_DISCARD; p.hDeviceWindow = wnd; p.Windowed = TRUE; p.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    if (!d3d || !check(d3d->CreateDevice(0, D3DDEVTYPE_HAL, wnd, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE, &p, &d), "CreateDevice")) d = nullptr;
    if (d) d->BeginScene();
    host_log("gpu: Direct3D 9 test backend %s", d ? "ready" : "unavailable, drawing nothing");
  }
  void set_back(D3dRes* b) override { back = b; scale.back = b; if (const char* e = getenv("DW6_SCALE")) scale.pct = (u32)atoi(e), g_scene_pct = scale.pct ? scale.pct : 100; }   // DW6_SCALE=<percent>: size of the scene, 0 = another one every second
  void follow(D3dRes* r, const D3dRes* z) {
    IUnknown* old = (IUnknown*)r->gpu; r->gpu = nullptr; release(r); r->gw = z->gw; r->gh = z->gh; if (!old || r->type != D3dRes::Texture) return;
    IDirect3DSurface9 *a = nullptr, *b = nullptr; ((IDirect3DTexture9*)old)->GetSurfaceLevel(0, &a); if (IDirect3DBaseTexture9* t = texture(r)) ((IDirect3DTexture9*)t)->GetSurfaceLevel(0, &b); if (a && b) check(d->StretchRect(a, nullptr, b, nullptr, D3DTEXF_LINEAR), "StretchRect, follow"); drop(a); drop(b); old->Release();
  }
  static u32 iw(D3dRes* r) { return r->gw ? r->gw : r->w; }
  static u32 ih(D3dRes* r) { return r->gh ? r->gh : r->h; }
  static bool depth_format(u32 f) { return f == 75 || f == 77 || f == 79 || f == 80 || f == 82 || f == 83; }
  IDirect3DSurface9* target(D3dRes* r) {     // what is drawn into: the multisampled image while the scene is being built
    D3dRes* o = ms_owner(r); if (!o || !o->ms) return surface(r);
    IDirect3DSurface9*& s = (IDirect3DSurface9*&)o->gpu_ms; auto ty = (D3DMULTISAMPLE_TYPE)o->samples;
    if (!s && depth_format(o->format)) check(d->CreateDepthStencilSurface(iw(o), ih(o), (D3DFORMAT)o->format, ty, 0, FALSE, &s, nullptr), "CreateDepthStencilSurface, multisampled");
    else if (!s) check(d->CreateRenderTarget(iw(o), ih(o), (D3DFORMAT)o->format, ty, 0, FALSE, &s, nullptr), "CreateRenderTarget, multisampled");
    if (s) s->AddRef();
    o->ms_dirty = true; return s;
  }
  void resolve(D3dRes* r) {
    r = ms_owner(r); if (!r || !r->ms_dirty || depth_format(r->format)) return;
    r->ms_dirty = false; IDirect3DSurface9* t = nullptr; if (IDirect3DBaseTexture9* b = r->type == D3dRes::Texture ? texture(r) : nullptr) ((IDirect3DTexture9*)b)->GetSurfaceLevel(0, &t);
    if (t && r->gpu_ms) check(d->StretchRect((IDirect3DSurface9*)r->gpu_ms, nullptr, t, nullptr, D3DTEXF_NONE), "StretchRect, resolve"); drop(t);
  }
  IDirect3DBaseTexture9* texture(D3dRes* r) {
    if (!r->gpu) {
      u32 use = r->usage & 3; D3DPOOL pool = use ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED; IDirect3DTexture9* t = nullptr; IDirect3DCubeTexture9* q = nullptr;
      if (r->type == D3dRes::CubeTexture) { if (!check(d->CreateCubeTexture(r->w, r->mips, use, (D3DFORMAT)r->format, pool, &q, nullptr), "CreateCubeTexture")) return nullptr; r->gpu = q; }
      else { if (!check(d->CreateTexture(iw(r), ih(r), r->mips, use, (D3DFORMAT)r->format, pool, &t, nullptr), "CreateTexture")) return nullptr; r->gpu = t; }
    }
    if (r->dirty && !(r->usage & 3)) {
      r->dirty = false;
      for (u32 i = 0; i < r->levels.size(); ++i) {
        D3dLevel& l = r->levels[i]; if (!l.dirty || !l.mem) continue; l.dirty = false; D3DLOCKED_RECT k; bool cube = r->type == D3dRes::CubeTexture;
        HRESULT e = cube ? ((IDirect3DCubeTexture9*)r->gpu)->LockRect((D3DCUBEMAP_FACES)(i / r->mips), i % r->mips, &k, nullptr, 0) : ((IDirect3DTexture9*)r->gpu)->LockRect(i, &k, nullptr, 0); if (!check(e, "LockRect")) continue;
        for (u32 y = 0; y < l.bytes / l.pitch; ++y) memcpy((u8*)k.pBits + y * k.Pitch, g_mem + l.mem + y * l.pitch, std::min<u32>(l.pitch, (u32)k.Pitch));
        cube ? ((IDirect3DCubeTexture9*)r->gpu)->UnlockRect((D3DCUBEMAP_FACES)(i / r->mips), i % r->mips) : ((IDirect3DTexture9*)r->gpu)->UnlockRect(i);
      }
    }
    return (IDirect3DBaseTexture9*)r->gpu;
  }
  IDirect3DSurface9* surface(D3dRes* r) {   // returns a new reference
    IDirect3DSurface9* s = nullptr; if (!r) return nullptr;
    if (D3dRes* t = r->parent) {
      IDirect3DBaseTexture9* b = texture(t); if (!b) return nullptr;
      if (t->type == D3dRes::CubeTexture) ((IDirect3DCubeTexture9*)b)->GetCubeMapSurface((D3DCUBEMAP_FACES)(r->sub / t->mips), r->sub % t->mips, &s); else ((IDirect3DTexture9*)b)->GetSurfaceLevel(r->sub, &s); return s;
    }
    if (r->type != D3dRes::Surface) return nullptr;
    if (!r->gpu) {
      if (depth_format(r->format)) check(d->CreateDepthStencilSurface(iw(r), ih(r), (D3DFORMAT)r->format, D3DMULTISAMPLE_NONE, 0, FALSE, &s, nullptr), "CreateDepthStencilSurface");
      else check(d->CreateRenderTarget(iw(r), ih(r), (D3DFORMAT)r->format, D3DMULTISAMPLE_NONE, 0, TRUE, &s, nullptr), "CreateRenderTarget");
      r->gpu = s;
    }
    if (D3DLOCKED_RECT k; r->dirty && !r->usage && r->levels[0].dirty && r->levels[0].mem && r->gpu && SUCCEEDED(((IDirect3DSurface9*)r->gpu)->LockRect(&k, nullptr, 0))) {
      auto& l = r->levels[0]; r->dirty = l.dirty = false; for (u32 y = 0; y < l.h; ++y) memcpy((u8*)k.pBits + y * k.Pitch, g_mem + l.mem + y * l.pitch, l.pitch);
      ((IDirect3DSurface9*)r->gpu)->UnlockRect();
    }
    s = (IDirect3DSurface9*)r->gpu; if (s) s->AddRef(); return s;
  }
  void targets(const D3dState& s) {
    ms_back(s);
    if (!scale.fits(s)) follow(ms_owner(s.rt[0]), s.ds);
    for (u32 i = 0; i < 4; ++i) { IDirect3DSurface9* t = target(s.rt[i]); if (t || i) check(d->SetRenderTarget(i, t), "SetRenderTarget"); drop(t); }
    IDirect3DSurface9* z = s.rt[0] && !Scale::depth_fits(s) ? nullptr : target(s.ds); check(d->SetDepthStencilSurface(z), "SetDepthStencilSurface"); drop(z); u32 v[6], b[4] = {s.viewport[0], s.viewport[1], s.viewport[0] + s.viewport[2], s.viewport[1] + s.viewport[3]}, q[4], sc[4]; memcpy(v, s.viewport, sizeof v); memcpy(sc, s.scissor, sizeof sc);
    if (s.rt[0]) { Scale::rect(s.rt[0], b, q); v[0] = q[0]; v[1] = q[1]; v[2] = q[2] - q[0]; v[3] = q[3] - q[1]; Scale::rect(s.rt[0], s.scissor, sc); } check(d->SetViewport((const D3DVIEWPORT9*)v), "SetViewport"); d->SetScissorRect((const RECT*)sc);
  }
  template <class T> T* buffer(D3dRes* r) {
    T* b = (T*)r->gpu;
    if (!b) {
      HRESULT e; if constexpr (std::is_same_v<T, IDirect3DVertexBuffer9>) e = d->CreateVertexBuffer(r->size, 0, 0, D3DPOOL_MANAGED, &b, nullptr); else e = d->CreateIndexBuffer(r->size, 0, (D3DFORMAT)r->format, D3DPOOL_MANAGED, &b, nullptr);
      if (!check(e, "CreateBuffer")) return nullptr;
      r->gpu = b;                            // a new buffer is dirty from end to end
    }
    if (r->dirty) { u32 n = std::min(r->dirty_hi, r->size) - r->dirty_lo; void* p; if (n && SUCCEEDED(b->Lock(r->dirty_lo, n, &p, 0))) { memcpy(p, g_mem + (u32)(r->mem + r->dirty_lo), n); b->Unlock(); } r->dirty = false; }
    return b;
  }
  void sync(D3dRes* r) override {
    if (!d) return;
    if (r->type == D3dRes::VertexBuffer) buffer<IDirect3DVertexBuffer9>(r); else if (r->type == D3dRes::IndexBuffer) buffer<IDirect3DIndexBuffer9>(r); else if (r->type == D3dRes::Surface) { IDirect3DSurface9* s = surface(r); drop(s); } else texture(r);
  }
  // DW6_CHECK=1: do the indices stay in the vertex range the game announces? The Switch backend uploads only that range of dynamic buffers.
  void ranges(const D3dState& s, const D3dDraw& x) {
    u32 f = x.up_vertices ? x.up_index_format : s.ib ? s.ib->format : 101, z = f == 102 ? 4 : 2, p = x.up_vertices ? x.up_indices : s.ib ? s.ib->mem + x.start * z : 0, lo = ~0u, hi = 0; if (!p) return;
    for (u32 i = 0; i < x.vertices; ++i) { u32 v = z == 4 ? rd<u32>(p + 4 * i) : rd<u16>(p + 2 * i); lo = std::min(lo, v); hi = std::max(hi, v); }
    if (lo >= x.min_index && hi < x.min_index + x.num_vertices && x.base + (i32)x.min_index >= 0) return;
    static u32 n = 0; if (n++ < 40) host_log("check: indices %u..%u, announced %u+%u, base %d, dynamic %d", lo, hi, x.min_index, x.num_vertices, x.base, s.stream[0].vb && s.stream[0].vb->usage & 0x200);
  }
  // DW6_CHECK=1: bones a skinned vertex names. A bone with weight 0 may hold rubbish: Direct3D 9 hardware takes 0 * anything as 0, other GPUs do not.
  void bones(const D3dState& s, const D3dDraw& x) {
    if (!s.vs || !s.decl || x.up_vertices || !s.stream[0].vb) return;
    u32 w = 0, wt = 0, ix = 0, it = 99; for (size_t k = 0; k + 1 < s.decl->code.size(); k += 2) { u32 a = s.decl->code[k], b = s.decl->code[k + 1]; if ((a & 0xFFFF) == 0xFF) break; if ((b >> 16 & 0xFF) == 1) w = a >> 16, wt = b & 0xFF; if ((b >> 16 & 0xFF) == 2) ix = a >> 16, it = b & 0xFF; }
    static std::map<std::string, u32> seen; if (it == 99) return;
    { char t[96]; snprintf(t, sizeof t, "skinned vs %016llx weight type %u index type %u bools %u", (unsigned long long)shader_hash(s.vs->code), wt, it, s.vsb & 3); if (!seen[t]++) host_log("check: %s stride %u", t, s.stream[0].stride); }
    if (it != 5 && it != 8 && it != 4) return;
    u32 n = (s.vsb & 3) == 3 ? 4 : (s.vsb & 3) == 1 ? 3 : (s.vsb & 3) == 2 ? 2 : 1, bad = 0; char what[200] = "";
    for (u32 v = 0; v < x.num_vertices; ++v) {
      u32 p = s.stream[0].vb->mem + s.stream[0].offset + (u32)(x.base + (i32)(x.min_index + v)) * s.stream[0].stride; float wv[4] = {1, 0, 0, 0}, left = 1;
      for (u32 k = 0; k + 1 < n; ++k) { wv[k] = wt < 4 ? rd<float>(p + w + 4 * k) : (float)rd<u8>(p + w + k) / 255; left -= wv[k]; }
      wv[n - 1] = left;
      for (u32 k = 0; k < n; ++k) { u32 r = 4 + rd<u8>(p + ix + k); for (u32 q = r; q < r + 3 && q < 256; ++q) for (float f : s.vsf[q]) if (!(fabsf(f) < 1e7f)) { if (!bad++) snprintf(what, sizeof what, "vertex %u bone %u of %u index %u weight %g value %g c100 %g", v, k, n, r - 4, wv[k], f, s.vsf[100][0]); } }
    }
    static u32 logged = 0; if (bad && logged++ < 60) host_log("check: frame %llu, %u bad bone values, first: %s, verts %u stride %u", (unsigned long long)frames, bad, what, x.num_vertices, s.stream[0].stride);
  }
  std::map<void*, IDirect3DVertexDeclaration9*> plain; FILE* trace = nullptr; u32 trace_n = 0, tr[5] = {}; u64 trace_px = 0; std::vector<u32> seen_px;
  void traced(const D3dState& s, const D3dDraw& x) {
    fprintf(trace, "%4u prim %u verts %u of %u+%u base %d idx %s vs %016llx ps %016llx bool %x rt %ux%u f%x blend %u,%u,%u z %u,%u atest %u cull %u", trace_n, x.prim, x.vertices, x.min_index, x.num_vertices, x.base, !x.indexed ? "-" : x.up_vertices ? "up" : s.ib && s.ib->usage & 0x200 ? "dyn" : "static",
            (unsigned long long)(s.vs ? shader_hash(s.vs->code) : 0), (unsigned long long)(s.ps ? shader_hash(s.ps->code) : 0), s.vsb, s.rt[0] ? s.rt[0]->w : 0, s.rt[0] ? s.rt[0]->h : 0, s.rt[0] ? s.rt[0]->format : 0, s.rs[27], s.rs[19], s.rs[20], s.rs[7], s.rs[14], s.rs[15], s.rs[22]);
    if (s.rt[0]) fprintf(trace, " to %x%s x%u depth %x x%u", s.rt[0]->guest, s.rt[0] == back ? "=screen" : "", ms_owner(s.rt[0])->ms ? s.rt[0]->samples + ms_owner(s.rt[0])->samples : 0, s.ds ? s.ds->guest : 0, s.ds && s.ds->ms ? s.ds->samples : 0);
    for (u32 i = 0; i < 16; ++i) if (auto& q = s.stream[i]; q.vb) fprintf(trace, " s%u:%s/%x/%u st%u off%u rev%u%s", i, q.vb->usage & 0x200 ? "dyn" : "static", q.vb->guest, q.vb->size, q.stride, q.offset, q.vb->rev, q.vb->dirty ? " dirty" : "");
    for (u32 i = 0; i < 16; ++i) if (s.tex[i]) fprintf(trace, " t%u:%ux%u f%x m%u%s%s", i, s.tex[i]->w, s.tex[i]->h, s.tex[i]->format, s.tex[i]->mips, s.tex[i]->usage & 3 ? " target" : "", s.tex[i] == ms_owner(s.rt[0]) ? " READS ITS OWN TARGET" : "");
    IDirect3DSurface9 *a = nullptr, *m = nullptr; D3DLOCKED_RECT k; ++trace_n;
    for (u32 i = 0; i < 16; ++i) if (D3dRes* q = s.tex[i]; q && q->usage & 1 && q->w == q->h) fprintf(trace, " map t%u wrap %u,%u border %x filter %u", i, s.samp[i][1], s.samp[i][2], s.samp[i][4], s.samp[i][5]), picture(q);
    if (tr[2] && s.rt[0] && s.rt[0]->w == w && s.rt[0]->h == h && (a = surface(s.rt[0])) && SUCCEEDED(d->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &m, nullptr)) && SUCCEEDED(d->GetRenderTargetData(a, m)) && SUCCEEDED(m->LockRect(&k, nullptr, D3DLOCK_READONLY))) {
      std::vector<u32> px; for (u32 y = 0; y < tr[3]; ++y) for (u32 i = 0; i < tr[2]; ++i) px.push_back(((u32*)((u8*)k.pBits + (tr[1] + y) * k.Pitch))[tr[0] + i] & 0xFFFFFF);
      m->UnlockRect();
      if (px != seen_px) { u32 diff = 0; if (seen_px.size() == px.size()) for (size_t i = 0; i < px.size(); ++i) diff += px[i] != seen_px[i]; seen_px = px; fprintf(trace, " CHANGED %u px", diff); char n[64]; snprintf(n, sizeof n, "shots/t%04u.bmp", trace_n - 1);
        BITMAPFILEHEADER f{0x4D42, 54 + tr[2] * tr[3] * 4, 0, 0, 54}; BITMAPINFOHEADER b{40, (LONG)tr[2], -(LONG)tr[3], 1, 32, BI_RGB, 0, 0, 0, 0, 0}; if (FILE* o = fopen((plat_write_root() + n).c_str(), "wb")) { fwrite(&f, 14, 1, o); fwrite(&b, 40, 1, o); fwrite(px.data(), 4, px.size(), o); fclose(o); } }
    }
    drop(m); drop(a); fprintf(trace, "\n");
    if (s.rt[0] && s.rt[0]->w < 400 && x.vertices < 7) {   // the small pictures of the light passes: all that decides how they come out
      fprintf(trace, "        view %u,%u %ux%u scissor %u:%u,%u,%u,%u write %x samp", s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3], s.rs[174], s.scissor[0], s.scissor[1], s.scissor[2], s.scissor[3], s.rs[168]); for (u32 i = 1; i < 8; ++i) fprintf(trace, " %x", s.samp[0][i]); fprintf(trace, "\n");
      for (u32 r = 0; r < 32; ++r) if (s.psf[r][0] || s.psf[r][1] || s.psf[r][3]) fprintf(trace, "        ps c%u %g %g %g %g\n", r, s.psf[r][0], s.psf[r][1], s.psf[r][2], s.psf[r][3]);
      for (u32 r = 0; r < 8; ++r) fprintf(trace, "        vs c%u %g %g %g %g\n", r, s.vsf[r][0], s.vsf[r][1], s.vsf[r][2], s.vsf[r][3]);
      if (D3dRes* v = s.stream[0].vb) for (u32 i = 0; i < 4; ++i) { const float* f = (const float*)(g_mem + v->mem + s.stream[0].offset + ((x.indexed ? x.base + (i32)x.min_index : (i32)x.start) + (i32)i) * s.stream[0].stride); fprintf(trace, "        v"); for (u32 k = 0; k < s.stream[0].stride / 4; ++k) fprintf(trace, " %g", f[k]); fprintf(trace, "\n"); }
    }
    if (!s.vs && s.stream[0].stride == 28 && s.stream[0].vb && x.num_vertices == 4) { fprintf(trace, "        view %u,%u %ux%u quad", s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]); D3dRes* v = s.stream[0].vb; for (u32 i = 0; i < 4; ++i) { const float* f = (const float*)(g_mem + v->mem + s.stream[0].offset + (x.base + x.min_index + i) * 28); fprintf(trace, " (%g %g %g | %g %g)", f[0], f[1], f[2], f[5], f[6]); } fprintf(trace, "\n"); }
    if (s.vs && s.stream[0].stride == 44 && x.vertices > 500) for (u32 r = 4; r < 40; ++r) fprintf(trace, "        c%u %g %g %g %g\n", r, s.vsf[r][0], s.vsf[r][1], s.vsf[r][2], s.vsf[r][3]);
  }
  u32 draws_now = 0;
  void picture(D3dRes* q) {   // a shadow map that is read for the first time: as it is, in shots/map<size>.bmp
    static u64 done = 0; if (done == frames) return; done = frames; IDirect3DSurface9 *a = nullptr, *m = nullptr; if (IDirect3DBaseTexture9* b = texture(q)) ((IDirect3DTexture9*)b)->GetSurfaceLevel(0, &a); D3DLOCKED_RECT k; D3DSURFACE_DESC e; if (!a || FAILED(a->GetDesc(&e))) { drop(a); return; }
    if (SUCCEEDED(d->CreateOffscreenPlainSurface(e.Width, e.Height, e.Format, D3DPOOL_SYSTEMMEM, &m, nullptr)) && SUCCEEDED(d->GetRenderTargetData(a, m)) && SUCCEEDED(m->LockRect(&k, nullptr, D3DLOCK_READONLY))) {
      BITMAPFILEHEADER f{0x4D42, 54 + e.Width * e.Height * 4, 0, 0, 54}; BITMAPINFOHEADER b{40, (LONG)e.Width, -(LONG)e.Height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
      if (FILE* o = fopen((plat_write_root() + "shots/map" + std::to_string(e.Width) + ".bmp").c_str(), "wb")) { fwrite(&f, 14, 1, o); fwrite(&b, 40, 1, o); for (u32 y = 0; y < e.Height; ++y) fwrite((u8*)k.pBits + y * k.Pitch, 4, e.Width, o); fclose(o); }
      m->UnlockRect();
    }
    drop(m); drop(a);
  }
  void trace_frame() {
    static const char* e = getenv("DW6_TRACE"); if (trace) { fclose(trace); trace = nullptr; host_log("gpu: trace.txt written, %u draws, %.1f screens of pixels", trace_n, (double)trace_px / (w * h)); }
    static u32 busy = 0; static bool full = false; busy += full = draws_now > 250; draws_now = 0;
    if (!e || (*e == 'b' ? !full || busy != strtoul(e + 1, nullptr, 10) : frames + 1 != strtoull(e, nullptr, 10))) return;   // b<n>: the n-th picture of a battle
    sscanf(e + (*e == 'b'), "%*u,%u,%u,%u,%u", &tr[0], &tr[1], &tr[2], &tr[3]); trace_n = 0; trace = fopen((plat_write_root() + "trace.txt").c_str(), "w");
  }
  u32 reach(const D3dState& s, const D3dDraw& x, bool both = false) {   // the points it would have if nothing were in front of it
    static D3dState a; a = s; a.rs[23] = 8; a.rs[14] = a.rs[168] = a.rs[15] = a.rs[52] = 0; if (both) a.rs[22] = 1;
    IDirect3DQuery9* q = nullptr; DWORD px = 0; if (!d || FAILED(d->CreateQuery(D3DQUERYTYPE_OCCLUSION, &q))) return 0;
    q->Issue(D3DISSUE_BEGIN); draw_one(a, x); q->Issue(D3DISSUE_END); while (q->GetData(&px, 4, D3DGETDATA_FLUSH) == S_FALSE) {} q->Release(); return px;
  }
  void draw(const D3dState& s, const D3dDraw& x) override {
    if (x.n_gone && x.gone) {               // DW6_CULLCHECK: nothing of what cull.h leaves out may have a point
      static const bool check = getenv("DW6_CULLCHECK"); if (check) { D3dDraw g = x; g.parts = x.gone; g.n_parts = x.n_gone; g.n_gone = 0; static u64 n = 0, bad = 0; static u32 told = 0; const u32 px = reach(s, g, true); ++n; if (px && ++bad && told++ < 40) host_log("cull: %u points lost, vs %016llx prim %u verts %u start %u bool %x", px, (unsigned long long)shader_hash(s.vs->code), x.prim, x.vertices, x.start, s.vsb); if (n % 20000 == 0) host_log("cull: %llu draws checked, %llu wrong", (unsigned long long)n, (unsigned long long)bad); }
      if (!x.n_parts) return;
    }
    const u32 open = trace && s.vs ? reach(s, x) : 0; IDirect3DQuery9* q = nullptr; if (trace && d && SUCCEEDED(d->CreateQuery(D3DQUERYTYPE_OCCLUSION, &q))) q->Issue(D3DISSUE_BEGIN);
    ++draws_now; draw_one(s, x); if (!trace) return;
    DWORD px = 0; if (q) { q->Issue(D3DISSUE_END); while (q->GetData(&px, 4, D3DGETDATA_FLUSH) == S_FALSE) {} q->Release(); }
    fprintf(trace, "%8lu px ", px); if (s.vs) fprintf(trace, "%8u open ", open); trace_px += px; traced(s, x);
  }
  void draw_one(const D3dState& s, const D3dDraw& x) {
    NullGpu::draw(s, x); if (!d) return;
    static const bool check_ranges = getenv("DW6_CHECK"); if (check_ranges && x.indexed) ranges(s, x), bones(s, x);
    if (s.vs && !s.vs->gpu) check(d->CreateVertexShader((const DWORD*)s.vs->code.data(), (IDirect3DVertexShader9**)&s.vs->gpu), "CreateVertexShader");
    if (s.ps && !s.ps->gpu) { check(d->CreatePixelShader((const DWORD*)s.ps->code.data(), (IDirect3DPixelShader9**)&s.ps->gpu), "CreatePixelShader"); loops[s.ps->gpu] = loop_counts(s.ps->code); }
    if (s.decl && !s.decl->gpu) check(d->CreateVertexDeclaration((const D3DVERTEXELEMENT9*)s.decl->code.data(), (IDirect3DVertexDeclaration9**)&s.decl->gpu), "CreateVertexDeclaration");
    ms_whole(s); targets(s); d->SetVertexShader(s.vs ? (IDirect3DVertexShader9*)s.vs->gpu : nullptr); d->SetPixelShader(s.ps ? (IDirect3DPixelShader9*)s.ps->gpu : nullptr);
    if (in_viewport(s)) { D3DMATRIX m{}; m._11 = 2.0f / (float)s.viewport[2]; m._22 = -2.0f / (float)s.viewport[3]; m._33 = m._42 = m._44 = 1; m._41 = -1; d->SetTransform(D3DTS_WORLD, &m); }
    if (!s.vs && s.decl && !in_viewport(s) && s.rt[0] && Scale::x(s.rt[0]) < 1) {   // pretransformed positions do not follow a smaller target: the same picture as ordinary positions with a matrix
      const float vw = (float)s.viewport[2], vh = (float)s.viewport[3]; D3DMATRIX m{}; m._11 = 2 / vw; m._22 = -2 / vh; m._33 = m._44 = 1; m._41 = -1 - 2 * (float)s.viewport[0] / vw; m._42 = 1 + 2 * (float)s.viewport[1] / vh; d->SetTransform(D3DTS_WORLD, &m);
      auto& p = plain[s.decl->gpu]; if (!p) { auto e = s.decl->code; e[1] &= 0xFF00FFFF; check(d->CreateVertexDeclaration((const D3DVERTEXELEMENT9*)e.data(), &p), "CreateVertexDeclaration"); } d->SetVertexDeclaration(p);
    } else if (s.decl) d->SetVertexDeclaration((IDirect3DVertexDeclaration9*)s.decl->gpu); else if (s.fvf) d->SetFVF(s.fvf);
    for (u32 i = 7; i < 210; ++i) if (fresh || rs[i] != s.rs[i]) d->SetRenderState((D3DRENDERSTATETYPE)i, rs[i] = s.rs[i]);
    if (!s.vs && s.decl && !in_viewport(s) && s.rt[0] && Scale::x(s.rt[0]) < 1) d->SetRenderState(D3DRS_LIGHTING, rs[137] = 0);   // see `plain` above
    for (u32 i = 0; i < 16; ++i) { if (s.tex[i] && s.tex[i]->ms_dirty && s.tex[i] != ms_owner(s.rt[0])) resolve(s.tex[i]); d->SetTexture(i, s.tex[i] ? texture(s.tex[i]) : nullptr); for (u32 k = 1; k < 14; ++k) { u32 v = s.tex[i] && s.tex[i]->gw && (k == 5 || k == 6) ? 2 : s.samp[i][k]; if (fresh || samp[i][k] != v) d->SetSamplerState(i, (D3DSAMPLERSTATETYPE)k, samp[i][k] = v); } }
    if (!s.ps) for (u32 i = 0; i < 8; ++i) for (u32 k = 1; k < 33; ++k) if (tss[i][k] != s.tss[i][k]) d->SetTextureStageState(i, (D3DTEXTURESTAGESTATETYPE)k, tss[i][k] = s.tss[i][k]);
    if (s.ps && s.ps->sized) post_sizes(s, -1 / ((float)s.viewport[2] * Scale::x(s.rt[0])), 1 / ((float)s.viewport[3] * Scale::y(s.rt[0])));
    fresh = false; d->SetVertexShaderConstantF(0, s.vsf[0], 256); d->SetPixelShaderConstantF(0, s.psf[0], 224); BOOL vb[16], pb[16]; for (u32 i = 0; i < 16; ++i) { vb[i] = s.vsb >> i & 1; pb[i] = s.psb >> i & 1; } d->SetVertexShaderConstantB(0, vb, 16); d->SetPixelShaderConstantB(0, pb, 16);
    if (s.ps) for (auto [i, f] : loops[s.ps->gpu]) { int v[4]; for (u32 k = 0; k < 4; ++k) v[k] = (int)s.psf[f][k]; d->SetPixelShaderConstantI(i, v, 1); }
    if (x.up_vertices) {
      check(x.indexed ? d->DrawIndexedPrimitiveUP((D3DPRIMITIVETYPE)x.prim, x.min_index, x.num_vertices, x.count, g_mem + x.up_indices, (D3DFORMAT)x.up_index_format, g_mem + x.up_vertices, x.up_stride) : d->DrawPrimitiveUP((D3DPRIMITIVETYPE)x.prim, x.count, g_mem + x.up_vertices, x.up_stride), "DrawPrimitiveUP"); return;
    }
    for (u32 i = 0; i < 16; ++i) { auto& q = s.stream[i]; d->SetStreamSource(i, q.vb ? buffer<IDirect3DVertexBuffer9>(q.vb) : nullptr, q.offset, q.stride); d->SetStreamSourceFreq(i, q.freq ? q.freq : 1); }
    if (x.indexed) { if (!s.ib) return; d->SetIndices(buffer<IDirect3DIndexBuffer9>(s.ib)); 
      if (!x.n_parts) check(d->DrawIndexedPrimitive((D3DPRIMITIVETYPE)x.prim, x.base, x.min_index, x.num_vertices, x.start, x.count), "DrawIndexedPrimitive");
      for (u32 i = 0; i < x.n_parts; ++i) check(d->DrawIndexedPrimitive((D3DPRIMITIVETYPE)x.prim, x.base, x.min_index, x.num_vertices, x.start + x.parts[i].start, x.prim == 5 ? x.parts[i].count - 2 : x.parts[i].count / 3), "DrawIndexedPrimitive"); }
    else check(d->DrawPrimitive((D3DPRIMITIVETYPE)x.prim, x.start, x.count), "DrawPrimitive");
  }
  void clear(const D3dState& s, u32 flags, u32 color, float z, u32 st) override {
    if (!d) return;
    if (trace) fprintf(trace, "     clear %u to %x%s depth %x viewport %ux%u\n", flags, s.rt[0] ? s.rt[0]->guest : 0, s.rt[0] == back ? "=screen" : "", s.ds ? s.ds->guest : 0, s.viewport[2], s.viewport[3]);
    ms_clear(s, flags); scale.clear(s, flags, [&](D3dRes* r) { bool ms = r->ms; release(r); r->ms = ms; }); targets(s); if (!s.ds || (s.rt[0] && !Scale::depth_fits(s))) flags &= 1; if (s.ds && s.ds->format != 75 && s.ds->format != 79 && s.ds->format != 83) flags &= 3; if (flags) check(d->Clear(0, nullptr, flags, color, z, st), "Clear"); }
  void copy(D3dRes* a, const u32* ar, D3dRes* b, const u32* br, bool linear) override {
    NullGpu::copy(a, ar, b, br, linear); if (!d) return;
    if (trace) fprintf(trace, "     copy %ux%u -> %ux%u%s\n", a ? a->w : 0, a ? a->h : 0, b ? b->w : 0, b ? b->h : 0, b == back ? " (screen)" : "");
    resolve(a); resolve(b); if (b) ms_owner(b)->ms = false;
    IDirect3DSurface9 *x = surface(a), *y = surface(b); u32 ra[4], rb[4]; Scale::rect(a, ar, ra); Scale::rect(b, br, rb); if (x && y) check(d->StretchRect(x, ar ? (const RECT*)ra : nullptr, y, br ? (const RECT*)rb : nullptr, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT), "StretchRect"); drop(x); drop(y);
  }
  void release(D3dRes* r) override { if (r->gpu_ms) ((IUnknown*)r->gpu_ms)->Release(); r->gpu_ms = nullptr; r->ms = r->ms_dirty = false; if (r->gpu) ((IUnknown*)r->gpu)->Release(); r->gpu = nullptr; }
  void shoot(IDirect3DSurface9* s) {
    IDirect3DSurface9* m = nullptr; D3DSURFACE_DESC q; s->GetDesc(&q); D3DLOCKED_RECT k;
    if (check(d->CreateOffscreenPlainSurface(q.Width, q.Height, q.Format, D3DPOOL_SYSTEMMEM, &m, nullptr), "screenshot") && check(d->GetRenderTargetData(s, m), "GetRenderTargetData") && SUCCEEDED(m->LockRect(&k, nullptr, D3DLOCK_READONLY))) {
      char n[64]; snprintf(n, sizeof n, "shots/%04u.bmp", shot_n++); BITMAPFILEHEADER f{0x4D42, 54 + q.Width * q.Height * 4, 0, 0, 54}; BITMAPINFOHEADER b{40, (LONG)q.Width, -(LONG)q.Height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
      if (FILE* o = fopen((plat_write_root() + n).c_str(), "wb")) { fwrite(&f, 14, 1, o); fwrite(&b, 40, 1, o); for (u32 y = 0; y < q.Height; ++y) fwrite((u8*)k.pBits + y * k.Pitch, 4, q.Width, o); fclose(o); host_log("gpu: %s at frame %llu", n, (unsigned long long)frames); }
      m->UnlockRect();
    }
    drop(m);
  }
  void present() override {
    NullGpu::present(); if (!d) return;
    static const bool vary = getenv("DW6_SCALE") && !atoi(getenv("DW6_SCALE")); if (vary && frames % 60 == 0) scale.pct = 60 + 10 * (u32)(frames / 60 % 5), g_scene_pct = scale.pct;
    MSG m; while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    IDirect3DSurface9 *a = surface(back), *b = nullptr; d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &b); if (a && b) check(d->StretchRect(a, nullptr, b, nullptr, D3DTEXF_LINEAR), "StretchRect to screen");
    u64 now = plat_ticks() * 1000 / plat_tick_rate(); if (a && shot_ms && now >= next_shot) { next_shot = now + shot_ms; shoot(a); }
    drop(a); drop(b); d->EndScene(); d->Present(nullptr, nullptr, nullptr, nullptr); d->BeginScene(); trace_frame();
  }
};
}  // namespace
Gpu* gpu_create() { return new D9; }
