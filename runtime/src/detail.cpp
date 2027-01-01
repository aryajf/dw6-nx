// Picture options that change what the game itself computes: view distance, detail of the soldiers, fog, camera and shadows. The places and
// numbers come from the DW6 Overhaul mod (draw_distance.cpp, shadow_stable.cpp, quality.cpp, aspect.cpp); here they are functions of the
// host around single functions of the game (HOOKS in emit.py) and numbers inside its code, which the translation reads when it runs
// (LIVE_* in emit.py). With every option at its normal value nothing differs from the original.
#include <algorithm>
#include <cmath>
#include "host.h"
#include "gpu.h"

namespace {
u32 g_own = 0;                              // values the game's code reads instead of its constants: +0 pen300, +8 pen500, +10 near, +18 far (double), +20 pen600, +24 pen800, +28 cull (float)
float g_fog[3]; bool g_split = false;
float g_room = 1, g_room_gpu = 1, g_room_cpu = 1; u32 g_scene = 0, g_level = 0;   // room: how much of the added detail there is time for, 0 to 1 (detail_load); below 0: the game's own distances shrink too, at -1 to about those of its GRAPHIC DETAIL LOW; scene, level: of the last battle
const float kProps[] = {4000, 12000, 30000}, kTrees[] = {6000, 9000, 12000};   // per level
float between(float a, float b) { return a + (b - a) * std::max(g_room, 0.0f); }
float less(float part) { return 1 + part * std::min(g_room, 0.0f); }   // 1, or down to 1 - part
void live() {                               // can change at any time
  const int s = g_split ? 0 : std::clamp(config_int("soldier_detail"), 0, 2); const float far[] = {1000, 2000, 6000}, cull[] = {10000, 15000, 20000};
  const double lod = (s ? between(450, far[s]) : 1000) * less(0.35f);
  wr<double>(g_own, s ? 0 : 300); wr<double>(g_own + 8, s ? 0 : 500); wr<double>(g_own + 0x10, lod); wr<double>(g_own + 0x18, 2 * lod); wr<float>(g_own + 0x20, s ? 0.0f : 600.0f); wr<float>(g_own + 0x24, s ? 0.0f : 800.0f); wr<float>(g_own + 0x28, between(10000, cull[s]) * less(0.35f));
  // Shadows of characters reach 1380 units (92). The game takes off 15 or 20 at once when more than 50 or 100 soldiers are in view, down to 830,
  // and the shadows of the soldiers around go out, come back, go out. Here it gives way a little and only under load, and the distance counts from the player.
  wr<u8>(0x508459, (u8)(92 + lroundf(6 * std::min(g_room, 0.0f)))); wr<u8>(0x508470, g_split ? 5 : 0); wr<u8>(0x508475, g_split ? 5 : 0);
  wr<u8>(0x508776, s ? 0xEB : 0x76);        // more than 20 soldiers in view: all of them with the coarse model
  const float fog[] = {1, 1.5f, 2, 3}; for (u32 i = 0; i < 3; ++i) wr<float>(0x7174BC + 4 * i, g_fog[i] * fog[std::clamp(config_int("fog_reach"), 0, 3)]);   // read when a battle starts
  const u32 size[] = {1024, 1536, 2048, 3072}, n = size[std::clamp(config_int("shadow_size"), 0, 3)]; for (u32 at : {0x40F009u, 0x40F00Eu, 0x40F03Au, 0x40F03Fu}) wr<u32>(at, n);   // likewise
}
const float kBands[2][7] = {{6000, 10000, 20000, 20000, 30000, 40000, 60000}, {8000, 12000, 25000, 25000, 40000, 60000, 90000}}; float g_bands[7], g_near[2], g_trees;   // how far objects of each size reach; g_*: in the stage itself
void props() {                              // stage objects: how far they reach, from where on they are drawn coarser, and how far trees reach
  const float *far = g_level ? kBands[g_level - 1] : g_bands, part = less(0.4f);
  for (u32 b = 0; b < 7; ++b) wr<float>(g_scene + 0x2B520 + 4 * b, between(g_bands[b], far[b]) * part);
  if (g_level) { const float end = between(40000, far[6]); wr<float>(g_scene + 0x2B53C, end); wr<float>(g_scene + 0x2B540, 1 / end); }
  const float near = between(g_near[0], g_level ? kProps[g_level] : g_near[0]) * less(0.25f), trees = between(g_trees, g_level ? kTrees[g_level] : g_trees) * less(0.33f);
  wr<float>(g_scene + 0x2B508, near); wr<float>(g_scene + 0x2B50C, g_level ? 2 * near : g_near[1] * less(0.25f)); wr<float>(g_scene + 0x2B518, trees); wr<float>(g_scene + 0x2B51C, 1 / trees);
}
// The ground shows its own textures within some squares of 250 units around the camera, and one picture of everything behind that. The game
// reads the number from the object of the ground whenever the camera enters another square; -1 as the last square makes it do so at once.
const u32 kCells[] = {30, 45, 62};
void ground() {
  if (!g_level) return;
  const u32 n = (u32)lroundf(between(30, (float)kCells[g_level])); bool any = false;
  for (u32 o : {0x28254u, 0x28270u}) {        // the ground itself and a second layer some stages have
    u32 p = rd<u32>(g_scene + o); if (p < kHeapBase || p >= kGuestSize - 0x1000 || rd<u32>(p) != 0x71E6B0 || rd<u32>(p + 0x20) < 30 || rd<u32>(p + 0x20) > 62) continue;
    any = true; if (rd<u32>(p + 0x20) != n) wr<u32>(p + 0x20, n), wr<u32>(p + 0x24, ~0u), wr<u32>(p + 0x28, ~0u);
  }
  if (any) wr<u8>(0x4AEB90, (u8)(i32)lroundf(between(-6, g_level == 2 ? -21 : -13)));   // where they begin to fade, counted from that end
}
bool g_steady = false; float g_extent[2] = {};
}  // namespace

void detail_frame() {
  g_ms_off = config_int("edge_smoothing") > 0;   // gpu.h
  static u32 seen = ~0u;
  if (!g_own) {
    g_own = guest_alloc(48, 16); for (u32 i = 0; i < 3; ++i) g_fog[i] = rd<float>(0x7174BC + 4 * i); live();
    const u32 at[][2] = {{0x5087AC, 0}, {0x5087B9, 8}, {0x5086DD, 0x10}, {0x5086B4, 0x18}, {0x5086A2, 0x20}, {0x5086AC, 0x24}, {0x4E9C44, 0x28}, {0x4D6D5A, 0x28}}; for (auto& a : at) wr<u32>(a[0], g_own + a[1]);
  }
  if (u32 r = config_revision(); r != seen) { seen = r; live(); }
}

// Once a frame, with the number of vertices the game drew. Soldier Detail and Draw Distance multiply them, most of all in the middle of an
// enemy base, and the Switch then needs longer than a refresh. So the distances of the fine models follow a number of vertices, and that number
// follows the GPU (and the time the game thread needs, room_cpu): what is close stays fine, the rest changes to the coarse models of the game first, and the picture keeps its full size.
u64 g_paced = 0;
void detail_load(u32 vertices, float cpu_ms) {
  static const float ns = getenv("DW6_GPU_NS") ? strtof(getenv("DW6_GPU_NS"), nullptr) : 0;   // PC: a GPU that needs so long for one vertex
  static const float extra = getenv("DW6_CPU_MS") ? strtof(getenv("DW6_CPU_MS"), nullptr) : 0; static float cpu = 0; cpu += (std::min(cpu_ms + extra, 40.0f) - cpu) * 0.08f;
  static float budget = 330e3f, set = 1; static u32 n = 0; const float gpu = ns > 0 ? 4 + (float)vertices * ns * 1e-6f : g_gpu_ms.load(std::memory_order_relaxed), v = (float)vertices; const u32 pct = g_scene_pct.load(std::memory_order_relaxed);
  if (!g_own || gpu <= 0) return;           // the PC has time to spare
  const float top = config_int("soldier_detail") > 0 || g_level ? 1.0f : 0.0f;   // nothing added: only the way down is left
  {
    if (gpu > (pct <= 80 ? 14.2f : 15.4f) && v > budget * 0.7f) budget = std::max(budget * 0.99f, 190e3f); else if (gpu < 13.5f && pct >= 90 && g_room < 1) budget = std::min(budget * 1.004f, 900e3f);
    const float over = v / budget; g_room_gpu = std::clamp(over > 1 ? g_room_gpu - std::min(0.06f, (over - 1) * 0.15f) : over < 0.88f ? g_room_gpu + 0.008f : g_room_gpu, 0.0f, 1.0f);
    g_room_cpu = std::clamp(cpu > 15.6f ? g_room_cpu - std::min(0.02f, (cpu - 15.6f) * 0.015f) : cpu < 14.4f ? g_room_cpu + 0.0015f : g_room_cpu, -1.0f, top); g_room = std::min(g_room_gpu, g_room_cpu);
  }
  if (++n % 1800 == 0) host_log("detail: room %.2f, %.0fk of %.0fk vertices, GPU %.1f ms, CPU %.1f ms", (double)g_room, (double)v / 1000, (double)budget / 1000, (double)gpu, (double)cpu);
  if (fabsf(g_room - set) < 0.02f && (g_room == set || (g_room > -1 && g_room < top))) return;
  set = g_room; live(); if (g_scene && rd<u32>(0x75C468) == g_scene) props(), ground();
}

// ---- view distance. A stage writes its distances into the scene once, then places its objects in a tree (this call), then makes its lists.
void hook_487a70(Cpu* c, GuestFn original) {
  u32 scene = c->edi, sp = c->esp; g_split = rd<u32>(sp + 8) & 0xFF; live(); int level = g_split ? 0 : std::clamp(config_int("draw_distance"), 0, 2);
  auto f = [&](u32 o, float v) { wr<float>(scene + o, v); };
  if (level && (rd<float>(scene + 0x2B53C) != 40000.0f || rd<float>(scene + 0x2B508) != 4000.0f)) { host_log("detail: this stage has distances of its own"); level = 0; }
  const u32 room = level ? 0x20000 : 0x10000, *cells = kCells; for (u32 at : {0x492A50u, 0x492A80u, 0x492A61u, 0x492A91u}) wr<u32>(at, room);   // matrices of the objects in view
  wr<u32>(0x48FB37, cells[level]); wr<u8>(0x4AEB90, (u8)(level == 2 ? -21 : level ? -13 : -6));   // reach of the ground's own textures, in squares of 250 units; where they fade
  for (u32 b = 0; b < 7; ++b) g_bands[b] = rd<float>(scene + 0x2B520 + 4 * b);
  g_near[0] = rd<float>(scene + 0x2B508); g_near[1] = rd<float>(scene + 0x2B50C); g_trees = rd<float>(scene + 0x2B518);
  if (level) {
    const float end = kBands[level - 1][6]; for (u32 b = 0; b < 7; ++b) g_bands[b] = std::min(g_bands[b], kBands[level - 1][b]), f(0x2B520 + 4 * b, kBands[level - 1][b]);   // the tree is made for the full distance
    f(0x2B53C, end); f(0x2B540, 1 / end); auto grow = [&](u32 o, u32 was, u32 now) { if (rd<u32>(scene + o) == was) wr<u32>(scene + o, now); };
    grow(0x2B550, 0x80, 0x100); if (level == 2) { grow(0x2B54C, 0x280, 0x3C0); grow(0x2B548, 0x800, 0xC00); }
    wr<float>(sp + 4, end);
  }
  host_log("detail: view distance %d, soldiers %d, fog %d, shadow map %u%s", level, g_split ? 0 : config_int("soldier_detail"), config_int("fog_reach"), rd<u32>(0x40F009), g_split ? ", two players" : ""); wr<u32>(g_own + 0x2C, (u32)level); g_scene = scene; g_level = (u32)level; if (level) { const float r = g_room; g_room = 1; props(); g_room = r; } original(c); if (g_near[0] > 1 && g_trees > 1) props(); else g_scene = 0;
}
// Which squares of the map the camera sees: 32 x 32 of 2500 units, one word per row (z), x from the highest bit down. The game draws the
// triangle of its view into them, but past 44000 units its lines lose rows. Here every square counts that the triangle touches, with a wide
// margin, as far as objects reach at the moment; the exact tests follow for each object. (Marking all squares works too, but then the game
// walks through every object of the map: more than 1 ms a frame in Chang Ban on the Switch.)
void hook_489500(Cpu* c, GuestFn original) {
  if (g_own && rd<u32>(g_own + 0x2C) && !g_split) {
    u32* row = (u32*)(g_mem + (u32)(c->edx + 0x1574 + 0x80 * c->esi)); float p[3][2];   // the triangle is in the frame of the caller: two far corners, then the camera
    for (u32 i = 0; i < 3; ++i) p[i][0] = rd<float>(c->esp + 4 + 0x18 + 0x10 * i) - 80000, p[i][1] = rd<float>(c->esp + 4 + 0x20 + 0x10 * i) - 80000;
    const float turn = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]), reach = rd<float>(g_scene + 0x2B53C) * 1.3f + 5000;
    if (!(fabsf(turn) > 1e6f) || !(reach > 5000)) memset(row, 0xFF, 128);
    else {
      float e[3][3]; for (u32 i = 0; i < 3; ++i) { const float *a = p[i], *b = p[(i + 1) % 3], x = b[0] - a[0], z = b[1] - a[1], n = (turn > 0 ? 1.0f : -1.0f) / std::max(sqrtf(x * x + z * z), 1.0f); e[i][0] = -z * n; e[i][1] = x * n; e[i][2] = -(e[i][0] * a[0] + e[i][1] * a[1]); }
      for (u32 j = 0; j < 32; ++j) {
        u32 bits = 0; const float z = 2500 * (float)j + 1250, dz = z - p[2][1];
        for (u32 i = 0; i < 32; ++i) { const float x = 2500 * (float)i + 1250, dx = x - p[2][0]; bool in = dx * dx + dz * dz < reach * reach; for (auto& k : e) in = in && k[0] * x + k[1] * z + k[2] > -6800; if (in) bits |= 0x80000000u >> i; }
        row[j] |= bits;
      }
    }
  }
  original(c);
}
// Room for the matrices of one object. When there is none left, the game writes through a null pointer; here it gets a place nobody reads.
void hook_48f5e0(Cpu* c, GuestFn original) {
  static u32 spare = 0; u32 record = c->edx; original(c); if (c->eax & 0xFF) return;
  if (!spare) { spare = guest_alloc(0x10000); host_log("detail: no room for the matrices of an object"); }
  wr<u32>(record + 0x28, spare);
}

// ---- shadows that fall into the picture from outside. The game lets only those objects and characters cast a shadow that the camera sees
// themselves. The long shadow of a tree or a banner beside the camera then comes and goes while the camera turns. Here the shadow counts too:
// a ball that moves from the object along the light until it is on the ground, against the sides of the view.
float g_sun[3] = {};                         // direction of the light
void sun(u32 light) { if (const float y = rd<float>(light + 0x8C); rd<u32>(0x75C468) && y < -0.2f && y > -1.01f) g_sun[0] = rd<float>(light + 0x88), g_sun[1] = y, g_sun[2] = rd<float>(light + 0x90); }
bool shadow_seen(u32 planes, const float* at, float r, float high) {
  if (g_sun[1] > -0.2f) return false;
  const float t = high / -g_sun[1];
  for (u32 i = 0; i < 5; ++i) {
    float n[4]; memcpy(n, g_mem + planes + 16 * i, 16); const float a = n[0] * at[0] + n[1] * at[1] + n[2] * at[2] + n[3], b = a + t * (n[0] * g_sun[0] + n[1] * g_sun[1] + n[2] * g_sun[2]); if (std::max(a, b) < -r) return false;
  }
  return true;
}
void hook_4948f0(Cpu* c, GuestFn original) {          // eax: the view; (scene, object, its distance); al: the camera sees it
  const u32 v = c->eax, scene = rd<u32>(c->esp + 4), o = rd<u32>(c->esp + 8); const float far = rd<float>(rd<u32>(c->esp + 12)); original(c);
  if ((c->eax & 0xFF) || v || g_split || far > 9000 || !(rd<u8>(scene + 0x2B56D))) return;
  const float wide = rd<float>(o + 0x20C), high = rd<float>(o + 0x208), *at = (const float*)(g_mem + o + 0x80); if (far - wide > 4500 || high < 100) return;
  const u32 kinds = rd<u32>(0x75C444), list = rd<u32>(kinds + 0x30), k = rd<u32>(o + 0x150); if (!list || k > rd<u32>(kinds + 0x2C) || !rd<u32>(list + 100 * k) || !rd<u32>(list + 100 * k + 0x24)) return;   // it has no shadow
  const u32 n = rd<u32>(scene + 0x27FF4); if (n >= 256 || (n && rd<u32>(scene + 0x27520 + 4 * (n - 1)) == o) || !shadow_seen(rd<u32>(scene + 0x2824C), at, wide, high)) return;
  wr<u32>(scene + 0x27520 + 4 * n, o); wr<u8>(scene + 0x27D20 + n, 1); wr<u32>(scene + 0x27FF4, n + 1);   // 1: only its shadow is drawn
}
void hook_4e9c10(Cpu* c, GuestFn original) {          // eax: a character; (the view, its number)
  const u32 unit = c->eax, view = rd<u32>(c->esp + 4), i = rd<u32>(c->esp + 8); const float far = rd<float>(unit + 0x27C + 4 * i);
  if (!i && !g_split && far > 0 && far < 1380 && rd<u32>(0x75C468)) {
    const u32 body = rd<u32>(unit + 0x26C) ? rd<u32>(unit + 0x26C) : unit, planes = rd<u32>(view + 0x48); const float* at = (const float*)(g_mem + body + 0x14); constexpr float high = 420;   // with the banner some of them carry
    if (!shadow_seen(planes, at, 90, 0) && shadow_seen(planes, at, 60, high)) {   // not in the picture, its shadow is: the game takes it for seen
      float d[6]; for (u32 k = 0; k < 6; ++k) d[k] = rd<float>(planes + 16 * k + 12), wr<float>(planes + 16 * k + 12, 1e9f);
      original(c); for (u32 k = 0; k < 6; ++k) wr<float>(planes + 16 * k + 12, d[k]); return;
    }
  }
  original(c);
}

// ---- who casts a shadow. The game's lists are first come, first served: 50 characters and 128 objects of the stage. In a crowd or among many
// trees a near one is left out in one picture and not in the next. Characters: the nearest 50, and one that had
// a shadow in the last picture keeps it until it is clearly farther away than the others; else the banners in a crowd flicker. Stage: all the 256 the list has room for.
void hook_508970(Cpu* c, GuestFn original) {          // eax: the units, (unit); the caller keeps the distance as a number of 0 to 127
  static u32 key[50], had[50], had_n = 0; const u32 list = c->eax + 0xF9E24, unit = rd<u32>(c->esp + 4); u32 n = 0, far = 0, now = rd<u32>(c->esp + 0x1C);
  while (n < 50 && rd<u32>(list + 4 * n)) ++n;
  static u32 cast[50], cast_n = 0; if (!n) { memcpy(had, cast, sizeof had); had_n = cast_n; cast_n = 0; }   // the next picture
  if (std::find(had, had + had_n, unit) != had + had_n) now = now > 20 ? now - 20 : 0;
  if (n < 50) key[n] = now, cast[n] = unit, cast_n = n + 1; else { for (u32 i = 1; i < 50; ++i) if (key[i] > key[far]) far = i; if (key[far] > now) key[far] = now, cast[far] = unit, wr<u32>(list + 4 * far, unit); }
  original(c);
}
void hook_495af0(Cpu* c, GuestFn original) {          // esi: the scene, edi: the view
  const u32 at = c->esi + 0x2B55C, size = rd<u32>(at); if (size != 0x100 || c->edi) { original(c); return; }   // two players have smaller lists
  wr<u32>(at, rd<u32>(c->esi + 0x27FF4) < 256 ? 0x200 : 0); original(c); wr<u32>(at, size);   // the game takes half of it, or all of it in a scene of the story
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
  u32 self = c->ecx; sun(self); wr<float>(self + 0x4C0, g_steady ? 0.0f : 0.99f); original(c); if (!g_steady) return;
  float m[16]; memcpy(m, g_mem + self + 0x18, 64); if (fabsf(m[3]) > 1e-6f || fabsf(m[7]) > 1e-6f || fabsf(m[11]) > 1e-6f || fabsf(m[15] - 1) > 1e-4f) return;   // only the parallel light
  u32 map = rd<u32>(self + 0x100), size = map ? rd<u16>(map + 0x20) : 0; if (size < 256 || size > 8192) return;
  for (int j = 0; j < 2; ++j) {
    const float x = m[j], y = m[4 + j], z = m[8 + j], len = sqrtf(x * x + y * y + z * z); if (!(len > 1e-9f) || !std::isfinite(len)) return;
    const float h = 1 / len, at = -m[12 + j] * h; if (!std::isfinite(at)) return;
    float& e = g_extent[j]; if (e <= 0 || h > e || h < e * 0.8f) e = exp2f(ceilf(log2f(h * 1.01f) * 8) / 8);
    const float step = 2 * e / (float)size, to = floorf(at / step + 0.5f) * step; m[j] = x * h / e; m[4 + j] = y * h / e; m[8 + j] = z * h / e; m[12 + j] = -to / e;
  }
  memcpy(g_mem + self + 0x18, m, 64);
}
