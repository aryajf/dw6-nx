// Switch platform layer: memory, threads, time, crash report.
#include <switch.h>
#include <malloc.h>
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>
#include <sys/stat.h>
#include "host.h"

static std::string g_root = "sdmc:/switch/dw6-nx/";
#ifndef BUILD_STAMP
#define BUILD_STAMP "?"
#endif
extern "C" {
u32 __nx_applet_exit_mode = 0;
u32 __nx_fs_num_sessions = 1;               // with several file requests at once, the SD card service of Atmosphere sometimes aborts (runs 4, 5 and 7)
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
void __libnx_exception_handler(ThreadExceptionDump* e) {
  u64 base = (u64)&guest_dispatch;          // symbol to subtract when reading the .map file
  host_log("host fault %x: pc dispatch%+lld lr dispatch%+lld address %llx (guest %llx)", e->error_desc, (long long)(e->pc.x - base), (long long)(e->lr.x - base),
           (unsigned long long)e->far.x, (unsigned long long)(e->far.x - (u64)g_mem));
  if (GuestThread* t = cur_thread()) guest_trap(&t->cpu, 0, "host fault (registers as of the last call)");
  svcExitProcess();
}
}

static void audio_thread(void*) {           // audout, 3 buffers of 10 ms
  constexpr u32 kN = 480; static AudioOutBuffer b[3]; size_t bytes = (kN * 4 + 0xFFF) & ~0xFFFul;
  if (R_FAILED(audoutInitialize()) || R_FAILED(audoutStartAudioOut())) { host_log("audio output failed"); return; }
  for (auto& x : b) { x.buffer = memalign(0x1000, bytes); x.buffer_size = bytes; x.data_size = kN * 4; x.data_offset = 0; audio_mix((i16*)x.buffer, kN); audoutAppendAudioOutBuffer(&x); }
  for (;;) { AudioOutBuffer* r = nullptr; u32 n = 0; if (R_SUCCEEDED(audoutWaitPlayFinish(&r, &n, UINT64_MAX)) && r) { audio_mix((i16*)r->buffer, kN); audoutAppendAudioOutBuffer(r); } }
}
void plat_audio_start() { static bool once = false; if (once) return; once = true; static ::Thread t; if (R_SUCCEEDED(threadCreate(&t, audio_thread, nullptr, nullptr, 0x8000, 0x2B, 2))) threadStart(&t); }

u8* plat_reserve(size_t n) { u8* p = (u8*)memalign(0x200000, n); if (p) memset(p, 0, n); return p; }

// The sound library starts a short-lived thread for every stream, so finished threads wait here for the next job.
struct Start { void (*fn)(void*); void* arg; ::Thread th; Semaphore go; }; static std::mutex g_pool_lock; static std::vector<Start*> g_pool;
static void tramp(void* p) { Start* s = (Start*)p; for (;;) { s->fn(s->arg); { std::lock_guard l(g_pool_lock); g_pool.push_back(s); } semaphoreWait(&s->go); } }
static Handle g_worker[64]; static std::atomic<u32> g_workers{0};   // for the profiler
bool plat_thread(void (*fn)(void*), void* arg) {
  static std::atomic<int> next{0};
  { std::lock_guard l(g_pool_lock); if (!g_pool.empty()) { Start* s = g_pool.back(); g_pool.pop_back(); s->fn = fn; s->arg = arg; semaphoreSignal(&s->go); return true; } }
  auto* s = new Start{fn, arg, {}, {}}; semaphoreInit(&s->go, 0);
  // The game's main thread runs on core 0; its workers share cores 1 and 2.
  if (R_FAILED(threadCreate(&s->th, tramp, s, nullptr, 0x200000, 0x2C, 1 + (next++ & 1)))) { delete s; return false; }
  svcSetThreadCoreMask(s->th.handle, -1, 0x7); if (u32 i = g_workers; i < 64) { g_worker[i] = s->th.handle; g_workers = i + 1; }
  return R_SUCCEEDED(threadStart(&s->th));
}
// Goes before the workers: when the picture is late, everything waits. Core 0 stays with the game thread.
bool plat_render_thread(void (*fn)(void*), void* arg) {
  static ::Thread t; if (R_FAILED(threadCreate(&t, fn, arg, nullptr, 0x100000, 0x2B, 1))) return false;
  svcSetThreadCoreMask(t.handle, 1, 0x6); if (u32 i = g_workers; i < 64) { g_worker[i] = t.handle; g_workers = i + 1; }
  return R_SUCCEEDED(threadStart(&t));
}
// Short waits spin through the scheduler; a longer one lets go of core 0 for some microseconds, so that a worker can use it.
void plat_yield(bool main) {
  static u64 last = 0; static u32 n = 0; if (!main) { svcSleepThread(-1); return; }
  u64 t = armGetSystemTick(); n = t - last < 96 ? n + 1 : 0; svcSleepThread(n < 8 ? -1 : 30000); last = armGetSystemTick();   // 96 ticks: 5 us since the last poll
}
bool plat_nap() { svcSleepThread(100000); return true; }
void plat_sleep_ms(u32 ms) { ms ? svcSleepThread((s64)ms * 1000000) : svcSleepThread(-1); }
u64 plat_ticks() { return armGetSystemTick(); }
u64 plat_tick_rate() { return armGetSystemTickFreq(); }
std::string plat_root() { return g_root; }
std::string plat_write_root() { return g_root; }

// ---- sampling profiler (dw6-nx.ini: profile=1). Every 2 ms it notes where the game thread is; every 30 s prof/NN.txt
// gets the counts by address relative to guest_dispatch, for tools/prof.py.
static void profiler(void* game) {
  constexpr u32 kSlots = 1 << 22;   // 64 MB of code
  static u32 hits[kSlots]; static u16 whits[kSlots]; u32 turn = 0; struct Wait { u32 n; i32 at[8]; }; static Wait waits[1024]; static ThreadContext c; Handle h = ((::Thread*)game)->handle; u64 base = (u64)&guest_dispatch; mkdir((g_root + "prof").c_str(), 0777);
  for (u32 file = 0; file < 40; ++file) {
    u32 from = g_presents, n = 0, bad = 0; u64 t0 = armGetSystemTick(); memset(hits, 0, sizeof hits); memset(whits, 0, sizeof whits); u32 wn = 0; memset(waits, 0, sizeof waits);
    while (armTicksToNs(armGetSystemTick() - t0) < 30000000000ull) {
      svcSleepThread(2000000); if (R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) { ++bad; continue; }
      Result r = svcGetThreadContext3(&c, h); svcSetThreadActivity(h, ThreadActivity_Runnable); if (R_FAILED(r)) { ++bad; continue; }
      ++n; ++hits[(((i64)(c.pc.x - base) >> 4) + kSlots / 2) & (kSlots - 1)];
      if (c.pc.x - (u64)&svcSleepThread + 0x400 < 0x800) {   // inside the system: who called?
        i32 at[8] = {(i32)(c.pc.x - base), (i32)(c.lr - base)}; u64 fp = c.fp, sp = c.sp; for (u32 k = 2; k < 8 && fp >= sp && fp < sp + 0x1000000 - 16 && !(fp & 15); ++k) { at[k] = (i32)(((u64*)fp)[1] - base); u64 up = *(u64*)fp; if (up <= fp) break; fp = up; }
        u32 h = 0; for (i32 v : at) h = (h ^ (u32)v) * 0x9E3779B1u; for (u32 k = 0; k < 64; ++k) { Wait& w = waits[(h + k) >> 3 & 1023]; if (!w.n) memcpy(w.at, at, sizeof at); if (!memcmp(w.at, at, sizeof at)) { ++w.n; break; } }
      }
      for (u32 k = 0, m = g_workers; k < 4 && m; ++k) {        // four of the other threads, in turn; only the running ones count
        Handle o = g_worker[turn++ % m]; if (R_FAILED(svcSetThreadActivity(o, ThreadActivity_Paused))) continue;
        Result q = svcGetThreadContext3(&c, o); svcSetThreadActivity(o, ThreadActivity_Runnable); if (R_FAILED(q)) continue;
        ++wn; if (c.pc.x - (u64)&svcSleepThread + 0x400 >= 0x800) ++whits[(((i64)(c.pc.x - base) >> 4) + kSlots / 2) & (kSlots - 1)];
      }
    }
    char name[32]; snprintf(name, sizeof name, "prof/%02u.txt", file); FILE* f = fopen((g_root + name).c_str(), "w"); if (!f) return;
    fprintf(f, "# build %s, %u samples, %u failed, frames %u to %u, 30 s\n", BUILD_STAMP, n, bad, from, g_presents);
    for (u32 i = 0; i < kSlots; ++i) if (hits[i]) fprintf(f, "%lld %u\n", ((long long)i - kSlots / 2) * 16, hits[i]);
    fprintf(f, "workers %u %u\n", wn, (u32)g_workers); for (u32 i = 0; i < kSlots; ++i) if (whits[i]) fprintf(f, "work %lld %u\n", ((long long)i - kSlots / 2) * 16, (u32)whits[i]);
    for (auto& w : waits) if (w.n > 20) { fprintf(f, "wait %u", w.n); for (i32 v : w.at) if (v) fprintf(f, " %d", v); fputc('\n', f); }
    fclose(f);
  }
}
void plat_exit(int code) {
  host_log("exit %d", code);
  if (!code) { serviceDispatch(appletGetServiceSession_SelfController(), 0); svcSleepThread(1500000000); }   // ISelfController::Exit: the system closes the program the way it closes games
  svcExitProcess(); __builtin_unreachable(); }

void backtrace_log() {                     // frame-pointer walk, relative to guest_dispatch
  std::string t; u64* fp = (u64*)__builtin_frame_address(0); u64 b = (u64)&guest_dispatch;
  for (int i = 0; i < 24 && fp && !((u64)fp & 7); ++i) { char x[24]; snprintf(x, sizeof x, " %lld", (long long)(fp[1] - b)); t += x; u64* n = (u64*)fp[0]; if (n <= fp) break; fp = n; }
  host_log("  host backtrace (dispatch+):%s", t.c_str());
}
// The Switch letters keep their meaning (A confirms, B goes back): A = musou, B = jump, Y = attack, X = charge.
// Controllers: the console with its Joy-Con attached, then numbers 1 and 2. A number may be a Pro Controller, a pair of Joy-Con or one Joy-Con
// held sideways. Its buttons then count by position, SL and SR are the shoulder buttons, and pressing the stick calls the horse.
static const HidNpadIdType kId[kControllers] = {HidNpadIdType_Handheld, HidNpadIdType_No1, HidNpadIdType_No2}; static PadState g_pads[kControllers]; static std::mutex g_pads_lock;
static u32 read_pads() {
  static bool ready = false; u32 on = 0;
  if (!ready) { ready = true; padConfigureInput(2, HidNpadStyleSet_NpadStandard); for (u32 i = 0; i < kControllers; ++i) padInitializeWithMask(&g_pads[i], 1ull << kId[i]); }
  for (u32 i = 0; i < kControllers; ++i) { padUpdate(&g_pads[i]); if (padIsConnected(&g_pads[i]) && padGetStyleSet(&g_pads[i])) on |= 1u << i; }
  return on;
}
static u64 g_rumble_end[kControllers];
void plat_rumble(float s, u32 ms, u32 i) {
  static struct { HidVibrationDeviceHandle h[2]; u32 style; float last; } v[kControllers]; static const HidNpadStyleTag tags[] = {HidNpadStyleTag_NpadFullKey, HidNpadStyleTag_NpadHandheld, HidNpadStyleTag_NpadJoyDual, HidNpadStyleTag_NpadJoyLeft, HidNpadStyleTag_NpadJoyRight};
  if (i >= kControllers) return;
  std::lock_guard l(g_pads_lock); u32 set = padGetStyleSet(&g_pads[i]), style = 0; for (auto t : tags) if (set & t) { style = t; break; }
  s *= (float)config_int("rumble") / 100; g_rumble_end[i] = s > 0 && ms != ~0u ? armGetSystemTick() + armNsToTicks((u64)ms * 1000000) : 0; if (!style || (s <= 0 && v[i].last <= 0 && v[i].style == style)) return;
  int n = style & (HidNpadStyleTag_NpadJoyLeft | HidNpadStyleTag_NpadJoyRight) ? 1 : 2;
  if (v[i].style != style) { v[i].style = 0; if (R_FAILED(hidInitializeVibrationDevices(v[i].h, n, kId[i], (HidNpadStyleTag)style))) return; v[i].style = style; }
  HidVibrationValue x{s, 160.f, s, 320.f}, two[2] = {x, x}; hidSendVibrationValues(v[i].h, two, n); v[i].last = s;
}
static void rumble_stops() { for (u32 i = 0; i < kControllers; ++i) if (g_rumble_end[i] && armGetSystemTick() > g_rumble_end[i]) plat_rumble(0, 0, i); }
u32 plat_pads(PadInput* out) {
  static const struct { u64 nx; u32 x; } both[] = {{HidNpadButton_A, PadInput::A}, {HidNpadButton_B, PadInput::B}, {HidNpadButton_Y, PadInput::X}, {HidNpadButton_X, PadInput::Y}, {HidNpadButton_L, PadInput::LB}, {HidNpadButton_R, PadInput::RB}, {HidNpadButton_Minus, PadInput::Back}, {HidNpadButton_Plus, PadInput::Start},
      {HidNpadButton_StickL, PadInput::LS}, {HidNpadButton_StickR, PadInput::RS}, {HidNpadButton_Up, PadInput::Up}, {HidNpadButton_Down, PadInput::Down}, {HidNpadButton_Left, PadInput::Left}, {HidNpadButton_Right, PadInput::Right}},
    left[] = {{HidNpadButton_Down, PadInput::A}, {HidNpadButton_Left, PadInput::B}, {HidNpadButton_Up, PadInput::X}, {HidNpadButton_Right, PadInput::Y}, {HidNpadButton_LeftSL, PadInput::LB}, {HidNpadButton_LeftSR, PadInput::RB}, {HidNpadButton_Minus, PadInput::Start}, {HidNpadButton_StickL, PadInput::Down}},
    right[] = {{HidNpadButton_X, PadInput::A}, {HidNpadButton_A, PadInput::B}, {HidNpadButton_B, PadInput::X}, {HidNpadButton_Y, PadInput::Y}, {HidNpadButton_RightSL, PadInput::LB}, {HidNpadButton_RightSR, PadInput::RB}, {HidNpadButton_Plus, PadInput::Start}, {HidNpadButton_StickR, PadInput::Down}};
  rumble_stops(); std::lock_guard l(g_pads_lock); u32 on = read_pads();
  for (u32 i = 0; i < kControllers; ++i) {
    PadInput& p = out[i] = PadInput{}; if (!(on >> i & 1)) continue;
    PadState* q = &g_pads[i]; u64 b = padGetButtons(q); u32 set = padGetStyleSet(q); HidAnalogStickState a = padGetStickPos(q, 0), c = padGetStickPos(q, 1); constexpr float k = 1.0f / 32767;
    bool whole = set & (HidNpadStyleTag_NpadFullKey | HidNpadStyleTag_NpadHandheld | HidNpadStyleTag_NpadJoyDual);
    if (whole || !(set & (HidNpadStyleTag_NpadJoyLeft | HidNpadStyleTag_NpadJoyRight))) {
      for (auto& m : both) if (b & m.nx) p.buttons |= m.x;
      p.lx = (float)a.x * k; p.ly = -(float)a.y * k; p.rx = (float)c.x * k; p.ry = -(float)c.y * k; p.lt = b & HidNpadButton_ZL ? 1.f : 0.f; p.rt = b & HidNpadButton_ZR ? 1.f : 0.f;
    } else if (set & HidNpadStyleTag_NpadJoyLeft) {   // rail up: turned to the left
      for (auto& m : left) if (b & m.nx) p.buttons |= m.x;
      p.lx = -(float)a.y * k; p.ly = -(float)a.x * k; p.lt = b & HidNpadButton_L ? 1.f : 0.f; p.rt = b & HidNpadButton_ZL ? 1.f : 0.f;
    } else {                                          // rail up: turned to the right
      for (auto& m : right) if (b & m.nx) p.buttons |= m.x;
      p.lx = (float)c.y * k; p.ly = (float)c.x * k; p.lt = b & HidNpadButton_R ? 1.f : 0.f; p.rt = b & HidNpadButton_ZR ? 1.f : 0.f;
    }
  }
  return on;
}
// The system's screen with two places. Each takes a Pro Controller, a pair of Joy-Con, or one Joy-Con.
static void controller_screen(int least) {
  for (u32 i = 0; i < kControllers; ++i) plat_rumble(0, 0, i);
  HidLaControllerSupportArg a; hidLaCreateControllerSupportArg(&a); a.hdr.player_count_min = (s8)least; a.hdr.player_count_max = 2; a.hdr.enable_permit_joy_dual = 1; a.hdr.enable_single_mode = 0;
  hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal); HidLaControllerSupportResultInfo r{}; Result e = hidLaShowControllerSupport(&r, &a); hidSetNpadJoyHoldType(HidNpadJoyHoldType_Vertical);
  host_log("controller screen: result %x, %d players", e, r.player_count);
}
void plat_controllers() { controller_screen(1); }
// Once per frame: open that screen by itself when the Joy-Con leave the console (not when it goes into the dock), or when a player has no controller.
static void watch_controllers() {
  static u64 off_at = 0, few_at = 0; static bool held = false, asked = false; static u32 n = 0; if (++n % 8) return;
  u32 on; { std::lock_guard l(g_pads_lock); on = read_pads(); } rumble_stops(); u64 now = armTicksToNs(armGetSystemTick()) / 1000000; u32 have = (u32)__builtin_popcount(on), need = pad_players(); bool docked = appletGetOperationMode() == AppletOperationMode_Console;
  if (on & 1) held = true, off_at = 0; else if (held) held = false, off_at = now;
  if (have >= need) few_at = 0, asked = false; else if (!few_at) few_at = now;
  bool taken_off = off_at && now - off_at > 1000, missing = few_at && !asked && now - few_at > 2000; if (taken_off) off_at = 0;
  if ((taken_off && !docked) || missing) { asked = true; controller_screen((int)need); off_at = 0; { std::lock_guard l(g_pads_lock); held = read_pads() & 1; } }
}
bool plat_vsync() { return true; }
void plat_frame() { if (!appletMainLoop()) plat_exit(0); watch_controllers(); }
static void message(const char* text) {
  consoleInit(nullptr); PadState pad; padConfigureInput(1, HidNpadStyleSet_NpadStandard); padInitializeDefault(&pad);
  printf("DW6-NX\n\n%s\n\nPress + to exit.\n", text);
  while (appletMainLoop()) { padUpdate(&pad); if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break; consoleUpdate(nullptr); }
  consoleExit(nullptr);
}
void plat_message(const char* text) { message(text); }
static std::string g_self = g_root + "dw6-nx.nro";
std::string plat_assets() { return "romfs:/"; }
// The running program is in memory, but its pictures and shaders are still read from the file: those are closed first, the program has to end afterwards.
bool plat_install(const std::string& file) {
  std::string old = g_self + ".old"; romfsExit(); remove(old.c_str());
  if (rename(g_self.c_str(), old.c_str())) { host_log("update: %s cannot be moved away (%d)", g_self.c_str(), errno); return false; }
  if (rename(file.c_str(), g_self.c_str())) { host_log("update: %s cannot be put in place (%d)", file.c_str(), errno); rename(old.c_str(), g_self.c_str()); return false; }
  remove(old.c_str()); fsdevCommitDevice("sdmc"); host_log("update: %s replaced", g_self.c_str()); return true;
}
std::string plat_self() { return g_self; }
int main(int argc, char** argv) {
  mkdir((g_root + "save").c_str(), 0777); host_log("build %s", BUILD_STAMP); if (R_FAILED(romfsInit())) host_log("romfs is missing");
  if (argc > 0 && argv[0] && !strncmp(argv[0], "sdmc:/", 6) && strstr(argv[0], ".nro")) g_self = argv[0];
  u64 total = 0; svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
  host_log("DW6-NX: %llu MB for this process, applet type %d", (unsigned long long)(total >> 20), (int)appletGetAppletType());
  if (total < (1500ull << 20)) { message("Not enough memory in applet mode.\nHold R while starting any game to open the homebrew menu\nwith full memory, then start DW6-NX again."); return 0; }
  if (!load_image(g_root + "DW6_WIN.exe")) { message("DW6_WIN.exe could not be loaded.\nCopy the game folder to sdmc:/switch/dw6-nx/\nDetails are in dw6-nx.log."); return 0; }
  // The translated code nests deeply, so the game gets its own thread with a large stack.
  static ::Thread t; if (R_FAILED(threadCreate(&t, [](void*) { run_game(); }, nullptr, nullptr, 0x1000000, 0x2B, 0)) || R_FAILED(threadStart(&t))) { host_log("cannot start the game thread"); return 1; }
  if (config_int("profile")) { static ::Thread p; if (R_SUCCEEDED(threadCreate(&p, profiler, &t, nullptr, 0x8000, 0x2A, 2))) threadStart(&p); }
  threadWaitForExit(&t);
  return 0;
}
