// GPU backend that draws nothing, for running the game logic on a PC. It counts what a real backend must handle.
#include <map>
#include <string>
#include "gpu.h"
namespace { struct NullGpu : Gpu {
  std::map<std::string, u64> n; u64 frames = 0;
  void init(u32, u32) override {}
  void draw(const D3dState& s, const D3dDraw& d) override {
    char b[96]; snprintf(b, sizeof b, "%s%s %s %s prim %u", s.vs ? "vs" : "FIXED-VS", s.ps ? "+ps" : "+FIXED-PS", s.decl ? "decl" : s.fvf ? "FVF" : "NO-LAYOUT", d.up_vertices ? "user memory" : "buffers", d.prim); ++n[b];
    auto feature = [&](bool on, const char* what) { if (on) ++n[std::string("  feature: ") + what]; };
    feature(s.rs[28] && s.ps, "fixed fog behind a pixel shader"); feature(s.rs[194], "sRGB write"); feature(s.rs[152], "clip planes"); feature(s.rt[1], "several render targets"); feature(!s.ds, "no depth buffer"); feature(s.rs[8] == 2, "wireframe"); feature(s.rs[52], "stencil"); feature(s.rs[185], "two-sided stencil");
    feature(s.rs[195] || s.rs[175], "depth bias"); feature(s.rs[174], "scissor"); feature(s.rs[206], "separate alpha blend"); feature(s.vsb || s.psb, "boolean constants"); feature(s.tex[16] || s.tex[17] || s.tex[18] || s.tex[19], "vertex textures"); feature(s.rs[15], "alpha test"); feature(s.rs[27], "blending");
    bool srgb = false, inst = false, dyn = false; for (u32 i = 0; i < 16; ++i) { srgb |= s.tex[i] && s.samp[i][11]; inst |= (s.stream[i].freq & 0xC0000000) != 0; dyn |= s.stream[i].vb && s.stream[i].vb->usage & 0x200; } feature(srgb, "sRGB texture"); feature(inst, "instancing"); feature(dyn, "dynamic vertex buffer"); feature(d.indexed && s.ib && s.ib->usage & 0x200, "dynamic index buffer");
    if (s.rt[0]) { snprintf(b, sizeof b, "  target %ux%u format %x%s", s.rt[0]->w, s.rt[0]->h, s.rt[0]->format, s.rs[168] ? "" : " (depth only)"); ++n[b]; }
    if (!s.vs) { std::string t = "  fixed vertex:"; if (s.decl) for (size_t k = 0; k + 1 < s.decl->code.size() && (s.decl->code[k] & 0xFFFF) != 0xFF; k += 2) { snprintf(b, sizeof b, " %u.%u:t%u", s.decl->code[k + 1] >> 16 & 255, s.decl->code[k + 1] >> 24, s.decl->code[k + 1] & 255); t += b; } ++n[t]; }
    if (!s.ps) {                            // texture stages up to the first disabled one: color op,arg1,arg2 | alpha op,arg1,arg2
      std::string t = "  fixed pixel:"; for (u32 i = 0; i < 8 && s.tss[i][1] > 1; ++i) { const u32* q = s.tss[i]; snprintf(b, sizeof b, " [%u,%x,%x|%u,%x,%x c%u t%x%s]", q[1], q[2], q[3], q[4], q[5], q[6], q[11], q[24], s.tex[i] ? "" : " no texture"); t += b; } t += s.rs[28] ? " fog" : ""; t += s.rs[29] ? " specular" : ""; ++n[t];
    }
    for (u32 i = 0; i < 16; ++i) if (s.tex[i]) { snprintf(b, sizeof b, "  texture format %x", s.tex[i]->format); ++n[b]; }
  }
  void clear(const D3dState&, u32, u32, float, u32) override {} void copy(D3dRes*, const u32*, D3dRes*, const u32*, bool) override { ++n["copy"]; }
  void release(D3dRes*) override {} void present() override { if (++frames % 1000 == 0) for (auto& k : n) host_log("gpu: %-90s %llu", k.first.c_str(), (unsigned long long)k.second); }
}; }
Gpu* gpu_create() { return new NullGpu; }
