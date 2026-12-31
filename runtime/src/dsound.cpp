// DirectSound 8 over a small software mixer (48 kHz stereo). The platform layer pulls mixed audio.
#include "host.h"
#include "launcher.h"
#include <algorithm>
#include <mutex>

u32 com_vtable(const char* itf, std::initializer_list<ComMethod> m) {
  u32 t = guest_alloc((u32)m.size() * 4), i = 0;
  for (auto& e : m) wr<u32>(t + 4 * i++, host_register((std::string(itf) + "::" + e.name).c_str(), e.fn, e.nargs));
  return t;
}

namespace {
constexpr u32 INVALID = 0x80070057, NOINTERFACE = 0x80004002;
struct Voice {                             // one IDirectSoundBuffer8
  u32 guest = 0, itf3d = 0, notify = 0, mem = 0, size = 0, flags = 0; bool shared = false, playing = false, loop = false, primary = false;
  u32 channels = 2, rate = 44100, bits = 16, align = 4, freq = 44100; i32 volume = 0, pan = 0; double pos = 0;
  u32 serial = 0;                          // changes when the game starts, stops or moves the voice
  float p[3] = {}, min_d = 1, max_d = 1e9f; u32 mode = 0; std::vector<std::pair<u32, u32>> events;
};
std::mutex g_m; u32 g_serial = 0; std::vector<Voice*> g_voices; u32 vt_dev, vt_buf, vt_3d, vt_lis, vt_not, g_dev, g_lis;
struct { float p[3] = {}, front[3] = {0, 0, 1}, top[3] = {0, 1, 0}, dist = 1, rolloff = 1; } L;
u32 ok(Args) { return 0; }
u32 one(Args) { return 1; }
u32 object(u32 vt, u32 id) { u32 p = guest_alloc(16); wr<u32>(p, vt); wr<u32>(p + 4, 1); wr<u32>(p + 8, id); return p; }
Voice* V(Args a) { return g_voices[rd<u32>(a(0) + 8)]; }     // slots are never reused for another live buffer
bool iid(u32 p, u32 d1) { return rd<u32>(p) == d1; }

void format(Voice* v, u32 wfx) { if (!wfx) return; v->channels = rd<u16>(wfx + 2); v->rate = v->freq = rd<u32>(wfx + 4); v->align = rd<u16>(wfx + 12); v->bits = rd<u16>(wfx + 14); if (!v->align) v->align = std::max(1u, v->channels * v->bits / 8); }
u32 make(Voice* v) {
  std::lock_guard l(g_m); u32 id = (u32)g_voices.size();
  for (u32 i = 0; i < g_voices.size(); ++i) if (!g_voices[i]) { id = i; break; }
  if (id == g_voices.size()) g_voices.push_back(v); else g_voices[id] = v;
  v->guest = object(vt_buf, id); v->itf3d = object(vt_3d, id); v->notify = object(vt_not, id); return v->guest;
}
u32 buf_addref(Args a) { u32 g = V(a)->guest, n = rd<u32>(g + 4) + 1; wr<u32>(g + 4, n); return n; }
u32 buf_release(Args a) {
  std::lock_guard l(g_m); Voice* v = V(a); u32 n = rd<u32>(v->guest + 4) - 1; wr<u32>(v->guest + 4, n); if (n) return n;
  g_voices[rd<u32>(v->guest + 8)] = nullptr; bool used = false; for (auto* o : g_voices) if (o && o->mem == v->mem) used = true;
  if (!used) guest_free(v->mem);
  guest_free(v->guest); guest_free(v->itf3d); guest_free(v->notify); delete v; return 0;
}
u32 buf_query(Args a) {
  Voice* v = V(a); u32 g = a(1), out = 0;
  if (iid(g, 0x279AFA86)) out = v->itf3d; else if (iid(g, 0x279AFA84)) out = g_lis; else if (iid(g, 0xB0210783)) out = v->notify; else if (iid(g, 0x279AFA85) || iid(g, 0x6825A449) || iid(g, 0)) out = v->guest;
  wr<u32>(a(2), out); if (!out) return NOINTERFACE;
  if (out != g_lis) buf_addref(a);
  return 0;
}
void note(const Voice* v) {                // DW6_SNDLOG=1: every sound that starts, with its loudest sample
  int top = 0; if (v->bits == 16 && v->mem) for (u32 i = 0; i + 1 < v->size; i += 2) top = std::max(top, std::abs((int)rd<i16>(v->mem + i)));
  host_log("sound: slot %u, %u bytes, %u Hz, %u ch, volume %d, pan %d, 3d %u, loop %d, peak %d", rd<u32>(v->guest + 8), v->size, v->freq, v->channels, v->volume, v->pan, v->flags >> 4 & 1, v->loop, top); stack_dump(cur_thread());
}
void vec(float* d, Args a, u32 i) { d[0] = a.f(i); d[1] = a.f(i + 1); d[2] = a.f(i + 2); }

void build() {
  if (vt_buf) return;
  vt_buf = com_vtable("DSBuffer", {{"QueryInterface", 3, buf_query}, {"AddRef", 1, buf_addref}, {"Release", 1, buf_release},
    {"GetCaps", 2, [](Args a) -> u32 { Voice* v = V(a); wr<u32>(a(1) + 4, v->flags); wr<u32>(a(1) + 8, v->size); wr<u64>(a(1) + 12, 0); return 0; }},
    {"GetCurrentPosition", 3, [](Args a) -> u32 { std::lock_guard l(g_m); Voice* v = V(a); u32 p = (u32)v->pos * v->align; if (a(1)) wr<u32>(a(1), v->size ? p % v->size : 0); if (a(2)) wr<u32>(a(2), v->size ? (p + (v->playing ? v->rate / 100 * v->align : 0)) % v->size : 0); return 0; }},
    {"GetFormat", 4, [](Args a) -> u32 { Voice* v = V(a); if (a(1)) { u32 p = a(1); wr<u16>(p, 1); wr<u16>(p + 2, (u16)v->channels); wr<u32>(p + 4, v->rate); wr<u32>(p + 8, v->rate * v->align); wr<u16>(p + 12, (u16)v->align); wr<u16>(p + 14, (u16)v->bits); if (a(2) >= 18) wr<u16>(p + 16, 0); } if (a(3)) wr<u32>(a(3), 18); return 0; }},
    {"GetVolume", 2, [](Args a) -> u32 { wr<i32>(a(1), V(a)->volume); return 0; }}, {"GetPan", 2, [](Args a) -> u32 { wr<i32>(a(1), V(a)->pan); return 0; }}, {"GetFrequency", 2, [](Args a) -> u32 { wr<u32>(a(1), V(a)->freq); return 0; }},
    {"GetStatus", 2, [](Args a) -> u32 { std::lock_guard l(g_m); Voice* v = V(a); wr<u32>(a(1), v->playing ? v->loop ? 5 : 1 : 0); return 0; }}, {"Initialize", 3, ok},
    {"Lock", 8, [](Args a) -> u32 { std::lock_guard l(g_m); Voice* v = V(a); u32 off = a(1), n = a(2), f = a(7); if (f & 1) off = (u32)v->pos * v->align % std::max(1u, v->size); if (f & 2) n = v->size; if (!v->size || off >= v->size || n > v->size) return INVALID;
      u32 n1 = std::min(n, v->size - off); wr<u32>(a(3), v->mem + off); wr<u32>(a(4), n1); if (a(5)) wr<u32>(a(5), n > n1 ? v->mem : 0); if (a(6)) wr<u32>(a(6), n - n1); return 0; }},
    {"Play", 4, [](Args a) -> u32 { std::lock_guard l(g_m); Voice* v = V(a); if (!v->playing) v->serial = ++g_serial; v->playing = true; v->loop = a(3) & 1; if (static const bool say = getenv("DW6_SNDLOG"); say) note(v); return 0; }},
    {"SetCurrentPosition", 2, [](Args a) -> u32 { std::lock_guard l(g_m); Voice* v = V(a); v->pos = a(1) / v->align; v->serial = ++g_serial; return 0; }}, {"SetFormat", 2, [](Args a) -> u32 { std::lock_guard l(g_m); format(V(a), a(1)); return 0; }},
    {"SetVolume", 2, [](Args a) -> u32 { V(a)->volume = std::min((i32)a(1), 0); if (static const bool say = getenv("DW6_SNDLOG"); say && (i32)a(1) <= -10000 && !V(a)->loop) { host_log("sound: slot %u muted", rd<u32>(a(0) + 8)); stack_dump(cur_thread()); } return 0; }}, {"SetPan", 2, [](Args a) -> u32 { V(a)->pan = (i32)a(1); return 0; }}, {"SetFrequency", 2, [](Args a) -> u32 { Voice* v = V(a); v->freq = a(1) ? a(1) : v->rate; return 0; }},
    {"Stop", 1, [](Args a) -> u32 { std::lock_guard l(g_m); V(a)->playing = false; V(a)->serial = ++g_serial; return 0; }}, {"Unlock", 5, ok}, {"Restore", 1, ok}, {"SetFX", 4, [](Args) -> u32 { return INVALID; }}, {"AcquireResources", 4, ok}, {"GetObjectInPath", 5, [](Args) -> u32 { return NOINTERFACE; }}});
  vt_3d = com_vtable("DS3DBuffer", {{"QueryInterface", 3, buf_query}, {"AddRef", 1, buf_addref}, {"Release", 1, buf_release}, {"GetAllParameters", 2, ok}, {"GetConeAngles", 3, ok}, {"GetConeOrientation", 2, ok}, {"GetConeOutsideVolume", 2, ok},
    {"GetMaxDistance", 2, [](Args a) -> u32 { wr<float>(a(1), V(a)->max_d); return 0; }}, {"GetMinDistance", 2, [](Args a) -> u32 { wr<float>(a(1), V(a)->min_d); return 0; }}, {"GetMode", 2, [](Args a) -> u32 { wr<u32>(a(1), V(a)->mode); return 0; }}, {"GetPosition", 2, [](Args a) -> u32 { memcpy(g_mem + a(1), V(a)->p, 12); return 0; }}, {"GetVelocity", 2, ok},
    {"SetAllParameters", 3, [](Args a) -> u32 { Voice* v = V(a); u32 p = a(1); memcpy(v->p, g_mem + p + 4, 12); v->min_d = rd<float>(p + 52); v->max_d = rd<float>(p + 56); v->mode = rd<u32>(p + 60); return 0; }},
    {"SetConeAngles", 4, ok}, {"SetConeOrientation", 5, ok}, {"SetConeOutsideVolume", 3, ok}, {"SetMaxDistance", 3, [](Args a) -> u32 { V(a)->max_d = a.f(1); return 0; }}, {"SetMinDistance", 3, [](Args a) -> u32 { V(a)->min_d = a.f(1); return 0; }}, {"SetMode", 3, [](Args a) -> u32 { V(a)->mode = a(1); return 0; }},
    {"SetPosition", 5, [](Args a) -> u32 { vec(V(a)->p, a, 1); return 0; }}, {"SetVelocity", 5, ok}});
  vt_lis = com_vtable("DS3DListener", {{"QueryInterface", 3, [](Args a) -> u32 { wr<u32>(a(2), a(0)); return 0; }}, {"AddRef", 1, one}, {"Release", 1, one}, {"GetAllParameters", 2, ok}, {"GetDistanceFactor", 2, ok}, {"GetDopplerFactor", 2, ok}, {"GetOrientation", 3, ok}, {"GetPosition", 2, ok}, {"GetRolloffFactor", 2, ok}, {"GetVelocity", 2, ok},
    {"SetAllParameters", 3, [](Args a) -> u32 { u32 p = a(1); memcpy(L.p, g_mem + p + 4, 12); memcpy(L.front, g_mem + p + 28, 12); memcpy(L.top, g_mem + p + 40, 12); L.dist = rd<float>(p + 52); L.rolloff = rd<float>(p + 56); return 0; }},
    {"SetDistanceFactor", 3, [](Args a) -> u32 { L.dist = a.f(1); return 0; }}, {"SetDopplerFactor", 3, ok}, {"SetOrientation", 8, [](Args a) -> u32 { vec(L.front, a, 1); vec(L.top, a, 4); return 0; }}, {"SetPosition", 5, [](Args a) -> u32 { vec(L.p, a, 1); return 0; }}, {"SetRolloffFactor", 3, [](Args a) -> u32 { L.rolloff = a.f(1); return 0; }}, {"SetVelocity", 5, ok}, {"CommitDeferredSettings", 1, ok}});
  vt_not = com_vtable("DSNotify", {{"QueryInterface", 3, buf_query}, {"AddRef", 1, buf_addref}, {"Release", 1, buf_release}, {"SetNotificationPositions", 3, [](Args a) -> u32 { std::lock_guard l(g_m); Voice* v = V(a); v->events.clear(); for (u32 i = 0; i < a(1); ++i) v->events.push_back({rd<u32>(a(2) + 8 * i), rd<u32>(a(2) + 8 * i + 4)}); return 0; }}});
  g_lis = object(vt_lis, 0);
  vt_dev = com_vtable("DirectSound8", {{"QueryInterface", 3, [](Args a) -> u32 { wr<u32>(a(2), a(0)); return 0; }}, {"AddRef", 1, one}, {"Release", 1, one},
    {"CreateSoundBuffer", 4, [](Args a) -> u32 { u32 d = a(1); Voice* v = new Voice; v->flags = rd<u32>(d + 4); v->primary = v->flags & 1; v->size = rd<u32>(d + 8); format(v, rd<u32>(d + 16)); if (!v->primary && !(v->mem = guest_alloc(v->size))) { delete v; return 0x8007000E; } wr<u32>(a(2), make(v)); return 0; }},
    {"GetCaps", 2, [](Args a) -> u32 { u32 p = a(1), n = rd<u32>(p); memset(g_mem + p + 4, 0, n > 4 && n <= 96 ? n - 4 : 92); wr<u32>(p + 4, 0xF5F); wr<u32>(p + 8, 100); wr<u32>(p + 12, 200000); wr<u32>(p + 16, 1); return 0; }},
    {"DuplicateSoundBuffer", 3, [](Args a) -> u32 { Voice* s = g_voices[rd<u32>(a(1) + 8)]; Voice* v = new Voice(*s); v->playing = false; v->pos = 0; v->events.clear(); v->serial = 0; wr<u32>(a(2), make(v)); return 0; }},
    {"SetCooperativeLevel", 3, ok}, {"Compact", 1, ok}, {"GetSpeakerConfig", 2, [](Args a) -> u32 { wr<u32>(a(1), 4); return 0; }}, {"SetSpeakerConfig", 2, ok}, {"Initialize", 2, ok}, {"VerifyCertification", 2, [](Args a) -> u32 { wr<u32>(a(1), 0); return 0; }}});
  g_dev = object(vt_dev, 0); plat_audio_start(); host_log("dsound: mixer started");
}
void gains(const Voice* v, float* l, float* r) {
  float g = v->volume <= -10000 ? 0 : powf(10.0f, (float)v->volume / 2000.0f), pan = 0; *l = *r = g;
  if ((v->flags & 0x10) && v->mode != 2) {
    float d[3], n = 0, side[3]; for (int i = 0; i < 3; ++i) { d[i] = v->p[i] - (v->mode == 1 ? 0 : L.p[i]); n += d[i] * d[i]; } n = sqrtf(n);
    float m = std::max(v->min_d, 1e-4f), e = std::min(n, v->max_d); if (e > m) g *= m / (m + L.rolloff * (e - m));
    for (int i = 0; i < 3; ++i) side[i] = L.top[(i + 1) % 3] * L.front[(i + 2) % 3] - L.top[(i + 2) % 3] * L.front[(i + 1) % 3];
    if (n > 1e-4f) pan = std::clamp((d[0] * side[0] + d[1] * side[1] + d[2] * side[2]) / n, -1.0f, 1.0f) * std::min(1.0f, n / m);
    *l = g * sqrtf(std::clamp((1 - pan) * 0.5f, 0.05f, 1.0f)) * 1.414f; *r = g * sqrtf(std::clamp((1 + pan) * 0.5f, 0.05f, 1.0f)) * 1.414f;
  } else if (v->pan > 0) *l *= powf(10.0f, (float)-v->pan / 2000.0f); else if (v->pan < 0) *r *= powf(10.0f, (float)v->pan / 2000.0f);
}
}  // namespace

u32 dsound_create() { build(); return g_dev; }
API(DirectSoundCreate8, 3) { wr<u32>(a(1), dsound_create()); return 0; }

// The audio thread copies what it needs, mixes without the lock and writes the positions back: the game thread asks for them all the time.
struct Playing { Voice* v; u32 id, serial, mem, n, align, channels, bits; double pos, p0, step; float l, r; bool loop, end, wrapped; };
void mix_voice(Playing& p, float* acc, u32 frames) {
  u32 right = p.channels > 1 ? 1 : 0; const u8* m = g_mem + p.mem;
  auto run = [&](auto get) {
    for (u32 i = 0; i < frames; ++i) {
      if (p.pos >= p.n) { p.wrapped = true; if (!p.loop) { p.end = true; p.pos = 0; return; } p.pos = fmod(p.pos, p.n); }
      u32 k = (u32)p.pos, k2 = k + 1 < p.n ? k + 1 : p.loop ? 0 : k; float t = (float)(p.pos - k); const u8 *x = m + (size_t)k * p.align, *y = m + (size_t)k2 * p.align;
      float a = get(x, 0u), b = get(x, right); acc[2 * i] += (a + (get(y, 0u) - a) * t) * p.l; acc[2 * i + 1] += (b + (get(y, right) - b) * t) * p.r; p.pos += p.step;
    }
  };
  if (p.bits == 16) run([](const u8* q, u32 c) { i16 s; memcpy(&s, q + 2 * c, 2); return (float)s; }); else run([](const u8* q, u32 c) { return ((float)q[c] - 128) * 256; });
}
void audio_mix(i16* out, u32 frames) {
  static std::vector<float> acc; static std::vector<Playing> now; static std::vector<u32> fire; acc.assign(frames * 2, 0.0f); now.clear(); fire.clear();
  {
    std::lock_guard l(g_m);
    for (u32 i = 0; i < g_voices.size(); ++i) {
      Voice* v = g_voices[i]; if (!v || !v->playing || v->primary || !v->mem || v->size < v->align) continue;
      Playing p{v, i, v->serial, v->mem, v->size / v->align, v->align, v->channels, v->bits, v->pos, v->pos, v->freq / 48000.0, 0, 0, v->loop, false, false}; gains(v, &p.l, &p.r); now.push_back(p);
    }
  }
  for (Playing& p : now) mix_voice(p, acc.data(), frames);
  movie_mix(acc.data(), frames); launcher_mix(acc.data(), frames);
  {
    std::lock_guard l(g_m);
    for (Playing& p : now) {
      Voice* v = p.id < g_voices.size() ? g_voices[p.id] : nullptr; if (v != p.v || v->serial != p.serial) continue;   // released, stopped or moved meanwhile
      v->pos = p.pos; if (p.end) v->playing = false;
      u32 b0 = (u32)p.p0 * p.align, b1 = (u32)p.pos * p.align;
      for (auto& e : v->events) if (e.first == 0xFFFFFFFF ? !v->playing : p.wrapped ? e.first >= b0 || e.first < b1 : e.first >= b0 && e.first < b1) fire.push_back(e.second);
    }
  }
  for (u32 h : fire) signal_event(h);
  for (u32 i = 0; i < frames * 2; ++i) out[i] = (i16)std::clamp(acc[i], -32768.0f, 32767.0f);
}

// The game loads this one by name: the default device, then one named device.
API(DirectSoundEnumerateA, 2) {
  static u32 guid, desc, mod;
  if (!guid) { guid = guest_alloc(16); wr<u64>(guid, 0x11D0D1105B3C2D01ull); wr<u64>(guid + 8, 0x4E58312D36574400ull); desc = guest_alloc(32); strcpy((char*)g_mem + desc, "Switch audio"); mod = guest_alloc(16); strcpy((char*)g_mem + mod, "dsound"); }
  if (guest_call(a(0), {0, desc, mod, a(1)})) guest_call(a(0), {guid, desc, mod, a(1)});
  return 0;
}
// The default-device ids map to our only device.
API(GetDeviceID, 2) { if (!a(0) || !a(1)) return INVALID; wr<u64>(a(1), 0x11D0D1105B3C2D01ull); wr<u64>(a(1) + 8, 0x4E58312D36574400ull); return 0; }

// dsound.dll's private class: the game reads the device description through IKsPropertySet.
static u32 props_get(Args a) {             // (this, set, id, instance, instance size, data, data size, returned)
  constexpr u32 kSize = 40; if (a(7)) wr<u32>(a(7), kSize);
  if (!a(5) || a(6) < kSize) return 0;
  static u32 text; if (!text) { text = guest_alloc(32); strcpy((char*)g_mem + text, "Switch audio"); }
  u32 p = a(5); wr<u32>(p, 2); wr<u32>(p + 4, 0);                      // WDM driver, render
  wr<u64>(p + 8, 0x11D0D1105B3C2D01ull); wr<u64>(p + 16, 0x4E58312D36574400ull);
  wr<u32>(p + 24, text); wr<u32>(p + 28, text); wr<u32>(p + 32, text); wr<u32>(p + 36, 0); return 0;
}
API(DllGetClassObject, 3) {
  static u32 factory, props;
  if (!factory) {
    Method3 unk = {{"QueryInterface", 3, [](Args b) -> u32 { wr<u32>(b(2), b(0)); return 0; }}, {"AddRef", 1, one}, {"Release", 1, one}};
    props = object(com_vtable("DSProps", {unk[0], unk[1], unk[2], {"Get", 8, props_get}, {"Set", 7, [](Args) -> u32 { return 0x80070490; }}, {"QuerySupport", 4, [](Args b) -> u32 { wr<u32>(b(3), 1); return 0; }}}), 0);
    factory = object(com_vtable("DSFactory", {unk[0], unk[1], unk[2], {"CreateInstance", 4, [](Args b) -> u32 { wr<u32>(b(3), props); return 0; }}, {"LockServer", 2, ok}}), 0);
  }
  wr<u32>(a(2), factory); return 0;
}
