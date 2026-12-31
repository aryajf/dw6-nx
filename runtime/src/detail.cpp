// Picture options that change what the game itself computes: view distance, detail of the soldiers, fog, camera and shadows. The places and
// numbers come from the DW6 Overhaul mod (draw_distance.cpp, shadow_stable.cpp, quality.cpp, aspect.cpp); here they are functions of the
// host around single functions of the game (HOOKS in emit.py) and numbers inside its code, which the translation reads when it runs
// (LIVE_* in emit.py). With every option at its normal value nothing differs from the original.
#include <algorithm>
#include <cmath>
#include "host.h"

namespace {
u32 g_own = 0;                              // values the game's code reads instead of its constants: +0 pen300, +8 pen500, +10 near, +18 far (double), +20 pen600, +24 pen800, +28 cull (float)
float g_fog[3]; bool g_split = false;
void live() {                               // can change at any time
  const int s = g_split ? 0 : std::clamp(config_int("soldier_detail"), 0, 2); const double lod[] = {1000, 2000, 6000}; const float cull[] = {10000, 15000, 20000};
  wr<double>(g_own, s ? 0 : 300); wr<double>(g_own + 8, s ? 0 : 500); wr<double>(g_own + 0x10, lod[s]); wr<double>(g_own + 0x18, 2 * lod[s]); wr<float>(g_own + 0x20, s ? 0.0f : 600.0f); wr<float>(g_own + 0x24, s ? 0.0f : 800.0f); wr<float>(g_own + 0x28, cull[s]);
  wr<u8>(0x508776, s ? 0xEB : 0x76);        // more than 20 soldiers in view: all of them with the coarse model
  const float fog[] = {1, 1.5f, 2, 3}; for (u32 i = 0; i < 3; ++i) wr<float>(0x7174BC + 4 * i, g_fog[i] * fog[std::clamp(config_int("fog_reach"), 0, 3)]);   // read when a battle starts
  const u32 size[] = {1024, 1536, 2048}, n = size[std::clamp(config_int("shadow_size"), 0, 2)]; for (u32 at : {0x40F009u, 0x40F00Eu, 0x40F03Au, 0x40F03Fu}) wr<u32>(at, n);   // likewise
}
bool g_steady = false; float g_extent[2] = {};
}  // namespace

void detail_frame() {
  static u32 seen = ~0u;
  if (!g_own) {
    g_own = guest_alloc(48, 16); for (u32 i = 0; i < 3; ++i) g_fog[i] = rd<float>(0x7174BC + 4 * i); live();
    const u32 at[][2] = {{0x5087AC, 0}, {0x5087B9, 8}, {0x5086DD, 0x10}, {0x5086B4, 0x18}, {0x5086A2, 0x20}, {0x5086AC, 0x24}, {0x4E9C44, 0x28}, {0x4D6D5A, 0x28}}; for (auto& a : at) wr<u32>(a[0], g_own + a[1]);
  }
  if (u32 r = config_revision(); r != seen) { seen = r; live(); }
}

// ---- view distance. A stage writes its distances into the scene once, then places its objects in a tree (this call), then makes its lists.
void hook_487a70(Cpu* c, GuestFn original) {
  u32 scene = c->edi, sp = c->esp; g_split = rd<u32>(sp + 8) & 0xFF; live(); int level = g_split ? 0 : std::clamp(config_int("draw_distance"), 0, 2);
  auto f = [&](u32 o, float v) { wr<float>(scene + o, v); };
  if (level && (rd<float>(scene + 0x2B53C) != 40000.0f || rd<float>(scene + 0x2B508) != 4000.0f)) { host_log("detail: this stage has distances of its own"); level = 0; }
  const u32 room = level ? 0x20000 : 0x10000, cells[] = {30, 45, 62}; for (u32 at : {0x492A50u, 0x492A80u, 0x492A61u, 0x492A91u}) wr<u32>(at, room);   // matrices of the objects in view
  wr<u32>(0x48FB37, cells[level]); wr<u8>(0x4AEB90, (u8)(level == 2 ? -21 : level ? -13 : -6));   // reach of the ground's own textures, in squares of 250 units; where they fade
  if (level) {
    static const float bands[2][7] = {{6000, 10000, 20000, 20000, 30000, 40000, 60000}, {8000, 12000, 25000, 25000, 40000, 60000, 90000}}; const float trees = level == 1 ? 9000.0f : 12000.0f, end = bands[level - 1][6];
    f(0x2B508, level == 1 ? 12000.0f : 30000.0f); f(0x2B50C, level == 1 ? 24000.0f : 60000.0f); f(0x2B518, trees); f(0x2B51C, 1 / trees); for (u32 b = 0; b < 7; ++b) f(0x2B520 + 4 * b, bands[level - 1][b]);
    f(0x2B53C, end); f(0x2B540, 1 / end); auto grow = [&](u32 o, u32 was, u32 now) { if (rd<u32>(scene + o) == was) wr<u32>(scene + o, now); };
    grow(0x2B550, 0x80, 0x100); if (level == 2) { grow(0x2B54C, 0x280, 0x3C0); grow(0x2B548, 0x800, 0xC00); }
    wr<float>(sp + 4, end);
  }
  host_log("detail: view distance %d, soldiers %d, fog %d, shadow map %u%s", level, g_split ? 0 : config_int("soldier_detail"), config_int("fog_reach"), rd<u32>(0x40F009), g_split ? ", two players" : ""); wr<u32>(g_own + 0x2C, (u32)level); original(c);
}
// Which squares of the map the camera sees. Far away the game's own drawing of that shape loses rows, so all of them count; the exact tests follow for each object.
void hook_489500(Cpu* c, GuestFn original) { if (g_own && rd<u32>(g_own + 0x2C) && !g_split) memset(g_mem + (u32)(c->edx + 0x1574 + 0x80 * c->esi), 0xFF, 128); original(c); }
// Room for the matrices of one object. When there is none left, the game writes through a null pointer; here it gets a place nobody reads.
void hook_48f5e0(Cpu* c, GuestFn original) {
  static u32 spare = 0; u32 record = c->edx; original(c); if (c->eax & 0xFF) return;
  if (!spare) { spare = guest_alloc(0x10000); host_log("detail: no room for the matrices of an object"); }
  wr<u32>(record + 0x28, spare);
}

// ---- camera: (lens, angle, width / height, ...) once per camera and frame
void hook_662e40(Cpu* c, GuestFn original) {
  const float k[] = {0.88f, 1, 1.12f, 1.25f, 1.4f}, by = k[std::clamp(config_int("camera_view"), 0, 4)], shape = rd<float>(c->esp + 0xC);
  if (by != 1 && rd<u32>(0x75C468) && (fabsf(shape - 16.0f / 9) < 0.01f || fabsf(shape - 32.0f / 9) < 0.01f)) wr<float>(c->esp + 8, std::min(rd<float>(c->esp + 8) * by, 2.6f));   // 75C468: the scene of a battle
  original(c);
}

// ---- steady shadows. The game fits its shadow map to the camera in every frame, so its squares wander over the ground and the edges flicker.
// Here the light's picture keeps its directions, its size changes in steps, and it moves by whole squares.
void hook_66e260(Cpu* c, GuestFn original) { g_steady = config_int("shadow_steady"); wr<float>(c->ecx + 0x4C0, g_steady ? 0.0f : 0.99f); original(c); }
void hook_66e870(Cpu* c, GuestFn original) {
  u32 self = c->ecx; wr<float>(self + 0x4C0, g_steady ? 0.0f : 0.99f); original(c); if (!g_steady) return;
  float m[16]; memcpy(m, g_mem + self + 0x18, 64); if (fabsf(m[3]) > 1e-6f || fabsf(m[7]) > 1e-6f || fabsf(m[11]) > 1e-6f || fabsf(m[15] - 1) > 1e-4f) return;   // only the parallel light
  u32 map = rd<u32>(self + 0x100), size = map ? rd<u16>(map + 0x20) : 0; if (size < 256 || size > 8192) return;
  for (int j = 0; j < 2; ++j) {
    const float x = m[j], y = m[4 + j], z = m[8 + j], len = sqrtf(x * x + y * y + z * z); if (!(len > 1e-9f) || !std::isfinite(len)) return;
    const float h = 1 / len, at = -m[12 + j] * h; if (!std::isfinite(at)) return;
    float& e = g_extent[j]; if (e <= 0 || h > e || h < e * 0.6f) e = exp2f(ceilf(log2f(h * 1.02f) * 4) / 4);
    const float step = 2 * e / (float)size, to = floorf(at / step + 0.5f) * step; m[j] = x * h / e; m[4 + j] = y * h / e; m[8 + j] = z * h / e; m[12 + j] = -to / e;
  }
  memcpy(g_mem + self + 0x18, m, 64);
}
