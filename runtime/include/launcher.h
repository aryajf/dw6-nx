// The menu in front of the game, the loading screen behind it, and the update from GitHub.
#pragma once
#include "host.h"

void launcher_run();                       // launcher.cpp: returns when "Start Game" was chosen; the loading screen then runs on a thread of its own
void launcher_handoff();                   // the game makes its device: from here on its own present() draws the loading screen
bool launcher_loading();                   // the loading screen is up
void launcher_frame();                     // draws it once
void launcher_done();                      // the first movie or picture is there: fills the bar and fades out
void launcher_mix(float* stereo48k, u32 frames);

u32* screen_open();                        // d3d9.cpp: 1280x720 pixels, 0xAARRGGBB; makes the GPU backend when there is none
void screen_show(bool changed);            // puts them on the display and waits for the next frame
void screen_draw(bool changed);            // puts them into the game's picture
void screen_close();

struct Update { enum State { Idle, Checking, Latest, Newer, Loading, Ready, Failed } state = Idle; bool rebuilt = false; std::string tag, text; u64 done = 0, total = 0; };
Update update_now();                       // updater.cpp
void update_check();
void update_load();                        // the release that update_check found, into dw6-nx.nro.new
bool image_load(const char* name, int* w, int* h, std::vector<u32>* argb);   // a picture from that folder
std::string plat_assets();                 // folder with the launcher's pictures and music
std::string plat_self();                   // the file of the running program, "" if there is none
bool plat_install(const std::string& file);   // replaces the running program; it has to be started again
