// Passes over the finished 3D picture (part of d3d9.cpp; shaders: runtime/shaders/post.hlsl).
// The game ends its scene by drawing it from a texture onto the screen; what follows is the interface. That one draw is replaced here by a
// draw with edge smoothing, so FXAA needs no extra copy and texts stay sharp. SMAA finds edges and weights in two more targets first; they
// follow the size of the scene (Scale in gpu.h) by themselves. A movie is one quad as well and is sharpened in the same way.
#include "../../build/mod/post_shaders.h"
struct Post {
  D3dRes *quad_vs = nullptr, *fxaa = nullptr, *sharp = nullptr, *glow[2] = {}, *ps[3] = {}, *decl = nullptr, *area = nullptr, *search = nullptr, *edges[2] = {}, *weights[2] = {}; u32 quad = 0, tick = 0; D3dRes* movie = nullptr;
  static D3dRes* shader(D3dRes::Type t, const u32* p, u32 n) { D3dRes* r = make(t, vt_sh); r->code.assign(p, p + n); r->sized = true; return r; }
  static D3dRes* picture(u32 w, u32 h, u32 usage) { D3dRes* r = make(D3dRes::Texture, vt_tex); r->w = w; r->h = h; r->format = 21; r->usage = usage; level(r, w, h, !usage); return r; }
#define VS(n) shader(D3dRes::VertexShader, k##n, (u32)std::size(k##n))
#define PS(n) shader(D3dRes::PixelShader, k##n, (u32)std::size(k##n))
  void start() {
    quad = guest_alloc(96); quad_vs = VS(QuadVS); fxaa = PS(FxaaPS); sharp = PS(SharpPS); ps[0] = PS(EdgePS); ps[1] = PS(WeightPS); ps[2] = PS(MixPS);
    decl = make(D3dRes::VertexDecl, vt_decl); decl->code = {0, 3, 16u << 16, 1 | 5u << 16, 0xFF, 17};
  }
#undef VS
#undef PS
  void tables() {
    if (area) return;
    area = picture(160, 560, 0); search = picture(64, 16, 0); u32 *a = (u32*)(g_mem + area->levels[0].mem), *b = (u32*)(g_mem + search->levels[0].mem);
    for (u32 i = 0; i < 160 * 560; ++i) a[i] = k_area[2 * i] * 0x10101u | (u32)k_area[2 * i + 1] << 24;
    for (u32 i = 0; i < 64 * 16; ++i) b[i] = k_search[i] * 0x1010101u;
    for (D3dRes* r : {area, search}) r->levels[0].dirty = r->dirty = true;
  }
  // The quad of the game: positions on the target and in the picture, one colour. False when it is something else.
  bool corners(const D3dDraw& d, float (*v)[7], float* color) const {
    if (d.up_vertices || !d.indexed || d.prim != 4 || d.vertices != 6 || d.num_vertices != 4 || S.stream_on != 1 || S.stream[0].stride != 28) return false;
    memcpy(v, g_mem + S.stream[0].vb->mem + S.stream[0].offset + (u32)(d.base + (i32)d.min_index) * 28, 112); u32 c[4]; for (u32 i = 0; i < 4; ++i) memcpy(&c[i], &v[i][4], 4);
    if (c[0] != c[1] || c[0] != c[2] || c[0] != c[3]) return false;
    for (u32 i = 0; i < 4; ++i) color[i] = (float)(c[0] >> (i == 3 ? 24 : 16 - 8 * i) & 255) / 255;
    return true;
  }
  void state(D3dRes* v, D3dRes* p, bool blend) {   // everything the draw does not take over from the game
    S.vs = v; S.ps = p; S.decl = decl; for (auto& t : S.tex) t = nullptr; S.tex_on = 0;
    static const u32 rs[][2] = {{7, 0}, {8, 3}, {14, 0}, {15, 0}, {22, 1}, {28, 0}, {52, 0}, {168, 15}, {174, 0}, {194, 0}, {206, 0}}; for (auto& r : rs) Haze::word(r[0], r[1]); if (!blend) Haze::word(27, 0);
    ++S.rs_rev;
  }
  void bind(u32 i, D3dRes* t, bool linear) { S.tex[i] = t; S.tex_on |= 1u << i; for (u32 k : {1u, 2u}) Haze::put(S.samp[i][k], 3); for (u32 k : {5u, 6u}) Haze::put(S.samp[i][k], linear ? 2 : 1); for (u32 k : {7u, 8u, 9u, 11u}) Haze::put(S.samp[i][k], 0); }
  void to(D3dRes* t) { D3dRes* s = surface_of(t, 0); S.rt[0] = s; S.ds = nullptr; S.viewport[0] = S.viewport[1] = 0; S.viewport[2] = t->w; S.viewport[3] = t->h; ++S.rs_rev; g_gpu->clear(S, 1, 0, 1, 0); }
  void pass(const float (*v)[6], const float* color, float more) {   // the backend fills in the sizes, see post_sizes
    memcpy(g_mem + quad, v, 96); float n[4] = {(float)++tick, -1, -1, -1}, m[4] = {more}; ::put(false, 0, n, 1); ::put(false, 1, n, 1); ::put(true, 0, n, 1); ::put(true, 1, color, 1); ::put(true, 2, m, 1);
    D3dDraw d{}; d.prim = 5; d.count = 2; d.vertices = d.num_vertices = 4; d.up_vertices = quad; d.up_stride = 24; g_gpu->draw(S, d);
  }
  static constexpr float kFull[4][6] = {{-1, 1, 0, 1, 0, 0}, {1, 1, 0, 1, 1, 0}, {-1, -1, 0, 1, 0, 1}, {1, -1, 0, 1, 1, 1}}, kWhite[4] = {1, 1, 1, 1};
  bool scene(const D3dDraw& d) {
    D3dRes* t = S.tex[0]; if (!(t->usage & 1) || t->haze || t->mips != 1 || t->w != g_back->w || S.rs[27] || S.rs[15] || S.viewport[0] || S.viewport[2] != t->w || S.viewport[3] != t->h) return false;
    int how = config_int("edge_smoothing"); float v[4][7], color[4]; if (!how || !corners(d, v, color)) return false;
    if (!quad) start();
    static D3dState keep; keep_state(keep, false); D3dRes *rt = S.rt[0], *ds = S.ds; u32 lower = S.viewport[1] ? 1 : 0;
    if (how > 1) {
      tables(); for (auto* a : {edges, weights}) { D3dRes*& r = a[lower]; if (r && (r->w != t->w || r->h != t->h)) destroy(r), r = nullptr; if (!r) r = picture(t->w, t->h, 1); }
      state(quad_vs, ps[0], false); to(edges[lower]); bind(0, t, true); pass(kFull, kWhite, 0);
      state(quad_vs, ps[1], false); to(weights[lower]); bind(0, edges[lower], true); bind(1, area, true); bind(2, search, false); pass(kFull, kWhite, 0);
      state(quad_vs, ps[2], false); bind(1, weights[lower], true);
    } else state(quad_vs, fxaa, false);
    bind(0, t, true); S.rt[0] = rt; S.ds = ds; memcpy(S.viewport, keep.viewport, sizeof S.viewport); ++S.rs_rev; pass(kFull, color, sharpened == g_presents ? 0 : strength()); keep_state(keep, true);
    static int told = 0; if (told != how) { told = how; host_log("post: the scene goes to the screen with %s, %ux%u", how > 1 ? "SMAA" : "FXAA", t->w, t->h); }
    return true;
  }
  bool film(const D3dDraw& d) {
    int how = config_int("movie_sharpness"); float v[4][7], color[4]; if (!how || in_viewport(S) || !corners(d, v, color)) return false;
    if (!quad) start();
    static D3dState keep; keep_state(keep, false); D3dRes* t = S.tex[0]; float q[4][6], w = (float)S.viewport[2], h = (float)S.viewport[3];
    for (u32 i = 0; i < 4; ++i) { const float p[6] = {(v[i][0] + 0.5f - (float)S.viewport[0]) / w * 2 - 1, 1 - (v[i][1] + 0.5f - (float)S.viewport[1]) / h * 2, 0, 1, v[i][5], v[i][6]}; memcpy(q[i], p, sizeof p); }
    state(quad_vs, sharp, true); bind(0, t, true); pass(q, color, how > 1 ? 1.0f : 0.5f); keep_state(keep, true);
    static int told = 0; if (told != how) { told = how; host_log("post: movies of %ux%u are sharpened", t->w, t->h); }
    return true;
  }
  // The light passes end with "scene + glow". The glow is one eighth of the screen wide, and enlarged as it is it shows its squares; this
  // shader enlarges it with a smooth curve and hides the steps of 8 bits. See also D3dRes::whole and the format in new_texture.
  // A scene that is smaller than the screen is sharpened in the same pass.
  u32 sharpened = ~0u;                      // the picture this was done in last
  static float strength() { const u32 pct = g_scene_pct.load(std::memory_order_relaxed); return pct < 100 ? 0.35f + 0.015f * (float)(100 - std::max(pct, 70u)) : 0; }
  bool light(const D3dDraw& d) {
    if (!S.ps || !S.ps->whole || S.ps == glow[0] || S.ps == glow[1] || !S.tex[2] || !S.rt[0]) return false;
    if (!glow[0]) { u32 i = 0; for (D3dRes* g : {shader(D3dRes::PixelShader, kGlowPS, (u32)std::size(kGlowPS)), shader(D3dRes::PixelShader, kCrispGlowPS, (u32)std::size(kCrispGlowPS))}) g->sized = false, g->whole = true, glow[i++] = g; host_log("post: the light passes end with a smooth glow of %ux%u", S.tex[2]->w, S.tex[2]->h); }
    const float more = config_int("edge_smoothing") ? strength() : 0; const u32 p = g_scene_pct.load(std::memory_order_relaxed), w = S.rt[0]->w, h = S.rt[0]->h; if (more > 0) sharpened = g_presents;
    float was[3][4], now[3][4] = {{more}, {(float)S.tex[2]->w, (float)S.tex[2]->h, 1 / (float)S.tex[2]->w, 1 / (float)S.tex[2]->h}, {(float)w, (float)h, 1 / (float)std::max(w * p / 100 & ~7u, 8u), 1 / (float)std::max(h * p / 100 & ~3u, 4u)}}; memcpy(was, S.psf[29], sizeof was);
    D3dRes* ps = S.ps; u32 f[2] = {S.samp[2][5], S.samp[2][6]}; S.ps = glow[more > 0]; ::put(true, 29, now[0], 3); for (u32 k : {5u, 6u}) Haze::put(S.samp[2][k], 2);
    g_haze.draw(d); S.ps = ps; ::put(true, 29, was[0], 3); for (u32 k : {5u, 6u}) Haze::put(S.samp[2][k], f[k - 5]); return true;
  }
  bool draw(const D3dDraw& d) {             // true: done, the draw of the game is not needed
    if (S.vs || S.ps || S.rt[0] != g_back || !S.tex[0] || d.prim != 4) return false;
    return S.tex[0] == movie ? film(d) : scene(d);
  }
  void gone(D3dRes* r) { if (r == movie) movie = nullptr; }
} g_post;
