// Buttons of a Nintendo Switch, PlayStation or Xbox controller in the bars at the bottom of the menus ("Select, Enter, Back"). The game only has pictures of keyboard keys, all in
// one interface texture (station_e[26]). They are painted over when that texture is loaded or the setting changes, so drawing costs nothing extra.
// Where the keys lie and how the texture is recognised comes from the DW6 Overhaul mod (docs/re/ui.md); the pictures from tools/button_icons.py.
#include <algorithm>
#include <cstring>
#include "gpu.h"
#include "launcher.h"

namespace {
enum Icon { A, B, X, Y, DpadV, DpadH, Dpad, ZL, ZR, StickUp, StickDown, StickLeft, StickRight, kIcons };
enum When { Always, Map, NotMap };          // Home and End zoom the map of the pause menu, with the right stick; elsewhere they are the triggers
constexpr struct { u16 x, y, w; Icon icon; When when; } kCells[] = {
  {936, 648, 32, A, Always}, {936, 712, 32, A, Always}, {824, 800, 32, A, Always}, {968, 648, 32, B, Always}, {936, 680, 32, B, Always}, {968, 712, 32, B, Always},   // Enter, Esc
  {792, 768, 32, DpadV, Always}, {968, 680, 32, DpadH, Always}, {792, 800, 32, Dpad, Always}, {992, 776, 32, X, Always}, {936, 488, 64, Y, Always},                   // arrows, Tab, Shift
  {936, 520, 64, StickDown, Map}, {936, 456, 64, StickUp, Map}, {936, 520, 64, ZL, NotMap}, {936, 456, 64, ZR, NotMap},                                             // Home, End
  {936, 552, 64, StickLeft, Always}, {936, 584, 64, StickRight, Always}};                                                                                         // Delete, PgDn
constexpr u32 kEnterSum = 423654;           // the bytes of the Enter key, x 937..965, y 650..676
std::vector<u32> g_icons, g_keys; std::vector<D3dRes*> g_atlas; bool g_map = false; int g_style = 0;   // 0 keyboard, 1 Switch, 2 PlayStation, 3 Xbox; g_keys: the keyboard pictures

bool on_map() {                             // the pause menu of a battle shows its map page
  u32 m = rd<u32>(0x75C408), s = m ? rd<u32>(m + 0x30) : 0; if (!s || rd<u32>(s) != 0x7175A4) return false;
  u32 sub = rd<u32>(s + 0x10), menu = rd<u32>(0x75C5EC); return (sub == 1 || sub == 2) && menu && rd<u32>(menu + 0x18) == 1;
}
void paint(D3dRes* r, bool all) {
  auto& l = r->levels[0];
  for (auto& c : kCells) if (c.when == Always ? all : (c.when == Map) == g_map)
    for (u32 y = 0; y < 32; ++y) memcpy(g_mem + l.mem + (c.y + y) * l.pitch + c.x * 4, g_style ? &g_icons[(c.icon * 32u + y) * 192 + 64 * (u32)(g_style - 1)] : &g_keys[((u32)(&c - kCells) * 32 + y) * 64], c.w * 4u);
  l.dirty = r->dirty = true;
}
void words() {                              // written with letters, not a picture
  static const char* k[] = {"2P PRESS F12", "2P PRESS +", "2P PRESS OPT", "2P PRESS MENU"}; char* t = (char*)g_mem + 0x7203E0; if (!strncmp(t, "2P PRESS ", 9)) strcpy(t, k[g_style]);   // room for 15 letters
}
}  // namespace

void buttons_loaded(D3dRes* r) {            // the game has filled a texture
  if (r->w != 1024 || r->h != 1024 || r->format != 21 || !r->levels[0].mem) return;
  const auto& l = r->levels[0]; u32 sum = 0; for (u32 y = 650; y < 677; ++y) { const u8* p = g_mem + l.mem + y * l.pitch + 937 * 4; for (u32 x = 0; x < 29 * 4; ++x) sum += p[x]; }
  if (sum != kEnterSum) return;
  static const bool have = [] { int w, h; return image_load("buttons.png", &w, &h, &g_icons) && w == 192 && h == 32 * kIcons; }(); if (!have) return;
  if (g_keys.empty()) {
    g_keys.resize(std::size(kCells) * 32 * 64); for (auto& c : kCells) for (u32 y = 0; y < 32; ++y) memcpy(&g_keys[((u32)(&c - kCells) * 32 + y) * 64], g_mem + l.mem + (c.y + y) * l.pitch + c.x * 4, c.w * 4u);
    g_style = std::clamp(config_int("button_icons"), 0, 3); words(); host_log("buttons: style %d in the menus", g_style);
  }
  if (std::find(g_atlas.begin(), g_atlas.end(), r) == g_atlas.end()) g_atlas.push_back(r);
  paint(r, true);
}
void buttons_gone(D3dRes* r) { if (!g_atlas.empty()) g_atlas.erase(std::remove(g_atlas.begin(), g_atlas.end(), r), g_atlas.end()); }
void buttons_frame() {
  if (g_atlas.empty()) return;
  static u32 seen = ~0u; if (u32 v = config_revision(); v != seen) {
    seen = v; if (int k = std::clamp(config_int("button_icons"), 0, 3); k != g_style) { g_style = k; words(); for (D3dRes* r : g_atlas) paint(r, true); }
  }
  if (bool m = on_map(); m != g_map) { g_map = m; for (D3dRes* r : g_atlas) paint(r, false); }
}
