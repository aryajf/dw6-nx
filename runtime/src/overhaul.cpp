// The program features of the DW6 Overhaul mod (added officers, PS2 maps and battles, outfits, horses, music menu, ...). They are a small
// x86 module (runtime/mod/, tools/mod/) that was translated together with the game. Here it is loaded, linked to the functions below and
// started. Its changes to the game's code are already part of the translation: running it only repeats them in memory, which is compared
// with what the translator saw (g_patch_hash). On the PC, DW6_SNAP=<file> writes down what the translator has to know.
#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir(p, 0777)
#endif
#include "mods.h"
#include "overlay.h"

extern "C" { extern const u8 g_module[]; }
extern const u32 g_module_size, g_patch_hash; struct ModSlot { u32 at, value; }; extern const ModSlot g_module_slots[]; extern const u32 g_module_slot_count;

namespace {
constexpr u32 kModule = 0x00C00000, kText0 = 0x401000, kText1 = 0x6E3000;
u32 g_init = 0, g_frame = 0, g_settings = 0, g_repeat = 0, g_glow = 0, g_hash = 2166136261u; bool g_started = false; FILE* g_snap = nullptr;
struct Open { FILE* f; u32 size; }; std::map<u32, Open> g_open; u32 g_next = 1; std::mutex g_files; std::recursive_mutex g_locks[64];
std::string wide(u32 p) {                   // UTF-16 to UTF-8
  std::string s; for (u32 c; (c = rd<u16>(p)); p += 2) { if (c < 0x80) s += (char)c; else if (c < 0x800) { s += (char)(0xC0 | c >> 6); s += (char)(0x80 | (c & 63)); } else { s += (char)(0xE0 | c >> 12); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); } } return s;
}
void mix(const u8* p, u32 n) { for (; n; --n) g_hash = (g_hash ^ *p++) * 16777619u; }
void note(const char* kind, u32 a, u32 b, u32 c, const u8* data, u32 n) { if (!g_snap) return; fprintf(g_snap, "%s %x %x %x ", kind, a, b, c); for (u32 i = 0; i < n; ++i) fprintf(g_snap, "%02x", data[i]); fputc('\n', g_snap); }
}  // namespace

// ---- what the module calls
API(ModPatch, 3) {
  u32 at = a(0), n = a(2); const u8* from = g_mem + a(1);
  if (at == 0x51F9E3 || at == 0x51E2A7) {}  // numbers that the translated code reads here (LIVE in emit.py)
  else if (at + n > kText0 && at < kText1) { // code
    if (!g_started) { mix((const u8*)&at, 4); mix(from, n); note("patch", at, 0, 0, from, n); }
    else if (memcmp(g_mem + at, from, n)) { static u32 told = 0; if (told++ < 40) host_log("overhaul: the code at %x was to be changed while the game runs (%u bytes)", at, n); }
  }
  memmove(g_mem + at, from, n); return 0;
}
API(ModDetour, 4) {
  u32 v[3] = {a(0), a(1), a(2)}; mix((const u8*)v, 12); note("detour", v[0], v[1], v[2], nullptr, 0); if (g_started) host_log("overhaul: late hook at %x", v[0]);
  g_mem[v[0]] = 0xE9; wr<u32>(v[0] + 1, v[1] - v[0] - 5); return 0;
}
API(ModLog, 1) { host_log("overhaul: %s", (const char*)g_mem + a(0)); return 0; }
API(ModToast, 1) { std::string s = guest_str(a(0)); host_log("overhaul: message: %s", s.c_str()); overlay_message(s); return 0; }
API(ModFail, 1) { guest_trap(a.c, rd<u32>(a.sp - 4), guest_str(a(0)).c_str()); return 0; }
API(ModSetting, 2) { return (u32)config_int(guest_str(a(0)).c_str()); }
API(ModAlloc, 1) { u32 p = guest_alloc(a(0), 16, false); if (!p) guest_trap(a.c, rd<u32>(a.sp - 4), "overhaul: out of memory"); return p; }
API(ModFree, 1) { guest_free(a(0)); return 0; }
API(ModLock, 1) { g_locks[a(0) >> 2 & 63].lock(); return 0; }
API(ModUnlock, 1) { g_locks[a(0) >> 2 & 63].unlock(); return 0; }
API(ModFormat, 5) {                         // vsnprintf, vswprintf: (out, room, format, arguments, wide)
  u32 out = a(0), room = a(1), f = a(2), va = a(3); bool w = a(4); std::string s; auto ch = [&](u32 i) { return w ? rd<u16>(f + 2 * i) : (u32)rd<u8>(f + i); };
  for (u32 i = 0; u32 c = ch(i); ++i) {
    if (c != '%') { s += (char)c; continue; }
    std::string spec = "%"; u32 longs = 0; bool wide_arg = w; for (++i; (c = ch(i)) && strchr("-+ #0123456789.*lhzIL", (int)c); ++i) {
      if (c == '*') { spec += std::to_string((i32)rd<u32>(va)); va += 4; } else if (c == 'l') { ++longs; wide_arg = true; } else if (c == 'h') wide_arg = false; else if (c == 'I') { if (ch(i + 1) == '6') longs = 2, i += 2; } else if (c != 'z' && c != 'L') spec += (char)c; }
    if (!c) break;
    char t[512]; t[0] = 0;
    if (c == '%') s += '%';
    else if (strchr("diuxXoc", (int)c)) { if (longs >= 2) { spec += "ll"; spec += (char)c; snprintf(t, sizeof t, spec.c_str(), rd<u64>(va)); va += 8; } else { spec += (char)c; snprintf(t, sizeof t, spec.c_str(), rd<u32>(va)); va += 4; } s += t; }
    else if (strchr("fgeGE", (int)c)) { spec += (char)c; snprintf(t, sizeof t, spec.c_str(), rd<double>(va)); va += 8; s += t; }
    else if (c == 'p') { snprintf(t, sizeof t, "%08X", rd<u32>(va)); va += 4; s += t; }
    else if (c == 's' || c == 'S') { u32 p = rd<u32>(va); va += 4; std::string v = !p ? "(null)" : wide_arg != (c == 'S') ? wide(p) : ""; if (p && wide_arg == (c == 'S')) { size_t dot = spec.find('.'); u32 most = dot == std::string::npos ? ~0u : (u32)atoi(spec.c_str() + dot + 1); while (v.size() < most && rd<u8>(p)) v += (char)rd<u8>(p++); }
      spec += 's'; if (v.size() < 400) { snprintf(t, sizeof t, spec.c_str(), v.c_str()); s += t; } else s += v; }
    else { host_log("overhaul: format %%%c", (int)c); break; }
  }
  if (room) { u32 n = std::min((u32)s.size(), room - 1); if (w) { for (u32 i = 0; i < n; ++i) wr<u16>(out + 2 * i, (u8)s[i]); wr<u16>(out + 2 * n, 0); } else { memcpy(g_mem + out, s.data(), n); wr<u8>(out + n, 0); } }
  return (u32)s.size();
}
API(ModOpen, 1) { std::string p = file_path(wide(a(0))); FILE* f = fopen(p.c_str(), "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); long n = ftell(f); if (n < 0) { fclose(f); return 0; } std::lock_guard l(g_files); g_open[g_next] = {f, (u32)n}; return g_next++; }
API(ModSize, 1) { std::lock_guard l(g_files); return g_open[a(0)].size; }
API(ModRead, 4) { FILE* f; { std::lock_guard l(g_files); auto i = g_open.find(a(0)); if (i == g_open.end()) return 0; f = i->second.f; } if ((u32)ftell(f) != a(1)) fseek(f, (long)a(1), SEEK_SET); return (u32)fread(g_mem + a(2), 1, a(3), f); }
API(ModClose, 1) { std::lock_guard l(g_files); auto i = g_open.find(a(0)); if (i != g_open.end()) { fclose(i->second.f); g_open.erase(i); } return 0; }
API(ModVirtual, 1) { return (u32)mods_virtual(file_path(wide(a(0)))); }
API(ModVirtualRange, 3) { u32 at, n; if (!mods_virtual_range((int)a(0), &at, &n)) return 0; if (a(1)) wr<u32>(a(1), at); if (a(2)) wr<u32>(a(2), n); return 1; }
API(ModVirtualPlaced, 0) { return mods_placed(); }
API(ModWhenOpened, 1) { mods_when_opened(a(0)); return 0; }

// ---- the wide versions of a few system functions
namespace {
u32 narrow_call(Args a, const char* api, u32 n) {   // the same call with the path at argument 0 in the form the A function takes
  static thread_local u32 buf = 0; if (!buf) buf = guest_alloc(1024); std::string s = wide(a(0)); if (s.size() > 1000) return 0xFFFFFFFF; memcpy(g_mem + buf, s.c_str(), s.size() + 1);
  Cpu* c = a.c; u32 sp = c->esp, k = 0; c->esp -= 4 * n; for (u32 i = 0; i < n; ++i) wr<u32>(c->esp + 4 * k++, i ? a(i) : buf); c->esp -= 4; wr<u32>(c->esp, 0xDEAD0000); guest_dispatch(c, host_lookup(api)); c->esp = sp; return c->eax;
}
}
API(CreateFileW, 7) {
  if (a(1) & 0x40000000) { std::string p = file_path(wide(a(0))); for (size_t k = plat_write_root().size(); (k = p.find('/', k)) != std::string::npos; ++k) make_dir(p.substr(0, k).c_str()); }   // the game makes its folder with the first save only
  return narrow_call(a, "CreateFileA", 7); }
API(GetFileAttributesW, 1) { return narrow_call(a, "GetFileAttributesA", 1); }
API(GetFileAttributesExW, 3) { struct stat s; if (stat(file_path(wide(a(0))).c_str(), &s)) { cur_thread()->last_error = 2; return 0; } memset(g_mem + a(2), 0, 36); wr<u32>(a(2), S_ISDIR(s.st_mode) ? 0x10 : 0x80); u64 t = (u64)s.st_mtime * 10000000 + 116444736000000000ull; for (u32 i = 0; i < 3; ++i) wr<u64>(a(2) + 4 + 8 * i, t); wr<u32>(a(2) + 32, (u32)s.st_size); return 1; }
API(MoveFileExW, 3) { std::string p = file_path(wide(a(0))), q = file_path(wide(a(1))); if (a(2) & 1) remove(q.c_str()); if (rename(p.c_str(), q.c_str())) { host_log("overhaul: cannot rename %s", p.c_str()); cur_thread()->last_error = 5; return 0; } return 1; }
API(SHGetFolderPathW, 5) { const char* s = "C:\\SAVE"; for (u32 i = 0; i <= 7; ++i) wr<u16>(a(4) + 2 * i, (u16)s[i]); return 0; }
API(GetPrivateProfileIntW, 4) { return a(2); }
bool weapon_set_there(const WeaponSet& w) { struct stat s; return !stat((plat_root() + "mods/movesets/" + (w.key + 4) + "/" + w.set + "/set.ini").c_str(), &s); }
API(GetPrivateProfileSectionW, 4) {          // [Movesets]: officer=set for each weapon set that is on
  std::string s; for (auto& k : kWeaponSets) if (config_int(k.key) && weapon_set_there(k)) (s += std::string(k.key + 4) + "=" + k.set) += '\0'; if (s.empty()) s += '\0'; s += '\0'; if (s.size() > a(2)) return 0;
  for (u32 i = 0; i < s.size(); ++i) wr<u16>(a(1) + 2 * i, (u8)s[i]); return (u32)s.size() - 1; }
API(GetTickCount64, 0) { u64 t = plat_ticks() * 1000 / plat_tick_rate(); a.c->edx = (u32)(t >> 32); return (u32)t; }
API(IsBadStringPtrA, 2) { return a(0) < 0x10000 || a(0) >= kGuestSize - 0x1000; }
API(FlushInstructionCache, 3) { return 1; }

// ---- start
bool overhaul_start() {                     // on the game's main thread, before the game's own start code
  auto u = [](u32 o) { u32 v; memcpy(&v, g_module + o, 4); return v; };
  if (!g_module_size) return true;
  u32 pe = u(0x3C), n = u(pe + 6) & 0xFFFF, sec = pe + 24 + (u(pe + 20) & 0xFFFF); if (u(pe + 24 + 28) != kModule) { host_log("overhaul: the module lies elsewhere"); return false; }
  memcpy(g_mem + kModule, g_module, 0x400);
  for (u32 i = 0; i < n; ++i, sec += 40) memcpy(g_mem + kModule + u(sec + 12), g_module + u(sec + 20), std::min(u(sec + 8), u(sec + 16)));
  for (u32 im = kModule + u(pe + 24 + 104); rd<u32>(im + 12); im += 20) for (u32 k = 0, t; (t = rd<u32>(kModule + rd<u32>(im) + k)); k += 4) {
    std::string name = guest_str(kModule + t + 2); u32 h = host_lookup(name.c_str()); if (!h) { h = host_register(name.c_str(), nullptr, 0); host_log("overhaul: import not implemented: %s", name.c_str()); }
    wr<u32>(kModule + rd<u32>(im + 16) + k, h);
  }
  u32 ex = kModule + u(pe + 24 + 96), names = kModule + rd<u32>(ex + 32), ords = kModule + rd<u32>(ex + 36), addr = kModule + rd<u32>(ex + 28);
  for (u32 i = 0; i < rd<u32>(ex + 24); ++i) { std::string s = guest_str(kModule + rd<u32>(names + 4 * i)); u32 at = kModule + rd<u32>(addr + 4 * rd<u16>(ords + 2 * i)); if (s == "OvlInit") g_init = at; if (s == "OvlFrame") g_frame = at; if (s == "OvlSettings") g_settings = at; if (s == "OvlRepeat") g_repeat = at; if (s == "OvlGlow") g_glow = at; }
  if (const char* e = getenv("DW6_SNAP")) g_snap = fopen(e, "w");
  u64 t = plat_ticks(); guest_call(g_init, {}); g_started = true; host_log("overhaul: started in %llu ms, code %08x", (unsigned long long)((plat_ticks() - t) * 1000 / plat_tick_rate()), g_hash);
  if (g_glow) g_glow = guest_call(g_glow, {});
  if (g_snap) { note("module", kModule, 0, 0, g_mem + kModule, u(pe + 24 + 56)); fprintf(g_snap, "hash %x 0 0 \n", g_hash); fclose(g_snap); host_log("overhaul: snapshot written"); plat_exit(0); }
  if (g_hash != g_patch_hash) { host_log("overhaul: the folder mods does not have the files this program was made for (code %08x, expected %08x)", g_hash, g_patch_hash); return false; }
  return true;
}
void overhaul_repeat(u32 dev, u32 type, i32 base, u32 min, u32 num, u32 start, u32 count) {   // after each draw of the game
  if (g_glow && (i32)rd<u32>(g_glow) >= 0) guest_call(g_repeat, {dev, type, (u32)base, min, num, start, count});
}
void overhaul_frame() {
  static u32 seen = 0; if (u32 r = config_revision(); g_settings && r != seen) { seen = r; guest_call(g_settings, {}); }
  if (g_frame) guest_call(g_frame, {});
  static u32 n = 0; if (n++ % 600 == 0) for (u32 i = 0; i < g_module_slot_count; ++i) if (auto& s = g_module_slots[i]; rd<u32>(s.at) != s.value) { static u32 told = 0; if (told++ < 40) host_log("overhaul: the pointer at %x is %x now, translated as %x", s.at, rd<u32>(s.at), s.value); }
}
