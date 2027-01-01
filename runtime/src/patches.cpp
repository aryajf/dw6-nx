// Changes to the game's own behaviour. emit.py (HOOKS) routes the listed guest functions through here.
#include <algorithm>
#include <atomic>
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
      {"renbu_hold", 1, "1 keeps the Renbu gauge at the highest level the officer has, 0 lets it fall as in the original"}, {"outfit_unlock", 1, "added outfits: 0 open level by level up to 50, 1 all open from the start, 2 all at level 25"}, {"evolved_aura", 1, "around officers in their evolved outfit: 0 nothing, 1 lightning, 2 energy flames, 3 both"}, {"musou_glow", 0, "1 blue glow while the Musou gauge is full"}, {"tome_aura", 1, "1 red glow while a Tome is active"}, {"challenges", 0, "1 hard stages bring mythic weapons and the king horses"},
      {"challenges", 0, "1 adds the challenges of the mod with the mythic weapons and the horses of the kings as rewards"},
      {"edge_smoothing", 0, "smooths the edges of the 3D picture without extra samples: 0 off, 1 FXAA (light), 2 SMAA (sharper, more work for the GPU)"}, {"movie_sharpness", 0, "sharpens the movies: 0 off, 1 light, 2 strong"},
      {"camera_view", 1, "how much the battle camera sees: 0 near, 1 normal, 2 wide, 3 wider, 4 widest"}, {"draw_distance", 0, "buildings and trees are drawn from further away (one player, from the next battle): 0 normal, 1 far, 2 very far"},
      {"soldier_detail", 0, "soldiers keep their fine model and stay visible further away (one player): 0 normal, 1 high, 2 highest"}, {"fog_reach", 0, "where the fog of a battle ends (from the next battle): 0 normal, 1 1.5 times as far, 2 twice, 3 three times"},
      {"shadow_size", 0, "size of the shadow picture (from the next battle): 0 1024, 1 1536, 2 2048, 3 3072"}, {"shadow_steady", 0, "1 stops the edges of the shadows from flickering while the camera moves"},
      {"language", 0, "language of the menus of this port: 0 English, 1 Bahasa Indonesia, 2 Japanese, 3 Chinese"},
      {"invert_camera_x", 0, "1 turns the camera the other way"}, {"invert_camera_y", 0, "1 swaps up and down"},
      {"renbu_aura", 1, "1 shows the glow around the player at Renbu rank 1 to 3, 0 hides it"}, {"transform", 0, "the officer turns into the evolved outfit: 0 never, 1 in a Musou attack, 2 also while a Tome works, 3 with the first press of the Musou button when the gauge is full"},
      {"cheat_health", 0, "1 keeps the life of the players full"}, {"cheat_musou", 0, "1 fills the Musou gauge again after every attack"}, {"cheat_renbu", 0, "1 keeps the Renbu gauge full"}, {"cheat_attack", 0, "damage dealt by the players: 0 normal, 1 twice, 2 five times, 3 defeats at once"}, {"cheat_time", 0, "1 stops the time limit of a battle"},
      {"cheat_horse", 0, "1 makes every horse won after a battle one of the best: heavenly physique, grows in everything"}, {"cheat_weapon", 0, "1 gives every weapon won after a battle attack 100 and four abilities"},
      {"cheat_officers", 0, "1 unlocks every officer of the original game, for Free Mode and Musou Mode, when a save is read; they stay unlocked in it"},
      {"cheat_stages", 0, "1 unlocks every battle of Free Mode, when a save is read; they stay unlocked in it"},
      {"button_icons", 1, "buttons shown in the menus: 1 Nintendo Switch, 2 PlayStation, 3 Xbox, 0 keyboard keys (also in the menu)"},
      {"skip_unseen", 1, "1 leaves out the parts of models and ground that are outside the picture, which looks the same and saves the GPU work"},
      {"render_thread", 1, "1 prepares the drawing on a second core, 0 on the core of the game"},
      {"show_fps", 1, "1 shows the frame rate, the time per frame and the CPU time of the game (also in the menu: + and - together)"}, {"rumble", 50, "strength of the rumble, 0 to 100 (also in the menu)"},
      {"profile", 1, "1 writes prof/*.txt for finding slow code; costs about 1% speed"}};
    for (auto& x : k) m[x.n] = x.d;
    for (auto& w : kWeaponSets) m[w.key] = 0;   // written by config_save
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
static std::atomic<u32> g_revision{0}; u32 config_revision() { return g_revision; }
void config_set(const char* name, int value) { config()[name] = value; ++g_revision; }
void config_save() {                        // puts the current values into the file and keeps the rest of it
  std::string p = plat_write_root() + "dw6-nx.ini", out; char l[256], n[64]; int d; FILE* f = fopen(p.c_str(), "r"); if (!f) return;
  std::map<std::string, int> left; for (auto& w : kWeaponSets) left[w.key] = config_int(w.key);
  while (fgets(l, sizeof l, f)) { if (sscanf(l, " %63[a-z_0-9] = %d", n, &d) == 2) out += std::string(n) + "=" + std::to_string(config_int(n)) + "\n", left.erase(n); else out += l; }
  if (!left.empty()) out += "; other weapons and moves for these officers: 1 on, 0 the original ones\n";
  for (auto& x : left) out += x.first + "=" + std::to_string(x.second) + "\n";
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
  if (!plat_vsync() || !shown || !(rd<u32>(c->esp + 4) & 0xFF)) { u64 idle = t_idle, t = plat_ticks(); original(c); t_idle = idle + plat_ticks() - t; g_paced += plat_ticks() - t; return; }
  wr<u32>(c->esp + 4, 0); original(c); wr<u64>(self + 0x10, rd<u64>(self + 8));
  for (u32 o : {0x0u, 0x18u, 0x1Cu, 0x20u, 0x24u}) wr<u32>(self + o, 0);
}

// Right stick: the pad poll has a second stick per player (x 75BF08, y 75BF10, 0..254, centre 127) that turns the battle
// camera and the pause map, but the game's own Xbox 360 profile leaves it unbound.
static void right_stick(u32 who, u32 at);
void hook_616a50(Cpu* c, GuestFn original) {
  original(c);
  options_frame(); detail_frame();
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

// ---- cheats (Settings of the main menu, and + and - while playing). They only touch the units of the players in a battle.
// Unit: +34 model, +58 action, +E8 bits 0-1 the player, +100 / +104 life most / now, +10C / +110 Musou most / now, +118 Renbu gauge (0 to 1000).
static u32 player_unit(u32 i) {
  u32 b = rd<u32>(0x75C4BC); if (!b) b = rd<u32>(0x75C4D0); u32 units = b ? rd<u32>(b + 8) : 0, u = units + 0xE30 + 0x2F0 * i;
  return units && rd<u32>(u + 0x34) && rd<u32>(u + 0xE8) & 3 && rd<float>(u + 0x104) >= 1 ? u : 0;
}
static bool in_musou(u32 unit) { i32 a = rd<i16>(unit + 0x58); return (a >= 0x185 && a <= 0x191) || a == 0x194 || (a >= 0x198 && a <= 0x19A) || a == 0x1A4 || a == 0x1A5 || (a >= 0x1C1 && a <= 0x1C6); }
// DW6_REWARD=<frame>, for tests in a battle: lets the game give four weapons and four horses, as after a victory, into memory nobody reads.
static void reward_test() {
  static const u32 at = getenv("DW6_REWARD") ? (u32)atoi(getenv("DW6_REWARD")) : 0; u32 p = rd<u32>(0x75C434); if (!at || g_presents != at || !p || !rd<u32>(p + 0x1F0)) return;
  u32 to = guest_alloc(0x1000), was[2] = {rd<u32>(p + 0xC8), rd<u32>(p + 0xCC)}, dice = rd<u32>(0x75AB80); wr<u32>(p + 0xC8, 4); wr<u32>(p + 0xCC, 4); guest_call(0x42BDD0, {to}); guest_call(0x42C270, {to});
  wr<u32>(p + 0xC8, was[0]); wr<u32>(p + 0xCC, was[1]); wr<u32>(0x75AB80, dice);
  for (u32 k = 0; k < 8; ++k) { u32 w = to + 0x68 + 16 * k; host_log("reward: weapon %u, attack +%u of %u, element %u, abilities %x", rd<u32>(w), rd<u32>(w + 4), rd<u32>(w) < 0xAE ? rd<u8>(0xCB29DC + rd<u32>(w)) : 0, rd<u32>(w + 8), rd<u32>(w + 12)); }
  for (u32 k = 0; k < 4; ++k) { u32 h = to + 0x148 + 0x3C * k; host_log("reward: horse %u, physique %u, grows %u, speed %u, attack %u, jump %u, destruction %u", rd<u32>(h), rd<u32>(h + 0xC), rd<u32>(h + 0x10), rd<u32>(h + 0x28), rd<u32>(h + 0x30), rd<u32>(h + 0x34), rd<u32>(h + 0x38)); }
}
void cheats_frame() { reward_test();
  bool life = config_int("cheat_health"), musou = config_int("cheat_musou"), renbu = config_int("cheat_renbu");
  if (life || musou || renbu) for (u32 i = 0; i < 2; ++i) if (u32 u = player_unit(i)) {
    if (life) wr<u32>(u + 0x104, rd<u32>(u + 0x100));
    if (musou && !in_musou(u)) wr<u32>(u + 0x110, rd<u32>(u + 0x10C));   // an attack still ends when its gauge is empty
    if (renbu) wr<float>(u + 0x118, 1000);
  }
  // the battle's clock at +20 goes on, because the events of a stage wait for it; the limit at +24 moves along (60 ticks a second, 90 minutes)
  if (config_int("cheat_time")) if (u32 s = rd<u32>(0x75C4DC)) { u32 now = rd<u32>(s + 0x20), most = rd<u32>(s + 0x24); if (rd<u32>(s + 0x28) == 5 && most && now < most) wr<u32>(s + 0x24, now + 324000); }
  // Every battle of Free Mode: 45 records of 20 bytes at +2640, the byte at +10 of each says that it can be chosen.
  static u32 m2 = 0; if (config_int("cheat_stages") && g_ready && m2++ % 60 == 30) {
    u32 k = 0; for (u32 i = 0; i < 45; ++i) if (!rd<u8>(kOpt + 0x2640 + 20 * i + 0x10)) wr<u8>(kOpt + 0x2640 + 20 * i + 0x10, 1), ++k;
    if (k) host_log("cheats: %u battles unlocked", k);
  }
  // Free Mode asks for a flag per officer. Musou Mode has a list of its own: 17 stories at +29C4, and a story needs its first chapter to be open (+2650, 20 bytes each).
  static u32 n = 0; if (config_int("cheat_officers") && g_ready && n++ % 60 == 0) {
    u32 k = 0, m = 0; auto open = [](u32 at, u32& count) { if (!rd<u8>(at)) wr<u8>(at, 1), ++count; };
    const u32 flag = rd<u32>(0x4039DD);     // from the game's own test "is officer X there": the mod keeps the records in a table of its own, the ones in the save object are only a copy
    for (u32 i = 0; i < 41; ++i) open(kOpt + flag + 0xA8 * i, k);
    for (u32 i = 0; i < 17; ++i) { open(kOpt + 0x29C4 + 4 * i, m); u32 none = 0, first = rd<u8>(0xCA11C0 + 6 * i); if (first <= 0x2C) open(kOpt + 0x2650 + 20 * first, none); }
    if (k + m) host_log("cheats: %u officers and %u stories unlocked", k, m);
  }
}
// What a battle gives: every weapon and every horse is rolled by one function each. The results screen, the owned list and the save take the
// record as it is. Weapon (16 bytes): row, attack bonus, element (3 none), abilities as bits 0 to 9. CB29DC: attack of each row before the bonus.
static u32 roll(u32 n) { u32 v = rd<u32>(0x75AB80) * 0x41C64E6D + 0x3039; wr<u32>(0x75AB80, v); return (v >> 16) % n; }   // the game's own dice
void hook_42bb50(Cpu* c, GuestFn original) {
  u32 w = rd<u32>(c->esp + 4); original(c); u32 row = rd<u32>(w); if (!config_int("cheat_weapon") || row >= 0xAE) return;
  u32 base = rd<u8>(0xCB29DC + row), has = rd<u32>(w + 12); if (base < 50 || base > 100) base = row % 3 == 1 ? 64 : row % 3 ? 56 : 60;
  while (__builtin_popcount(has & 0x3FF) < 4) { u32 bit = roll(10); if (bit != 1 || rd<u32>(w + 8) != 3) has |= 1u << bit; }   // ability 1 needs an element
  wr<u32>(w + 4, 100 - base); wr<u32>(w + 12, has); host_log("cheats: weapon %u, attack 100, abilities %x", row, has);
}
// Horse (0x3C bytes): breed, name, +C physique (3 is the best), +10 what it grows in (15: everything), +28 speed, +2C slow gait, +30 attack, +34 jump,
// +38 destruction. The last five come from tables by breed and physique, up to 5 below and 4 above.
void hook_42bed0(Cpu* c, GuestFn original) {
  u32 h = rd<u32>(c->esp + 8); original(c); u32 breed = rd<u32>(h); if (!config_int("cheat_horse") || breed > 5) return;
  u32 i = 3 + 4 * breed; wr<u32>(h + 0xC, 3); wr<u32>(h + 0x10, 15); const u32 stat[] = {rd<u16>(0x70E908 + 2 * i), rd<u8>(0x70E938 + i), rd<u8>(0x70E950 + i), rd<u16>(0x70E968 + 2 * i), rd<u8>(0x70E998 + i)};
  for (u32 k = 0; k < 5; ++k) wr<u32>(h + 0x28 + 4 * k, std::min(stat[k] + roll(5), 500u));
  host_log("cheats: horse of breed %u, speed %u, attack %u, jump %u, destruction %u", breed, rd<u32>(h + 0x28), rd<u32>(h + 0x30), rd<u32>(h + 0x34), rd<u32>(h + 0x38));
}
// The damage of one hit: EDI who strikes, EAX who is hit, [esp+4] a record with the damage at +4. The original limits it to 1 to 1000.
void hook_4db6f0(Cpu* c, GuestFn original) {
  u32 from = c->edi, to = c->eax, hit = rd<u32>(c->esp + 4); original(c); int more = config_int("cheat_attack");
  auto player = [](u32 u) { return u && rd<u32>(u + 0xE8) & 3; };
  if (player(to)) { if (config_int("cheat_health")) wr<float>(hit + 4, 0); }
  else if (more && player(from)) wr<float>(hit + 4, more == 3 ? std::max(1000.0f, to ? rd<float>(to + 0x100) : 0.0f) : rd<float>(hit + 4) * (more == 2 ? 5.0f : 2.0f));
}
