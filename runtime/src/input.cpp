// DirectInput 8 with two devices, one for each player of the split screen: pads that look like Microsoft's driver for the Xbox 360 pad.
// The game has a built-in button profile for that name (FUN_00611c00, profile 10), so nothing has to be configured.
//   X/Y left stick, Rx/Ry right stick, Z both triggers, buttons A B X Y LB RB Back Start LS RS LT RT, POV 0 d-pad
#include <algorithm>
#include <cmath>
#include <mutex>
#include "host.h"
#include "overlay.h"
namespace {
constexpr u32 E_ARG = 0x80070057, E_NOITEM = 0x80070002, E_NOIF = 0x80004002, E_UNSUP = 0x80004001, E_NODEV = 0x80040154;
constexpr u32 kPov = 32, kButton0 = 48, kStateSize = 272, kDevType = 0x00010215;
constexpr u32 kPads = 2, kInst = 0xD6E60001;   // the instance GUID starts with kInst + player
const u32 kInstance[4] = {kInst, 0x4F560D06, 0x57440080, 0x01564F36}, kProduct[4] = {0x028E045E, 0, 0x49500000, 0x44495644};
const char* const kName = "Controller (XBOX 360 For Windows)";
struct { u32 guid, offset; const char* name; } const kAxis[5] = {{0xA36D02E0, 0, "X Axis"}, {0xA36D02E1, 4, "Y Axis"}, {0xA36D02E2, 8, "Z Axis"}, {0xA36D02F4, 12, "X Rotation"}, {0xA36D02F5, 16, "Y Rotation"}};
struct Event { u32 offset, data, time, seq; };
std::recursive_mutex g_lock;
struct Pad {
  i32 range[5][2] = {{0, 65535}, {0, 65535}, {0, 65535}, {0, 65535}, {0, 65535}}; u8 last[12] = {}; u32 last_pov = ~0u; std::vector<Event> queue; u32 dev = 0;
  float rx = 0, ry = 0, magnitude = 0, gain = 1; u32 duration = 100000;
} g_pad[kPads];
u32 g_seq = 0, vt_effect = 0, vt_idle = 0;
u32 player(u32 obj) { u32 i = rd<u32>(obj + 12); return i < kPads ? i : 0; }   // devices and effects carry their player at +12
Pad& pad(Args a) { return g_pad[player(a(0))]; }

u32 ok(Args) { return 0; }
u32 one(Args) { return 1; }
u32 unsupported(Args) { return E_UNSUP; }
u32 nointerface(Args a) { wr<u32>(a(2), 0); return E_NOIF; }
u32 now_ms() { return (u32)(plat_ticks() * 1000 / plat_tick_rate()); }

// The battle keeps the d-pad off the movement stick (the profile binds only "down", the horse call).
bool live_battle() { u32 m = rd<u32>(0x75C408), s = m ? rd<u32>(m + 0x30) : 0; return s && rd<u32>(s) == 0x7175A4 && !rd<u32>(s + 0x10); }

// Which controller belongs to which player. With one player every controller works: the one used last is player 1. Where the game shows
// "2P PRESS START" (choice of officers, preparation), Start on another controller makes it player 2, and from then on both keep theirs.
int g_who[kPads] = {-1, -1}; bool g_joined = false, g_two = false; PadInput g_was[kControllers];
void assign(const PadInput* in, u32 on) {
  u32 m = rd<u32>(0x75C408), sc = m ? rd<u32>(m + 0x30) : 0, vt = sc ? rd<u32>(sc) : 0, st = rd<u32>(0x75C4DC); bool can_join = vt == 0x7221E0 || (vt == 0x7175A4 && rd<u32>(sc + 0x10));
  g_two = rd<u32>(st ? st : 0x767070) & 1; if (!g_two && !can_join) g_joined = false;
  auto there = [&](int i) { return i >= 0 && (on >> i & 1); }; auto other = [&](int not_this) { for (int i = 0; i < (int)kControllers; ++i) if (there(i) && i != not_this) return i; return -1; };
  auto far = [](const PadInput& p) { return std::max({fabsf(p.lx), fabsf(p.ly), fabsf(p.rx), fabsf(p.ry), p.lt, p.rt}) > 0.6f; };
  if (!g_two && !g_joined) for (int i = 0; i < (int)kControllers; ++i) if (there(i)) {
    u32 hit = in[i].buttons & ~g_was[i].buttons; bool used = hit || (far(in[i]) && !far(g_was[i])); if (!used || i == g_who[0]) continue;
    if (can_join && there(g_who[0]) && hit & PadInput::Start) { g_joined = true; g_who[1] = i; } else g_who[0] = i;
  }
  if (!there(g_who[0])) g_who[0] = other(g_two || g_joined ? g_who[1] : -1);
  if (!there(g_who[1]) || g_who[1] == g_who[0]) g_who[1] = other(g_who[0]);
  static int seen[3] = {-2, -2, -2}; int now[3] = {g_who[0], g_two || g_joined ? g_who[1] : -1, (int)on}; if (memcmp(seen, now, sizeof now)) host_log("controllers: %x there, player 1 has %d, player 2 has %d", on, now[0], now[1]); memcpy(seen, now, sizeof now);
  for (u32 i = 0; i < kControllers; ++i) g_was[i] = in[i];
}

void state(u32 who, u8* js) {
  Pad& g = g_pad[who]; PadInput p{}, in[kControllers]; assign(in, plat_pads(in)); if (g_who[who] >= 0 && (!who || g_two || g_joined)) p = in[g_who[who]];
  if (!who) overlay_pad(&p);
  memset(js, 0, kStateSize); bool live = live_battle();
  if (live) p.buttons &= ~(PadInput::Up | PadInput::Left | PadInput::Right);
  else {
    if (p.buttons & (PadInput::Left | PadInput::Right)) p.lx = p.buttons & PadInput::Left ? -1.f : 1.f;
    if (p.buttons & (PadInput::Up | PadInput::Down)) p.ly = p.buttons & PadInput::Up ? -1.f : 1.f;
  }
  g.rx = p.rx; g.ry = p.ry;
  float v[5] = {(p.lx + 1) / 2, (p.ly + 1) / 2, 0.5f + (p.lt - p.rt) / 2, (p.rx + 1) / 2, (p.ry + 1) / 2};
  for (int i = 0; i < 5; ++i) { i32 x = (i32)lround(g.range[i][0] + ((double)g.range[i][1] - g.range[i][0]) * std::clamp(v[i], 0.f, 1.f)); memcpy(js + kAxis[i].offset, &x, 4); }
  for (u32 i = 0; i < 10; ++i) js[kButton0 + i] = p.buttons >> i & 1 ? 0x80 : 0;
  js[kButton0 + 10] = p.lt > 0.35f ? 0x80 : 0; js[kButton0 + 11] = p.rt > 0.35f ? 0x80 : 0;
  bool u = p.buttons & PadInput::Up, d = p.buttons & PadInput::Down, l = p.buttons & PadInput::Left, r = p.buttons & PadInput::Right;
  u32 pov[4] = {u && r ? 4500u : d && r ? 13500u : d && l ? 22500u : u && l ? 31500u : u ? 0u : r ? 9000u : d ? 18000u : l ? 27000u : ~0u, ~0u, ~0u, ~0u}; memcpy(js + kPov, pov, 16);
}
void push(Pad& g, u32 o, u32 v) { if (g.queue.size() < 64) g.queue.push_back({o, v, now_ms(), ++g_seq}); }
void sample(u32 who) {                     // the game reads buttons and d-pad only as buffered events
  Pad& g = g_pad[who]; u8 js[kStateSize]; state(who, js); u32 pov; memcpy(&pov, js + kPov, 4);
  for (u32 i = 0; i < 12; ++i) if (js[kButton0 + i] != g.last[i]) push(g, kButton0 + i, g.last[i] = js[kButton0 + i]);
  if (pov == g.last_pov) return;
  g.last_pov = pov; push(g, kPov, ~0u); if (pov == ~0u) return;   // centre, then every held direction: the game ORs them
  if (pov == 31500 || pov <= 4500) push(g, kPov, 0);
  if (pov >= 4500 && pov <= 13500) push(g, kPov, 9000);
  if (pov >= 13500 && pov <= 22500) push(g, kPov, 18000);
  if (pov >= 22500 && pov <= 31500) push(g, kPov, 27000);
}
void device_info(u32 who, u32 p) {
  u32 n = rd<u32>(p); if (n < 580 || n > 4096) n = 580; memset(g_mem + p, 0, n); wr<u32>(p, n); memcpy(g_mem + p + 4, kInstance, 16); wr<u32>(p + 4, kInst + who); memcpy(g_mem + p + 20, kProduct, 16);
  wr<u32>(p + 36, kDevType); strcpy((char*)g_mem + p + 40, kName); strcpy((char*)g_mem + p + 300, kName); wr<u16>(p + 576, 1); wr<u16>(p + 578, 5);
}
bool object_info(u32 type, u32 p) {        // type = DIDFT_* | instance << 8
  u32 i = type >> 8 & 0xFFFF; u32 g[4] = {0, 0x11CFC9F3, 0x4544C7BF, 0x00005453}, ofs; std::string name;
  if (type & 3) { if (i > 4) return false; g[0] = kAxis[i].guid; ofs = kAxis[i].offset; name = kAxis[i].name; }
  else if (type & 0x10) { if (i) return false; g[0] = 0xA36D02F2; ofs = kPov; name = "Hat Switch"; }
  else { if (i > 11) return false; g[0] = 0xA36D02F0; ofs = kButton0 + i; name = "Button " + std::to_string(i); }
  memset(g_mem + p, 0, 316); wr<u32>(p, 316); memcpy(g_mem + p + 4, g, 16); wr<u32>(p + 20, ofs); wr<u32>(p + 24, type); if (type & 3) wr<u32>(p + 28, 0x100); strcpy((char*)g_mem + p + 32, name.c_str()); wr<u16>(p + 304, 1); return true;
}
int axis_of(u32 h) { u32 obj = rd<u32>(h + 8), how = rd<u32>(h + 12); for (int i = 0; i < 5; ++i) if ((how == 1 && obj == kAxis[i].offset) || (how == 2 && (obj & 0xFFFF00) == (u32)i << 8 && obj & 3)) return i; return -1; }

u32 get_property(Args a) {
  u32 h = a(2), id = a(1); int x = std::max(0, axis_of(h));
  Pad& g = pad(a);
  switch (id) {
    case 4: wr<i32>(h + 16, g.range[x][0]); wr<i32>(h + 20, g.range[x][1]); return 0;
    case 1: case 2: case 5: case 9: wr<u32>(h + 16, 0); return 0;
    case 6: case 7: wr<u32>(h + 16, 10000); return 0;
    case 13: case 14: for (u32 i = 0; i <= strlen(kName); ++i) wr<u16>(h + 16 + 2 * i, (u8)kName[i]); return 0;
    case 24: wr<u32>(h + 16, 0x028E045E); return 0;
  }
  return E_UNSUP;
}
u32 set_property(Args a) {
  if (a(1) != 4) return 0;
  std::lock_guard l(g_lock); int x = axis_of(a(2)); for (int i = 0; i < 5; ++i) if (x < 0 || x == i) { pad(a).range[i][0] = rd<i32>(a(2) + 16); pad(a).range[i][1] = rd<i32>(a(2) + 20); } return 0;
}
u32 get_state(Args a) { u8 js[kStateSize]; { std::lock_guard l(g_lock); state(player(a(0)), js); } memset(g_mem + a(2), 0, a(1)); memcpy(g_mem + a(2), js, std::min(a(1), kStateSize)); return 0; }
u32 get_data(Args a) {                     // size, data, count, flags
  std::lock_guard l(g_lock); sample(player(a(0))); auto& q = pad(a).queue; u32 size = a(1), out = a(2), n = std::min<u32>(rd<u32>(a(3)), (u32)q.size());
  if (out) for (u32 i = 0; i < n; ++i) { memset(g_mem + out + i * size, 0, size); memcpy(g_mem + out + i * size, &q[i], std::min(size, 16u)); }
  if (!(a(4) & 1)) q.erase(q.begin(), q.begin() + n);
  wr<u32>(a(3), n); return 0;
}
u32 enum_objects(Args a) {
  u32 cb = a(1), ref = a(2), f = a(3), p = guest_alloc(316); std::vector<u32> t;
  if (!f || f & 3) for (u32 i = 0; i < 5; ++i) t.push_back(2 | i << 8);
  if (!f || f & 12) for (u32 i = 0; i < 12; ++i) t.push_back(4 | i << 8);
  if (!f || f & 16) t.push_back(16);
  for (u32 x : t) { object_info(x, p); if (!guest_call(cb, {p, ref})) break; }
  guest_free(p); return 0;
}
u32 get_object(Args a) {
  u32 obj = a(2), how = a(3), type = 0; if (how == 2) type = obj;
  if (how == 1) { for (u32 i = 0; i < 5; ++i) if (obj == kAxis[i].offset) type = 2 | i << 8; if (obj >= kButton0 && obj < kButton0 + 12) type = 4 | (obj - kButton0) << 8; if (obj == kPov) type = 16; }
  return type && object_info(type, a(1)) ? 0 : E_NOITEM;
}
void rumble(u32 who, bool on) { Pad& g = g_pad[who]; float s = on ? std::clamp(g.magnitude * g.gain, 0.f, 1.f) : 0; pad_rumble(s, g.duration == ~0u ? ~0u : std::max(16u, g.duration / 1000), who); }
u32 effect_params(u32 who, u32 e, u32 flags) {
  if (!e) return E_ARG;
  Pad& g = g_pad[who];
  if (flags & 0x100 && rd<u32>(e + 48) && rd<u32>(e + 44) >= 4) g.magnitude = std::min(1.f, fabsf((float)rd<i32>(rd<u32>(e + 48))) / 10000.f);
  if (flags & 1) g.duration = rd<u32>(e + 8);
  if (flags & 4) g.gain = (float)rd<u32>(e + 16) / 10000.f;
  if (flags & 0x20000000) rumble(who, true);
  return 0;
}
u32 create_effect(Args a) { u32 who = player(a(0)); if (a(2)) effect_params(who, a(2), 0x3FF); u32 o = guest_alloc(16); wr<u32>(o, vt_effect); wr<u32>(o + 12, who); wr<u32>(a(3), o); return 0; }
u32 enum_effects(Args a) {
  static const u32 cf[4] = {0x13541C20, 0x11D08E33, 0xA000D09A, 0x356EA0C9}; if (a(3) && (a(3) & 0xFF) != 1) return 0;
  u32 p = guest_alloc(296); wr<u32>(p, 292); memcpy(g_mem + p + 4, cf, 16); wr<u32>(p + 20, 1); wr<u32>(p + 24, 0x3FF); wr<u32>(p + 28, 0x3FF); strcpy((char*)g_mem + p + 32, "Constant Force"); guest_call(a(1), {p, a(2)}); guest_free(p); return 0;
}
u32 caps(Args a) {
  u32 p = a(1), n = rd<u32>(p); if (n < 24 || n > 64) return E_ARG; u32 v[11] = {n, 0x101, kDevType, 5, 12, 1, 10000, 10000, 0, 0, 0}; memcpy(g_mem + p, v, std::min(n, 44u)); return 0;
}
void build() {
  if (vt_effect) return;
  vt_effect = com_vtable("DirectInputEffect", {{"QueryInterface", 3, nointerface}, {"AddRef", 1, one}, {"Release", 1, one}, {"Initialize", 4, ok}, {"GetEffectGuid", 2, ok}, {"GetParameters", 3, ok}, {"SetParameters", 3, [](Args a) -> u32 { return effect_params(player(a(0)), a(1), a(2)); }},
      {"Start", 3, [](Args a) -> u32 { rumble(player(a(0)), true); return 0; }}, {"Stop", 1, [](Args a) -> u32 { rumble(player(a(0)), false); return 0; }}, {"GetEffectStatus", 2, [](Args a) -> u32 { wr<u32>(a(1), 0); return 0; }}, {"Download", 1, ok}, {"Unload", 1, ok}, {"Escape", 2, unsupported}});
  u32 vt = com_vtable("DirectInputDevice8", {{"QueryInterface", 3, [](Args a) -> u32 { wr<u32>(a(2), a(0)); return 0; }}, {"AddRef", 1, one}, {"Release", 1, one}, {"GetCapabilities", 2, caps}, {"EnumObjects", 4, enum_objects}, {"GetProperty", 3, get_property}, {"SetProperty", 3, set_property}, {"Acquire", 1, ok}, {"Unacquire", 1, ok},
      {"GetDeviceState", 3, get_state}, {"GetDeviceData", 5, get_data}, {"SetDataFormat", 2, ok}, {"SetEventNotification", 2, ok}, {"SetCooperativeLevel", 3, ok}, {"GetObjectInfo", 4, get_object}, {"GetDeviceInfo", 2, [](Args a) -> u32 { device_info(player(a(0)), a(1)); return 0; }}, {"RunControlPanel", 3, ok}, {"Initialize", 4, ok},
      {"CreateEffect", 5, create_effect}, {"EnumEffects", 4, enum_effects}, {"GetEffectInfo", 3, unsupported}, {"GetForceFeedbackState", 2, [](Args a) -> u32 { wr<u32>(a(1), 0x50); return 0; }}, {"SendForceFeedbackCommand", 2, [](Args a) -> u32 { if (a(1) <= 2) rumble(player(a(0)), false); return 0; }}, {"EnumCreatedEffectObjects", 4, ok},
      {"Escape", 2, unsupported}, {"Poll", 1, one}, {"SendDeviceData", 5, unsupported}, {"EnumEffectsInFile", 5, unsupported}, {"WriteEffectToFile", 5, unsupported}, {"BuildActionMap", 4, unsupported}, {"SetActionMap", 4, unsupported}, {"GetImageInfo", 2, unsupported}});
  for (u32 i = 0; i < kPads; ++i) { u32 d = g_pad[i].dev = guest_alloc(16); wr<u32>(d, vt); wr<u32>(d + 12, i); }
  vt_idle = guest_alloc(128); memcpy(g_mem + vt_idle, g_mem + vt, 128);
  auto set = [](u32 slot, const char* n, HostFn f, u32 k) { wr<u32>(vt_idle + 4 * slot, host_register(n, f, k)); };
  set(3, "IdleDevice::GetCapabilities", unsupported, 2); set(4, "IdleDevice::EnumObjects", ok, 4); set(5, "IdleDevice::GetProperty", unsupported, 3); set(6, "IdleDevice::SetProperty", ok, 3);
  set(9, "IdleDevice::GetDeviceState", [](Args a) -> u32 { memset(g_mem + a(2), 0, a(1)); return 0; }, 3); set(10, "IdleDevice::GetDeviceData", [](Args a) -> u32 { wr<u32>(a(3), 0); return 0; }, 5);
  set(14, "IdleDevice::GetObjectInfo", unsupported, 4); set(15, "IdleDevice::GetDeviceInfo", unsupported, 2); set(18, "IdleDevice::CreateEffect", unsupported, 5);
}
u32 enum_devices(Args a) {                 // class or type, callback, context, flags
  u32 t = a(1); if (t && t != 4 && t != 0x15) return 0;
  u32 p = guest_alloc(580); for (u32 i = 0; i < kPads; ++i) { wr<u32>(p, 580); device_info(i, p); if (!guest_call(a(2), {p, a(3)})) break; } guest_free(p); return 0;
}
u32 create_device(Args a) {
  if ((rd<u32>(a(1)) | 1) == 0x6F1D2B61) {  // keyboard and mouse: present, nothing pressed. Without them the game never looks for a pad.
    static u32 idle; if (!idle) { idle = guest_alloc(16); wr<u32>(idle, vt_idle); }
    wr<u32>(a(2), idle); return 0;
  }
  u32 who = rd<u32>(a(1)) - kInst; if (who >= kPads || memcmp(g_mem + a(1) + 4, kInstance + 1, 12)) who = memcmp(g_mem + a(1), kProduct, 16) ? kPads : 0;
  if (who == kPads) { wr<u32>(a(2), 0); host_log("dinput: device %08x refused", rd<u32>(a(1))); return E_NODEV; }
  host_log("dinput: pad %u created", who + 1); wr<u32>(a(2), g_pad[who].dev); return 0;
}
}  // namespace
u32 pad_players() { return g_two || g_joined ? 2 : 1; }
void pad_rumble(float s, u32 ms, u32 who) { if (g_who[who] >= 0) plat_rumble(s, ms, (u32)g_who[who]); }
void pad_right_stick(u32 who, float* x, float* y) { std::lock_guard l(g_lock); *x = g_pad[who].rx; *y = g_pad[who].ry; }
API(DirectInput8Create, 5) {
  static u32 obj; build();
  if (!obj) {
    u32 vt = com_vtable("DirectInput8", {{"QueryInterface", 3, nointerface}, {"AddRef", 1, one}, {"Release", 1, one}, {"CreateDevice", 4, create_device}, {"EnumDevices", 5, enum_devices}, {"GetDeviceStatus", 2, ok}, {"RunControlPanel", 3, ok}, {"Initialize", 3, ok}, {"FindDevice", 4, unsupported}, {"EnumDevicesBySemantics", 6, ok}, {"ConfigureDevices", 5, unsupported}});
    obj = guest_alloc(16); wr<u32>(obj, vt);
  }
  wr<u32>(a(3), obj); return 0;
}
