// Host runtime: guest memory, threads, handles and the Windows API the game imports.
#pragma once
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "guest.h"

constexpr u32 kImageBase = 0x00400000;
constexpr u32 kHeapBase = 0x01000000;
constexpr u32 kGuestSize = 0x30000000;     // 768 MB guest window
constexpr u32 kImportBase = 0xF0000000;    // addresses handed out for host functions; never dereferenced
constexpr u32 kGuestStack = 0x100000;

void host_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// ---- platform layer (plat_*.cpp)
u8* plat_reserve(size_t bytes);
bool plat_thread(void (*fn)(void*), void* arg);
bool plat_render_thread(void (*fn)(void*), void* arg);
void plat_sleep_ms(u32 ms);
u64 plat_ticks();
u64 plat_tick_rate();
std::string plat_root();                   // folder with DW6_WIN.exe and its data, only read
std::string plat_write_root();             // log and saves
[[noreturn]] void plat_exit(int code);
void stack_dump(struct GuestThread* t);
void stack_dump_all();
void call_report(u32 frames);
void trace_dump();                         // the last API calls
void backtrace_log();                      // host call chain, for traps

// The pad in Xbox names: bit order = the button numbers the game sees; stick y grows downwards.
struct PadInput { enum : u32 { A = 1, B = 2, X = 4, Y = 8, LB = 16, RB = 32, Back = 64, Start = 128, LS = 256, RS = 512, Up = 1024, Down = 2048, Left = 4096, Right = 8192 }; u32 buttons = 0; float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0; };
constexpr u32 kControllers = 3;              // Switch: the console itself with its Joy-Con attached, controller 1, controller 2
u32 plat_pads(PadInput* p);                // reads them all; bit i of the result: controller i is there
void plat_controllers();                   // the system's screen for connecting controllers
u32 pad_players();                         // players the game has at the moment: 1 or 2
void pad_rumble(float strength, u32 ms, u32 player = 0);
bool plat_vsync();                         // the display paces present()
void pad_right_stick(u32 player, float* x, float* y);  // as of the last pad read
extern u32 g_presents;
void plat_rumble(float strength, u32 ms, u32 controller);  // ms = ~0: until the next call

// ---- guest memory
u32 guest_alloc(u32 size, u32 align = 16, bool zero = true);
void guest_free(u32 p);
u32 guest_msize(u32 p);
std::string guest_str(u32 p);

// ---- threads
#include <setjmp.h>
#ifdef _WIN32
#define exit_point(b) _setjmp(b, nullptr)     // no frame: longjmp then restores the registers without unwinding
#else
#define exit_point(b) setjmp(b)
#endif
struct GuestThread { Cpu cpu; u32 id, tls[128], last_error, stack_lo; bool settled; jmp_buf exit_jump; };
GuestThread* cur_thread();
extern GuestThread* g_main_thread;
u32 guest_call(u32 fn, std::initializer_list<u32> args);   // call guest code on this thread, returns eax

// ---- host functions callable from the guest
// n = stack arguments the callee removes (stdcall); the handler reads them with a(i) and returns eax.
struct Args { Cpu* c; u32 sp; u32 operator()(u32 i) const { return rd<u32>(sp + 4 * i); } float f(u32 i) const { return rd<float>(sp + 4 * i); } };
typedef u32 (*HostFn)(Args a);
u32 host_register(const char* name, HostFn fn, u32 nargs);  // returns the guest-visible address
u32 host_lookup(const char* name);
struct ImportReg { ImportReg(const char* name, HostFn fn, u32 nargs) { host_register(name, fn, nargs); } };
#define API(name, n) static u32 api_##name(Args a); static ImportReg reg_##name(#name, api_##name, n); static u32 api_##name([[maybe_unused]] Args a)

// ---- COM objects and audio
struct ComMethod { const char* name; u32 nargs; HostFn fn; };
u32 com_vtable(const char* itf, std::initializer_list<ComMethod> m);
typedef ComMethod Method3[3];
u32 dsound_create();
u32 movie_create(u32 clsid);               // movie.cpp: 0 when the class is not one of the movie player's
void movie_mix(float* stereo48k, u32 frames);
std::string file_path(const std::string& guest);   // C:\DW6\... -> host
bool plat_nap();                           // a sleep of about 0.1 ms, or false where the system cannot sleep that short
void plat_yield(bool main);                // Sleep(0): the caller polls something another thread is about to finish
void audio_mix(i16* stereo48k, u32 frames);  // called from the platform's audio thread
void plat_audio_start();
void plat_frame();                         // once per presented frame: system events
void signal_event(u32 handle);
extern thread_local u64 t_idle;            // host ticks this thread spent waiting or sleeping, for the frame statistics
struct IdleTimer { u64 t = plat_ticks(); ~IdleTimer() { t_idle += plat_ticks() - t; } };

int config_int(const char* name);          // dw6-nx.ini, patches.cpp
void config_set(const char* name, int value); void config_save();
void detail_frame();                        // detail.cpp
u32 config_revision();                     // changes with every config_set
void overhaul_frame();                     // overhaul.cpp: once per frame, on the game's thread
void overhaul_repeat(u32 device, u32 type, i32 base, u32 min, u32 num, u32 start, u32 count);   // after a draw, see runtime/mod/support.cpp
extern u64 g_paced;                        // host ticks the game thread gave away to keep the frame rate down
void detail_load(u32 vertices, float cpu_ms);   // detail.cpp; cpu_ms: from one picture to the next, with the waits for the workers
void cheats_frame();                       // patches.cpp
struct WeaponSet { const char *key, *set, *officer, *weapon; bool rough = false; };   // the setting set_<folder below mods/movesets>, the folder in it, and the names for the menu; rough: the mod calls it unfinished, All Officers leaves it alone
bool weapon_set_there(const WeaponSet& w);  // overhaul.cpp: its files are on the card
inline constexpr WeaponSet kWeaponSets[] = {
  {"set_lubu", "halberd", "Lu Bu", "Halberd"}, {"set_guanping", "greatsword", "Guan Ping", "Great Sword"}, {"set_weiyan", "voulge", "Wei Yan", "Double Voulge"}, {"set_xiahoudun", "podao", "Xiahou Dun", "Podao"}, {"set_dianwei", "axe", "Dian Wei", "Axe"}, {"set_luxun", "twinswords", "Lu Xun", "Twin Swords"}, {"set_sunce", "tonfa", "Sun Ce", "Tonfas"}, {"set_huangzhong", "bow", "Huang Zhong", "Bow"}, {"set_xiahouyuan", "bowrod", "Xiahou Yuan", "Bow and Rod"}, {"set_dongzhuo", "bomb", "Dong Zhuo", "Bombs"}, {"set_sunshangxiang", "wheels", "Sun Shang Xiang", "Wheels"}, {"set_taishici", "rods", "Taishi Ci", "Twin Rods"}, {"set_lingtong", "nunchaku", "Ling Tong", "Nunchaku"}, {"set_zhenji", "flute", "Zhen Ji", "Flute"}, {"set_zhoutai", "curvedsword", "Zhou Tai", "Curved Sword"}, {"set_daqiao", "staff", "Da Qiao", "Staff"}, {"set_menghuo", "gauntlets", "Meng Huo", "Gauntlets", true}};
bool load_image(const std::string& path);
void run_game();
