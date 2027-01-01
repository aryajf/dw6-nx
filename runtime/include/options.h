// The options of this port, one list for the Settings of the main menu (launcher.cpp) and the + and - menu (overlay.cpp), their translation
// and the letters both are written with (lang.cpp, options.cpp).
#pragma once
#include "host.h"

enum { kStart = 0, kLive = 1, kBattle = 2 };   // when a change counts: only set before the game starts, at once, from the next battle on
struct Row { const char *label, *key, *help; int lo, hi, step; const char* names; int when = kStart; };   // names: the choices from lo on, separated by |; step 0: one of several rows, chosen when the option equals lo
struct Tab { const char* name; const Row* r; int n; };
const std::vector<Tab>& option_tabs();      // Game, Graphics, Auras, Weapons, Challenges, Cheats, Language
std::string challenge_text(const std::string& code);   // label, help and value of a row of the Challenges tab, put together in the chosen language
std::string option_value(const Row& r);     // as text, in the chosen language
void option_step(const Row& r, int d);

std::string tr(const std::string& english);
enum { Big, Mid, Small };                   // 34, 24 and 19 pixels
struct Canvas { u32* px; int w, h; };
bool letters_load();
int letters_width(const std::string& s, int font);
void letters_draw(const Canvas& c, int x, int y, const std::string& s, int font, u32 color, float a = 1);
std::vector<std::string> letters_wrap(const std::string& s, int font, int width);
u32 color_mix(u32 a, u32 b, float t);
