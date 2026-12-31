// Changes to the game's own behaviour. emit.py (HOOKS) routes the listed guest functions through here.
#include <algorithm>
#include <map>
#include "host.h"

// dw6-nx.ini: one "name=value" per line. A missing file is written with the defaults.
static std::map<std::string, int>& config() {
  static std::map<std::string, int> v = [] {
    std::map<std::string, int> m; static const struct { const char* n; int d; const char* help; } k[] = {
      {"resolution", 720, "720 or 1080"},
      {"characters", 1, "crowd size: 0 many, 1 medium, 2 few"}, {"fog_distance", 1, "view distance: 0 far, 1 medium, 2 near"}, {"graphic_detail", 0, "0 high, 1 low"}, {"texture_quality", 0, "0 high, 1 low"},
      {"dynamic_shadows", 0, "0 on, 1 off"}, {"dynamic_lighting", 1, "bloom, depth of field, motion blur: 0 on, 1 off"}, {"shaders", 0, "0 high, 1 medium, 2 low"}, {"texture_filter", 1, "0 high, 1 medium, 2 low"},
      {"antialiasing", 1, "0 on, 1 off"}, {"msaa", 4, "samples per pixel when anti-aliasing is on: 4 or 2 (2 is lighter for the GPU)"},
      {"anisotropy", 4, "sharpness of surfaces seen at an angle when the texture filter is high: 1 to 16, more costs GPU time"},
      {"dynamic_resolution", 1, "1 draws the scene a little smaller while the GPU cannot keep up with 60 fps (the interface stays sharp), 0 never"}, {"scene_scale_min", 70, "smallest size of the scene for dynamic_resolution, in percent"},
      {"light_haze", 1, "1 draws the smoke behind the menus at half resolution, which saves the GPU a lot of work, 0 at full resolution"},
      {"movies", 1, "1 plays the movies (the movie folder has to be on the SD card), 0 skips them"},
      {"mods", 1, "1 uses the replacement files of the DW6 Overhaul mod when there is a folder mods next to the game"}, {"mod_movies", 1, "1 plays the smoother movies of the mod (60 fps) when there is a folder mods/movie"}, {"movie_hardware", 1, "1 decodes movies with the video chip of the Switch, 0 with the processor"},
      {"renbu_hold", 1, "1 keeps the Renbu gauge at the highest level the officer has, 0 lets it fall as in the original"}, {"outfit_unlock", 1, "added outfits: 0 open level by level up to 50, 1 all open from the start, 2 all at level 25"}, {"evolved_aura", 1, "1 lightning around officers in their evolved outfit, 0 none"}, {"musou_glow", 0, "1 blue glow while the Musou gauge is full"}, {"tome_aura", 1, "1 red glow while a Tome is active"}, {"challenges", 0, "1 hard stages bring mythic weapons and the king horses"},
      {"invert_camera_x", 0, "1 turns the camera the other way"}, {"invert_camera_y", 0, "1 swaps up and down"},
      {"render_thread", 1, "1 prepares the drawing on a second core, 0 on the core of the game"},
      {"show_fps", 1, "1 shows the frame rate, the time per frame and the CPU time of the game (also in the menu: + and - together)"}, {"rumble", 50, "strength of the rumble, 0 to 100 (also in the menu)"},
      {"profile", 1, "1 writes prof/*.txt for finding slow code; costs about 1% speed"}};
    for (auto& x : k) m[x.n] = x.d;
    std::map<std::string, bool> have;
    std::string p = plat_write_root() + "dw6-nx.ini"; FILE* f = fopen(p.c_str(), "r");
    if (f) { char l[256], n[64]; int d; while (fgets(l, sizeof l, f)) if (sscanf(l, " %63[a-z_0-9] = %d", n, &d) == 2) m[n] = d, have[n] = true; fclose(f);
      if ((f = fopen(p.c_str(), "a"))) { for (auto& x : k) if (!have[x.n]) fprintf(f, "; %s\n%s=%d\n", x.help, x.n, x.d); fclose(f); } }   // entries of a newer version
    else if ((f = fopen(p.c_str(), "w"))) { fprintf(f, "; DW6-NX. The graphics values are used when there is no save data yet; after a change in the game's own Options menu that decides (save/options.dat; delete it to use this file again).\n"); for (auto& x : k) fprintf(f, "; %s\n%s=%d\n", x.help, x.n, x.d); fclose(f); }
    return m;
  }();
  return v;
}
int config_int(const char* name) { auto& c = config(); auto i = c.find(name); return i == c.end() ? 0 : i->second; }
void config_set(const char* name, int value) { config()[name] = value; }
void config_save() {                        // puts the current values into the file and keeps the rest of it
  std::string p = plat_write_root() + "dw6-nx.ini", out; char l[256], n[64]; int d; FILE* f = fopen(p.c_str(), "r"); if (!f) return;
  while (fgets(l, sizeof l, f)) { if (sscanf(l, " %63[a-z_0-9] = %d", n, &d) == 2) out += std::string(n) + "=" + std::to_string(config_int(n)) + "\n"; else out += l; }
  fclose(f); if ((f = fopen(p.c_str(), "w"))) { fwrite(out.data(), 1, out.size(), f); fclose(f); }
}

// The game keeps its Options only in a save the player makes by hand (OPTIONS > SAVE/LOAD). Here they also go into a file of their own
// a second after a change. They are put back when the graphics start and again behind the save that is read at the title screen.
constexpr u32 kOpt = 0x7B2A88, kKept[][2] = {{0xA0, 0xB4}, {0xD8, 0x108}};   // map, subtitles, volumes; frame skip, brightness, graphics. Key bindings stay with the save
struct Options { u32 v[17]; bool operator==(const Options& o) const { return !memcmp(v, o.v, sizeof v); } };
static Options g_kept; static bool g_have = false, g_ready = false;
static Options options_now() { Options o; u32 n = 0; for (auto& k : kKept) for (u32 a = k[0]; a < k[1]; a += 4) o.v[n++] = rd<u32>(kOpt + a); return o; }
static std::string options_file() { return plat_write_root() + "save/options.dat"; }
constexpr u32 kOptMark = 0x31504F44;        // "DOP1"
static bool options_apply() {
  static const bool read = [] { u32 m = 0; if (FILE* f = fopen(options_file().c_str(), "rb")) { g_have = fread(&m, 4, 1, f) == 1 && m == kOptMark && fread(&g_kept, sizeof g_kept, 1, f) == 1; fclose(f); } return true; }(); (void)read;
  if (!g_have) return false;
  u32 n = 0; for (auto& k : kKept) for (u32 a = k[0]; a < k[1]; a += 4) wr<u32>(kOpt + a, g_kept.v[n++]);
  return true;
}
static void options_frame() {
  static Options last; static u32 same = 0; if (!g_ready) return;
  Options o = options_now(); if (!(o == last)) { last = o; same = 0; return; }
  if (++same != 60 || o == g_kept) return;
  g_kept = o; g_have = true; bool ok = false;
  if (FILE* f = fopen(options_file().c_str(), "wb")) { ok = fwrite(&kOptMark, 4, 1, f) == 1 && fwrite(&g_kept, sizeof g_kept, 1, f) == 1; ok = !fclose(f) && ok; }
  host_log("options: %s", ok ? "saved" : "could not be saved");
}
// The title screen reads save.dat in steps; step 4 comes when it has been copied over the options, or when there is none.
void hook_5be890(Cpu* c, GuestFn original) {
  u32 self = c->ecx, was = rd<u32>(self + 0xC); original(c); if (was == 3 && rd<u32>(self + 0xC) == 4) { if (options_apply()) host_log("options: restored"); else g_kept = options_now(); g_ready = true; }
}

// First start without save data: the game would grade the graphics card; use the Switch profile instead.
void hook_60d350(Cpu* c, GuestFn original) {
  constexpr u32 opt = 0x7B2A88; u32 mark = 0x5A5A5A5A, old = rd<u32>(opt + 0xE0);
  wr<u32>(opt + 0xE0, mark); original(c);
  bool saved = rd<u32>(opt + 0xE0) == mark; if (saved) wr<u32>(opt + 0xE0, old);
  wr<u32>(opt + 0xD4, 0);                    // always full screen: the menu greys out anti-aliasing and brightness in a window
  if (saved) return;
  wr<u32>(opt + 0xD0, config_int("resolution") >= 1080 ? 9 : 3); if (options_apply()) { host_log("graphics: as last set in the Options"); return; }
  static const struct { u32 at; const char* name; } k[] = {{0xE0, "antialiasing"}, {0xE4, "texture_filter"}, {0xEC, "characters"}, {0xF0, "fog_distance"}, {0xF4, "graphic_detail"}, {0xF8, "texture_quality"}, {0xFC, "dynamic_shadows"}, {0x100, "dynamic_lighting"}, {0x104, "shaders"}};
  for (auto& x : k) wr<i32>(opt + x.at, config_int(x.name));
  wr<u32>(opt + 0xE8, 3);   // 3 = customised
  host_log("graphics: first start, Switch profile at %dp", config_int("resolution"));
}

// The 60 fps limiter polls the clock until 16.7 ms have passed. When the display already paces the frames, both together
// miss every other refresh, so the limiter only keeps its books. Loops that do not present still get the original.
u32 g_presents = 0;
void hook_612290(Cpu* c, GuestFn original) {
  static u32 last = 0; u32 self = c->esi; bool shown = g_presents != last; last = g_presents;
  if (!plat_vsync() || !shown || !(rd<u32>(c->esp + 4) & 0xFF)) { u64 idle = t_idle, t = plat_ticks(); original(c); t_idle = idle + plat_ticks() - t; return; }
  wr<u32>(c->esp + 4, 0); original(c); wr<u64>(self + 0x10, rd<u64>(self + 8));
  for (u32 o : {0x0u, 0x18u, 0x1Cu, 0x20u, 0x24u}) wr<u32>(self + o, 0);
}

// Right stick: the pad poll has a second stick per player (x 75BF08, y 75BF10, 0..254, centre 127) that turns the battle
// camera and the pause map, but the game's own Xbox 360 profile leaves it unbound.
static void right_stick(u32 who, u32 at);
void hook_616a50(Cpu* c, GuestFn original) {
  original(c);
  options_frame();
  for (u32 who = 0; who < 2; ++who) right_stick(who, 0x140 * who);
}
static void right_stick(u32 who, u32 at) {
  if (rd<u32>(at + 0x75BF08) != 127 || rd<u32>(at + 0x75BF10) != 127) return;
  float x, y; pad_right_stick(who, &x, &y);
  auto axis = [](float v) { v = fabsf(v) <= 0.1f ? 0 : (v - copysignf(0.1f, v)) / 0.9f; return (i32)lroundf(v * 127 + 127); };
  i32 gx = std::clamp(axis(x), 0, 254), gy = std::clamp(axis(y), 0, 254); if ((gx - 127) * (gx - 127) + (gy - 127) * (gy - 127) < 0x1000) return;
  wr<u32>(at + 0x75BF08, (u32)gx); wr<u32>(at + 0x75BF10, (u32)gy);
}

// The battle camera moves against the stick by default. It sees mirrored values, so that right turns it right and up turns it up;
// the pause map reads the same bytes and keeps its direction. The game's own camera options still swap either axis.
void hook_41d230(Cpu* c, GuestFn original) {
  u32 x[2], y[2]; auto mirror = [](u32 v) { return 254 - std::min(v & 0xFF, 254u); };   // 0x140 bytes per player
  for (u32 i = 0; i < 2; ++i) { u32 at = 0x140 * i; x[i] = rd<u32>(at + 0x75BF08); y[i] = rd<u32>(at + 0x75BF10); if (!config_int("invert_camera_x")) wr<u32>(at + 0x75BF08, mirror(x[i])); if (!config_int("invert_camera_y")) wr<u32>(at + 0x75BF10, mirror(y[i])); }
  original(c); for (u32 i = 0; i < 2; ++i) { wr<u32>(0x140 * i + 0x75BF08, x[i]); wr<u32>(0x140 * i + 0x75BF10, y[i]); }
}
