// Files of the DW6 Overhaul mod: mods/<path> replaces the entry <path> of LINKDATA_UK.BIN. The game reads the archive through
// CreateFile, SetFilePointer and ReadFile, so as in the mod the entry table is rewritten when the archive is first opened and
// reads of a replaced range come from the loose file. Files that do not fit in the old place lie, for the game, behind the end.
// The folders below belong to features of the mod's program code and are left alone until that code is translated too.
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>
#include "mods.h"

namespace {
constexpr u32 kTable = 0x775808 + 0x240, kNames = 0x750C20, kCount = 1572, kAlign = 0x800; constexpr u64 kLimit = 0xFFFFF800;   // the game keeps offsets in 32 bits
struct Loose { u32 index; u64 start; u32 size; std::string path; }; constexpr u32 kVirtual = 0x80000000;   // index of a virtual file: kVirtual + id
std::vector<Loose> g_loose; struct Range { u32 at = 0, size = 0; }; std::vector<Range> g_range; std::vector<u32> g_calls; u64 g_end = 0; std::mutex g_once;
u64 up(u64 v) { return (v + kAlign - 1) & ~(u64)(kAlign - 1); }
std::string key(std::string s) { for (char& ch : s) ch = ch == '\\' ? '/' : (char)tolower(ch); return s; }

void scan(const std::string& dir, const std::string& rel, const std::map<std::string, u32>& names) {
  DIR* d = opendir(dir.c_str()); if (!d) return;
  while (dirent* e = readdir(d)) {
    std::string n = e->d_name, r = key(rel + n), p = dir + n; if (n[0] == '.') continue;
    if (const char* skip = getenv("DW6_MODSKIP")) if (strstr((std::string(",") + skip + ",").c_str(), ("," + r + ",").c_str())) continue;     // for finding the file that breaks something: DW6_MODSKIP=effect,ui/camp_e.lzp
    struct stat s; if (stat(p.c_str(), &s)) continue;
    if (S_ISDIR(s.st_mode)) {
      static const char* own[] = {"movie", "ps2", "guests", "movesets", "mythic", "outfits", "textures", "renbu_aura", "bgm", "horses", "tests", "sound/voice_jp", "sound/se_jp"};
      if (std::none_of(std::begin(own), std::end(own), [&](const char* o) { return r == o; })) scan(p + "/", r + "/", names);
    } else if (auto it = names.find(r); it != names.end() && s.st_size > 0 && s.st_size < 0x40000000) g_loose.push_back({it->second, 0, (u32)s.st_size, p});
    else host_log("mods: %s is not a file of the archive", r.c_str());
  }
  closedir(d);
}
}  // namespace

bool mods_archive(const std::string& name) { std::string k = key(name); constexpr char n[] = "linkdata_uk.bin"; size_t l = sizeof n - 1; return k.size() >= l && !k.compare(k.size() - l, l, n); }
u64 mods_open(u64 real) {                   // the archive was opened; returns its size for the game
  std::unique_lock l(g_once); if (g_end) return g_end;
  if (!config_int("mods") && g_loose.empty()) return g_end = real;
  std::map<std::string, u32> names; for (u32 i = 0; i < kCount; ++i) if (u32 p = rd<u32>(kNames + 4 * i)) names.emplace(key(guest_str(p)), i);
  if (config_int("mods")) { scan(plat_root() + "mods/", "", names); }
  std::sort(g_loose.begin(), g_loose.end(), [](const Loose& a, const Loose& b) { return a.index < b.index; });
  u64 at = up(real), end = at; std::vector<Loose> placed;
  for (int pass = 0; pass < 2; ++pass) for (auto& o : g_loose) { if (o.start) continue;      // first the last entry of the archive, which can grow where it is
    if (o.index >= kVirtual) { if (!pass) continue; if (at + up(o.size) > kLimit) { host_log("mods: no room for %s", o.path.c_str()); continue; } o.start = at; at += up(o.size); g_range[o.index - kVirtual] = {(u32)o.start, o.size}; placed.push_back(o); continue; }
    u32 e = kTable + 0x14 * o.index, size = rd<u32>(e), off = rd<u32>(e + 4), z = rd<u32>(e + 8); u64 room = up(z ? z : size); bool fits = o.size <= room, last = !fits && up((u64)off + room) >= end && up((u64)off + o.size) <= kLimit;
    if (last != (pass == 0)) continue;
    if (fits || last) { o.start = off; if (last) at = std::max(at, up((u64)off + o.size)); } else { if (at + up(o.size) > kLimit) { host_log("mods: no room for %s", o.path.c_str()); continue; } o.start = at; at += up(o.size); }
    wr<u32>(e, o.size); wr<u32>(e + 4, (u32)o.start); wr<u32>(e + 8, 0); wr<u32>(e + 12, 0); placed.push_back(o);     // stored without compression
  }
  std::sort(placed.begin(), placed.end(), [](const Loose& a, const Loose& b) { return a.start < b.start; }); g_loose = placed; g_end = std::max(at, real);
  host_log("mods: %u files of the archive replaced, %u added", (u32)(g_loose.size() - g_range.size()), (u32)g_range.size()); l.unlock(); for (u32 fn : g_calls) guest_call(fn, {}); return g_end;
}
int mods_virtual(const std::string& path) {
  struct stat s; if (g_end || stat(path.c_str(), &s) || s.st_size <= 0 || s.st_size > 0x40000000) { host_log("mods: cannot add %s", path.c_str()); return -1; }
  g_loose.push_back({kVirtual + (u32)g_range.size(), 0, (u32)s.st_size, path}); g_range.push_back({}); return (int)g_range.size() - 1;
}
bool mods_virtual_range(int id, u32* at, u32* size) { if (id < 0 || (size_t)id >= g_range.size() || !g_range[(size_t)id].size) return false; *at = g_range[(size_t)id].at; *size = g_range[(size_t)id].size; return true; }
bool mods_placed() { return g_end != 0; }
void mods_when_opened(u32 fn) { g_calls.push_back(fn); }
bool mods_read(ModFile& f, u64 at, u8* to, u32 n) {   // false: not a replaced range
  auto it = std::upper_bound(g_loose.begin(), g_loose.end(), at, [](u64 v, const Loose& o) { return v < o.start; }); if (it == g_loose.begin()) return false;
  --it; if (at >= it->start + up(it->size)) return false;
  memset(to, 0, n); u64 rel = at - it->start; if (rel >= it->size) return true;
  if (f.which != &*it) { f.close(); f.f = fopen(it->path.c_str(), "rb"); f.which = &*it; if (!f.f) host_log("mods: cannot open %s", it->path.c_str()); }
  if (f.f) { fseek(f.f, (long)rel, SEEK_SET); for (u32 want = (u32)std::min<u64>(n, it->size - rel), got = 0; got < want;) { size_t k = fread(to + got, 1, want - got, f.f); if (!k) break; got += (u32)k; } }
  return true;
}
