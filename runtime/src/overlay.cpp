// The port's own display on top of the game: a line with the frame rate, and a small menu that opens with + and - together.
// Text goes into a small picture that is copied, enlarged, onto the finished frame, so it needs no shader.
#include <algorithm>
#include <cstring>
#include <mutex>
#include "gpu.h"
#include "overlay.h"

namespace {
const char kChars[] = " %()+,-./0123456789:<>ABCDEFGHIJKLMNOPQRSTUVWXYZms";
const u8 kFont[][5] = {{0, 0, 0, 0, 0}, {0x23, 0x13, 8, 0x64, 0x62}, {0, 0x1C, 0x22, 0x41, 0}, {0, 0x41, 0x22, 0x1C, 0}, {8, 8, 0x3E, 8, 8}, {0, 0x80, 0x70, 0x30, 0}, {8, 8, 8, 8, 8}, {0, 0, 0x60, 0x60, 0}, {0x20, 0x10, 8, 4, 2},
  {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0, 0x42, 0x7F, 0x40, 0}, {0x72, 0x49, 0x49, 0x49, 0x46}, {0x21, 0x41, 0x49, 0x4D, 0x33}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x31}, {0x41, 0x21, 0x11, 9, 7}, {0x36, 0x49, 0x49, 0x49, 0x36}, {0x46, 0x49, 0x49, 0x29, 0x1E},
  {0, 0, 0x14, 0, 0}, {0, 8, 0x14, 0x22, 0x41}, {0, 0x41, 0x22, 0x14, 8},
  {0x7C, 0x12, 0x11, 0x12, 0x7C}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 9, 9, 9, 1}, {0x3E, 0x41, 0x41, 0x51, 0x73}, {0x7F, 8, 8, 8, 0x7F}, {0, 0x41, 0x7F, 0x41, 0},
  {0x20, 0x40, 0x41, 0x3F, 1}, {0x7F, 8, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 2, 0x1C, 2, 0x7F}, {0x7F, 4, 8, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 9, 9, 9, 6}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 9, 0x19, 0x29, 0x46}, {0x26, 0x49, 0x49, 0x49, 0x32},
  {3, 1, 0x7F, 1, 3}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 8, 0x14, 0x63}, {3, 4, 0x78, 4, 3}, {0x61, 0x59, 0x49, 0x4D, 0x43}, {0x7C, 4, 0x78, 4, 0x78}, {0x48, 0x54, 0x54, 0x54, 0x24}};
constexpr u32 kBack = 0xFF101418, kText = 0xFFFFFFFF, kDim = 0xFF8C96A0, kPick = 0xFFFFC83C, kBar = 0xFF263038;

struct Panel {                              // one picture; w and h are in font pixels
  u32 w, h; D3dRes* r = nullptr; u32* px() { return (u32*)(g_mem + r->levels[0].mem); }
  bool ready(D3dRes* (*make)(u32, u32)) { if (!r) r = make(w, h); return r && r->levels[0].mem; }
  void box(u32 x, u32 y, u32 bw, u32 bh, u32 c) { for (u32 j = y; j < std::min(y + bh, h); ++j) for (u32 i = x; i < std::min(x + bw, w); ++i) px()[j * r->levels[0].pitch / 4 + i] = c; }
  void text(u32 x, u32 y, const char* s, u32 c) { for (; *s; ++s, x += 6) if (const char* k = strchr(kChars, *s)) for (u32 i = 0; i < 5; ++i) for (u32 j = 0; j < 8; ++j) if (kFont[k - kChars][i] >> j & 1) box(x + i, y + j, 1, 1, c); }
  void done() { r->levels[0].dirty = r->dirty = true; }
  void show(Gpu* g, D3dRes* back, u32 x, u32 y, u32 used, u32 scale) { u32 a[4] = {0, 0, used, h}, b[4] = {x, y, x + used * scale, y + h * scale}; g->copy(r, a, back, b, false); }
};
Panel g_fps{312, 13}, g_menu{186, 86}; u32 g_fps_w = 0;
constexpr int kRows = 3; bool g_open = false, g_changed = false, g_swallow = false; int g_row = 0; u32 g_old = 0, g_pend = 0; u64 g_down = 0, g_emit = 0;
Panel g_note{312, 42}; std::string g_text; u64 g_until = 0; bool g_new_text = false; std::mutex g_text_lock;
u64 ms() { return plat_ticks() * 1000 / plat_tick_rate(); }

void draw_menu() {
  auto& p = g_menu; char v[24]; p.box(0, 0, p.w, p.h, kBack); p.box(0, 0, p.w, 13, kBar); p.text(6, 3, "DW6-NX MENU", kPick);
  const char* name[] = {"SHOW FPS", "RUMBLE", "CONTROLLERS"}; for (int i = 0; i < kRows; ++i) {
    u32 y = 19 + 14 * (u32)i, c = i == g_row ? kPick : kText; if (i == g_row) p.box(3, y - 3, p.w - 6, 13, kBar);
    if (i == 2) snprintf(v, sizeof v, "A: OPEN"); else if (i) snprintf(v, sizeof v, "< %d%% >", config_int("rumble")); else snprintf(v, sizeof v, "< %s >", config_int("show_fps") ? "ON" : "OFF");
    p.text(8, y, name[i], c); p.text(p.w - 8 - 6 * (u32)strlen(v), y, v, c);
  }
  p.text(8, 64, "UP/DOWN: SELECT", kDim); p.text(8, 74, "LEFT/RIGHT: CHANGE  B: CLOSE", kDim); p.done();
}
void close_menu() { g_open = false; g_swallow = true; config_save(); }
void change(int d) {
  if (g_row == 0) config_set("show_fps", !config_int("show_fps"));
  else if (g_row == 2) return;
  else { config_set("rumble", std::clamp(config_int("rumble") + 10 * d, 0, 100)); pad_rumble(1.0f, 200); }
  g_changed = true;
}
}  // namespace

void overlay_pad(PadInput* p) {
  constexpr u32 both = PadInput::Start | PadInput::Back; u32 b = p->buttons; u64 t = ms();
  u32 dir = b | (p->ly < -0.6f ? (u32)PadInput::Up : 0u) | (p->ly > 0.6f ? (u32)PadInput::Down : 0u) | (p->lx < -0.6f ? (u32)PadInput::Left : 0u) | (p->lx > 0.6f ? (u32)PadInput::Right : 0u), hit = dir & ~g_old; g_old = dir;
  bool combo = (b & both) == both && (hit & both);
  if (g_open) {
    if (combo || hit & PadInput::B) close_menu();
    else { if (hit & (PadInput::Up | PadInput::Down)) g_row = (g_row + (hit & PadInput::Up ? kRows - 1 : 1)) % kRows, g_changed = true; if (g_row == 2 && hit & PadInput::A) { close_menu(); plat_controllers(); *p = PadInput{}; return; } if (hit & (PadInput::Left | PadInput::Right | PadInput::A)) change(hit & PadInput::Left ? -1 : 1); }
  } else if (combo && !g_swallow) { g_open = g_changed = true; g_pend = 0; g_emit = 0; pad_rumble(0, 0); }
  if (g_open || g_swallow) { if (g_swallow && !g_open && !b) g_swallow = false; *p = PadInput{}; return; }
  // + or - alone reaches the game a moment later, so that the pair does not also open the pause menu.
  u32 one = b & both;
  if (one && hit & both) { g_pend = one; g_down = t; }
  if (g_pend) { if (one && t - g_down < 90) p->buttons &= ~both; else { if (!one) { g_emit = t + 60; g_down = g_pend; } g_pend = 0; } }
  if (g_emit) { if (t < g_emit) p->buttons |= (u32)g_down; else g_emit = 0; }
}

void overlay_message(const std::string& t) { std::lock_guard l(g_text_lock); g_text = t; for (char& c : g_text) c = (char)toupper(c); g_until = ms() + 7000; g_new_text = true; }
void overlay_draw(Gpu* g, D3dRes* back, float fps, float frame_ms, float cpu_ms, bool fresh, D3dRes* (*make)(u32, u32)) {
  if (!back) return;
  u32 k = std::max(2u, back->h / 360);
  if (config_int("show_fps") && fps > 0 && g_fps.ready(make)) {
    if (fresh || !g_fps_w) { char s[72]; float gpu = g_gpu_ms.load(std::memory_order_relaxed); int n = snprintf(s, sizeof s, "%.0f FPS  %.1f ms  CPU %.1f ms", (double)fps, (double)frame_ms, (double)cpu_ms); if (gpu > 0) snprintf(s + n, sizeof s - (size_t)n, "  GPU %.1f ms (%u%%)", (double)gpu, g_scene_pct.load(std::memory_order_relaxed)); g_fps_w = std::min(6 * (u32)strlen(s) + 6, g_fps.w); g_fps.box(0, 0, g_fps.w, g_fps.h, kBack); g_fps.text(4, 3, s, fps >= 57 ? kText : kPick); g_fps.done(); }
    g_fps.show(g, back, 8, 8, g_fps_w, k);
  }
  if (std::lock_guard l(g_text_lock); g_until && ms() < g_until && g_note.ready(make)) {
    if (g_new_text) { g_new_text = false; g_note.box(0, 0, g_note.w, g_note.h, kBack); u32 x = 6, y = 6; for (size_t i = 0; i < g_text.size() && y < 36; ++i) { char c[2] = {g_text[i], 0}; if (c[0] == '\n' || x > 300) { x = 6; y += 11; if (c[0] == '\n') continue; } g_note.text(x, y, c, kText); x += 6; } g_note.done(); }
    g_note.show(g, back, (back->w - g_note.w * k) / 2, back->h - (g_note.h + 12) * k, g_note.w, k);
  }
  if (g_open && g_menu.ready(make)) { if (g_changed) draw_menu(), g_changed = false; u32 s = k + 1; g_menu.show(g, back, (back->w - g_menu.w * s) / 2, (back->h - g_menu.h * s) / 2, g_menu.w, s); }
}
