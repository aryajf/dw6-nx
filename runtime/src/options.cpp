// See options.h.
#include <algorithm>
#include "options.h"

namespace {
constexpr const char* OnOff = "Off|On";
const Row kGame[] = {
  {"Overhaul Mod", "mods", "New officers, PS2 battles, outfits and horses of the DW6 Overhaul mod.", 0, 1, 1, OnOff},
  {"Challenges", "challenges", "Special goals in battle that earn mythic weapons and the horses of the kings.", 0, 1, 1, OnOff, kBattle},
  {"Movies", "movies", "Off skips every movie.", 0, 1, 1, OnOff},
  {"60 fps Movies", "mod_movies", "The smoother movies of the mod, when they are in mods/movie.", 0, 1, 1, OnOff},
  {"Movie Sharpness", "movie_sharpness", "Makes the movies crisper without halos around the edges.", 0, 2, 1, "Off|Light|Strong", kLive},
  {"Rumble", "rumble", "Strength of the vibration.", 0, 100, 10, nullptr, kLive},
  {"Invert Camera X", "invert_camera_x", "Turns the camera the other way when the stick goes left or right.", 0, 1, 1, OnOff, kLive},
  {"Invert Camera Y", "invert_camera_y", "Turns the camera the other way when the stick goes up or down.", 0, 1, 1, OnOff, kLive},
  {"Button Icons", "button_icons", "Buttons shown in the menus of the game. Use the ones on your controller.", 0, 3, 1, "Keyboard|Nintendo|PlayStation|Xbox", kLive},
  {"Show FPS", "show_fps", "Frame rate and frame times in the corner.", 0, 1, 1, OnOff, kLive},
};
const Row kGraphics[] = {
  {"Resolution", "resolution", "1080p is for the dock and costs much more GPU time.", 720, 1080, 360, "720p|1080p"},
  {"Dynamic Resolution", "dynamic_resolution", "Draws the battle a little smaller while the GPU cannot keep up with 60 fps.", 0, 1, 1, OnOff},
  {"Anti-Aliasing Quality", "msaa", "For Anti-Aliasing in the game's own options. Not used while Edge Smoothing is on.", 2, 4, 2, "2x|4x"},
  {"Edge Smoothing", "edge_smoothing", "Smooths jagged edges after drawing. FXAA is light, SMAA is sharper. Takes the place of Anti-Aliasing, which costs more.", 0, 2, 1, "Off|FXAA|SMAA", kLive},
  {"Draw Distance", "draw_distance", "Buildings, trees and ground stay detailed further away. One player. Costs CPU and GPU time.", 0, 2, 1, "Normal|Far|Very Far", kBattle},
  {"Soldier Detail", "soldier_detail", "Soldiers keep their fine model and appear further away. One player. Costs CPU and GPU time.", 0, 2, 1, "Normal|High|Highest", kLive},
  {"Fog Distance", "fog_reach", "Moves the end of the fog, so you see further into the battlefield.", 0, 3, 1, "Normal|1.5x|2x|3x", kBattle},
  {"Shadow Sharpness", "shadow_size", "Finer edges of the shadows. Costs GPU time.", 0, 2, 1, "Normal|Sharp|Sharpest", kBattle},
  {"Steady Shadows", "shadow_steady", "The edges of the shadows no longer flicker while the camera moves.", 0, 1, 1, OnOff, kLive},
  {"Camera View", "camera_view", "How much of the battle the camera shows. A wider view draws more.", 0, 4, 1, "Near|Normal|Wide|Wider|Widest", kLive},
};
const Row kAuras[] = {
  {"Renbu Aura", "renbu_aura", "The glow around your officer at Renbu rank 1 to 3.", 0, 1, 1, OnOff, kLive},
  {"Evolved Aura", "evolved_aura", "Around officers in their evolved outfit, and Orochi. Flames cost some GPU time.", 0, 3, 1, "Off|Lightning|Flames|Both", kLive},
  {"Change Form", "transform", "Your officer turns into the evolved outfit. Musou Button: the first press with a full gauge.", 0, 3, 1, "Off|In Musou|Musou, Tome|Musou Button", kBattle},
  {"Full Musou Glow", "musou_glow", "A blue glow while the Musou gauge is full.", 0, 1, 1, OnOff, kLive},
  {"Tome Aura", "tome_aura", "A red glow while a Tome is active.", 0, 1, 1, OnOff, kLive},
  {"Hold Renbu Rank", "renbu_hold", "The Renbu gauge stays at the highest rank your officer has.", 0, 1, 1, OnOff, kLive},
};
const Row kCheats[] = {
  {"Full Health", "cheat_health", "The life of the players stays full.", 0, 1, 1, OnOff, kLive},
  {"Full Musou", "cheat_musou", "The Musou gauge is full again after every attack.", 0, 1, 1, OnOff, kLive},
  {"Full Renbu", "cheat_renbu", "The Renbu gauge stays full.", 0, 1, 1, OnOff, kLive},
  {"Attack Power", "cheat_attack", "Damage that the players deal.", 0, 3, 1, "Normal|2x|5x|One Hit", kLive},
  {"No Time Limit", "cheat_time", "The 90 minutes of a battle do not run out.", 0, 1, 1, OnOff, kLive},
  {"Always Get the Best Horse", "cheat_horse", "Every horse won after a battle has a heavenly physique and eyes that consider the world.", 0, 1, 1, OnOff, kLive},
  {"Always Get the Best Weapon", "cheat_weapon", "Every weapon won after a battle has attack 100 and four abilities.", 0, 1, 1, OnOff, kLive},
  {"Unlock All Officers", "cheat_officers", "Officers stay unlocked in your save, also when this is off again.", 0, 1, 1, OnOff},
  {"Unlock All Stages", "cheat_stages", "Every battle of Free Mode stays unlocked in your save, also when this is off again.", 0, 1, 1, OnOff},
};
const Row kLanguage[] = {
  {"English", "language", "Language of these menus. The game itself stays in English.", 0, 0, 0, nullptr, kLive}, {"Bahasa Indonesia", "language", "Language of these menus. The game itself stays in English.", 1, 0, 0, nullptr, kLive},
  {"日本語", "language", "Language of these menus. The game itself stays in English.", 2, 0, 0, nullptr, kLive}, {"简体中文", "language", "Language of these menus. The game itself stays in English.", 3, 0, 0, nullptr, kLive},
};
// ---- challenges of the DW6 Overhaul mod, made by tools/challenges_gen.py. The rows hold codes (\x01 L label, H help, V value, then the number): the
// text is put together when it is drawn, so that it follows the language.
struct Chal { int horse; const char *officer, *place, *side; int kos, minutes; bool targets; int life; std::vector<const char*> rivals; bool again; const char* hint; };
const Chal kChal[] =
#include "challenge_rows.inc"
const char* const kHorseName[] = {"Mythic Weapon", "True Red Hare", "True Hex Mark", "True Shadow Runner", "True Ebon", "True Dapple", "True Auburn", "True Frost", "Demonic Red Hare", "Matsukaze"};
const std::vector<Row>& challenges() {
  static std::vector<std::string> code; static std::vector<Row> v; if (!v.empty()) return v;
  code.reserve(3 * std::size(kChal));
  for (size_t i = 0; i < std::size(kChal); ++i) {
    std::string n = std::to_string(i); code.push_back("\x01L" + n); code.push_back("\x01H" + n); code.push_back("\x01V" + n);
    v.push_back({code[code.size() - 3].c_str(), "#", code[code.size() - 2].c_str(), 0, 0, 0, code.back().c_str(), kLive});
  }
  return v;
}
const std::vector<Row>& weapons() {         // one row per officer, the first one for all of them
  static std::vector<std::string> names; static const std::vector<Row> r = [] {
    std::vector<Row> v{{"All Officers", "", "Weapons and moves of Dynasty Warriors 8. They change when the game starts.", 0, 1, 1, "Original|New"}}; names.reserve(std::size(kWeaponSets));
    for (auto& w : kWeaponSets) { bool there = weapon_set_there(w); if (w.rough && !there) continue;   // hidden until its files are on the card
      names.push_back(there ? std::string("Original|") + w.weapon : "Not installed");
      v.push_back({w.officer, w.key, !there ? "The files of this weapon are not in mods/movesets. The DW6 Overhaul installer makes them from Dynasty Warriors 8." : w.rough ? "Experimental in the mod: he sometimes jumps from place to place and many blows miss." : "Another weapon with its own moves, from Dynasty Warriors 8.", 0, there, 1, names.back().c_str()}); }
    return v; }();
  return r;
}
int get(const Row& r) { if (r.key[0] == '#') return 0; if (*r.key) return config_int(r.key); for (auto& w : kWeaponSets) if (!w.rough && weapon_set_there(w) && !config_int(w.key)) return 0; return 1; }
void set(const Row& r, int v) { if (*r.key) config_set(r.key, v); else for (auto& w : kWeaponSets) if (!w.rough) config_set(w.key, v); }
}  // namespace

const std::vector<Tab>& option_tabs() {
  static const std::vector<Tab> t = {{"Game", kGame, (int)std::size(kGame)}, {"Graphics", kGraphics, (int)std::size(kGraphics)}, {"Auras", kAuras, (int)std::size(kAuras)}, {"Weapons", weapons().data(), (int)weapons().size()}, {"Challenges", challenges().data(), (int)challenges().size()}, {"Cheats", kCheats, (int)std::size(kCheats)}, {"Language", kLanguage, (int)std::size(kLanguage)}};
  return t;
}
static std::string fill(std::string t, const std::string& a, const std::string& b = "") {   // {a}, {b} and {n}: the words of a sentence are in another order in each language
  for (const char* k : {"{a}", "{n}"}) if (size_t at = t.find(k); at != std::string::npos) t.replace(at, 3, a);
  if (size_t at = t.find("{b}"); at != std::string::npos) t.replace(at, 3, b);
  return t;
}
std::string challenge_text(const std::string& s) {
  const size_t i = (size_t)atoi(s.c_str() + 2); if (s.size() < 3 || i >= std::size(kChal)) return "";
  const Chal& c = kChal[i]; const std::string place = tr(c.place) + (c.side ? " (" + tr(c.side) + ")" : ""), dot = tr(".") == "." ? "." : "。";
  if (s[1] == 'L') return tr(c.officer) + " (" + tr(c.place) + ")";
  if (s[1] == 'V') return tr(kHorseName[c.horse]);
  std::string h = fill(tr("Play as {a} in {b}, on Master or Chaos."), tr(c.officer), place), need;
  auto add = [&](const std::string& part) { need += (need.empty() ? "" : tr(", ")) + part; };
  if (c.kos) add(fill(tr("Defeat {n} enemies"), std::to_string(c.kos)));
  if (c.minutes) add(fill(tr("win within {n} minutes"), std::to_string(c.minutes)));
  if (c.targets) add(tr("clear all three targets"));
  if (c.life) add(fill(tr("keep your life above {n}%"), std::to_string(c.life)));
  if (!need.empty()) h += "\n" + fill(tr("To win it: {a}."), need);
  if (!c.rivals.empty()) { std::string names; for (size_t k = 0; k < c.rivals.size(); ++k) names += (k ? tr(", ") : "") + tr(c.rivals[k]); h += "\n" + (c.again ? tr("After they have come back, defeat all of them yourself.") : fill(tr("Also defeat {a} yourself, with your own last hit."), names)); }
  if (c.hint) h += "\n" + tr(c.hint) + dot;
  return h;
}
std::string option_value(const Row& r) {
  if (r.key[0] == '#') return challenge_text(r.names);
  int v = get(r); if (!r.step) return v == r.lo ? tr("Selected") : "";
  if (!r.names) return std::to_string(v) + "%";
  std::string n = r.names; for (int k = std::clamp((v - r.lo) / r.step, 0, (r.hi - r.lo) / r.step); k; --k) n = n.substr(n.find('|') + 1);
  return tr(n.substr(0, n.find('|')));
}
void option_step(const Row& r, int d) {
  if (r.key[0] == '#') return;
  if (!r.step) return set(r, r.lo);
  int v = get(r), n = (r.hi - r.lo) / r.step + 1; set(r, r.names ? r.lo + ((std::clamp((v - r.lo) / r.step, 0, n - 1) + d + n) % n) * r.step : std::clamp(v + d * r.step, r.lo, r.hi));
}
