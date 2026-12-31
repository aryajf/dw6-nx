// PC test host: runs the translated game without a console, for debugging the runtime.
#include "host.h"
#include <windows.h>
#include <process.h>
#include <algorithm>
static std::string g_root = "./", g_write = "./";
// DW6_NULL=1: stop where the game uses a null pointer, as real Windows would. Otherwise the first page reads as zeros.
u8* plat_reserve(size_t n) { u8* p = (u8*)VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); DWORD old; if (p && getenv("DW6_NULL")) VirtualProtect(p, 0x1000, PAGE_NOACCESS, &old); return p; }
struct Start { void (*fn)(void*); void* arg; };
static unsigned __stdcall tramp(void* p) { Start s = *(Start*)p; delete (Start*)p; s.fn(s.arg); return 0; }
bool plat_thread(void (*fn)(void*), void* arg) {
  auto h = _beginthreadex(nullptr, 4 << 20, tramp, new Start{fn, arg}, 0, nullptr); if (h) CloseHandle((HANDLE)h); return h != 0;
}
// DW6_SPEED=<n>: the game's clock runs n times faster, to get through menus and loading screens sooner in tests.
bool plat_render_thread(void (*fn)(void*), void* arg) { return plat_thread(fn, arg); }
static u32 speed() { static u32 s = getenv("DW6_SPEED") ? (u32)std::max(1, atoi(getenv("DW6_SPEED"))) : 1; return s; }
bool plat_nap() { return false; }
void plat_yield(bool) { SwitchToThread(); }
void plat_sleep_ms(u32 ms) { ms ? Sleep(std::max(1u, ms / speed())) : (void)SwitchToThread(); }
u64 plat_ticks() { static const u64 t0 = [] { LARGE_INTEGER v; QueryPerformanceCounter(&v); return (u64)v.QuadPart; }(); LARGE_INTEGER v; QueryPerformanceCounter(&v); return t0 + ((u64)v.QuadPart - t0) * speed(); }
u64 plat_tick_rate() { LARGE_INTEGER v; QueryPerformanceFrequency(&v); return (u64)v.QuadPart; }
std::string plat_root() { return g_root; }
std::string plat_write_root() { return g_write; }
void plat_exit(int code) { TerminateProcess(GetCurrentProcess(), (UINT)code); abort(); }
void backtrace_log() {                     // host return addresses; tools/symbolize.sh names them
  void* p[40]; u16 n = RtlCaptureStackBackTrace(0, 40, p, nullptr); std::string t; u64 b = (u64)GetModuleHandleA(nullptr);
  for (u16 i = 0; i < n; ++i) if ((u64)p[i] - b < 0x10000000) { char x[20]; snprintf(x, sizeof x, " %llx", (unsigned long long)((u64)p[i] - b)); t += x; }
  host_log("  host backtrace:%s", t.c_str());
}
// Scripted pads (DW6_PAD2 for the second player): DW6_PAD="start@6000 a@8000+100 a@9000*1500": button@from_ms[+hold_ms][*repeat_every_ms]. lx-, lx+, ly-, ly+, rx-, ... push the sticks, name=value@ms changes a setting, lt and rt the triggers.
static void read_pad(PadInput* p, u32 player) {
  struct Key { u32 bit; float PadInput::*axis; float v; u64 at, hold, every; std::string set; }; static std::vector<Key> all[2]; static bool ready[2]; static const u64 t0 = plat_ticks(); auto& keys = all[player & 1];
  if (!ready[player & 1]) {
    ready[player & 1] = true; const char* e = getenv(player ? "DW6_PAD2" : "DW6_PAD"); std::string s = e ? e : ""; size_t i = 0;
    static const char* const n[] = {"a", "b", "x", "y", "lb", "rb", "back", "start", "ls", "rs", "up", "down", "left", "right"};
    while (i < s.size()) {
      size_t j = s.find(' ', i); if (j == std::string::npos) j = s.size(); std::string w = s.substr(i, j - i); i = j + 1; size_t q = w.find('@'); if (q == std::string::npos) continue;
      std::string b = w.substr(0, q); Key k{0, nullptr, 0, strtoull(w.c_str() + q + 1, nullptr, 10), 100, 0, b.find('=') == std::string::npos ? "" : b};
      if (size_t m = w.find('+', q); m != std::string::npos) k.hold = strtoull(w.c_str() + m + 1, nullptr, 10);
      if (size_t m = w.find('*', q); m != std::string::npos) k.every = strtoull(w.c_str() + m + 1, nullptr, 10);
      for (u32 x = 0; x < 14; ++x) if (b == n[x]) k.bit = 1u << x;
      if (b == "lx-" || b == "lx+") k.axis = &PadInput::lx; if (b == "ly-" || b == "ly+") k.axis = &PadInput::ly; if (b == "rx-" || b == "rx+") k.axis = &PadInput::rx; if (b == "ry-" || b == "ry+") k.axis = &PadInput::ry; if (b == "lt") k.axis = &PadInput::lt; if (b == "rt") k.axis = &PadInput::rt; k.v = b.back() == '-' ? -1.f : 1.f; keys.push_back(k);
    }
  }
  static u64 last[2] = {t0, t0}, ran[2] = {}; const u64 now = plat_ticks(); ran[player & 1] += std::min(now - last[player & 1], plat_tick_rate() / 10); last[player & 1] = now;   // a pause of the PC does not count, or the keys would come before their menu
  static const bool frames = getenv("DW6_FRAMES"); u64 t = frames ? (u64)g_presents * 1000 / 60 : ran[player & 1] * 1000 / plat_tick_rate();
  for (auto& k : keys) if (!k.set.empty() && t >= k.at) { size_t e = k.set.find('='); config_set(k.set.substr(0, e).c_str(), atoi(k.set.c_str() + e + 1)); host_log("test: %s", k.set.c_str()); k.set.clear(); }
  for (auto& k : keys) if (t >= k.at && (k.every ? (t - k.at) % k.every : t - k.at) < k.hold) { p->buttons |= k.bit; if (k.axis) p->*k.axis = k.v; }
}
void plat_rumble(float, u32, u32) {}
u32 plat_pads(PadInput* p) { for (u32 i = 0; i < kControllers; ++i) p[i] = PadInput{}; read_pad(&p[0], 0); read_pad(&p[1], 1); return getenv("DW6_PAD2") ? 3 : 1; }
void plat_controllers() { host_log("controller screen (Switch only)"); }
// DW6_FRAMES=1: tests without a limit of 60 pictures per second; the pad script counts pictures (60 are 1000 ms), so it works at any speed.
bool plat_vsync() { static const bool f = getenv("DW6_FRAMES"); if (f) return true; static const char* e = getenv("DW6_NOLIMIT"); static u64 t0 = GetTickCount64(); return e && GetTickCount64() - t0 > strtoull(e, nullptr, 10) * 1000; }   // measuring: full speed from that second on
void plat_frame() {}
static LONG WINAPI on_fault(EXCEPTION_POINTERS* e) {
  auto a = (u64)e->ExceptionRecord->ExceptionInformation[1];
  host_log("host fault %08lx at host rva %llx, data address %llx (guest %llx)", e->ExceptionRecord->ExceptionCode,
           (unsigned long long)((u64)e->ExceptionRecord->ExceptionAddress - (u64)GetModuleHandleA(nullptr)), (unsigned long long)a, (unsigned long long)(a - (u64)g_mem));
  backtrace_log();
  if (GuestThread* t = cur_thread()) guest_trap(&t->cpu, 0, "host fault (registers as of the last call)");
  plat_exit(4);
}
// A fault with a broken host stack never reaches the filter above, so faults inside the game's own code are caught first.
static LONG WINAPI on_first(EXCEPTION_POINTERS* e) {
  if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
  u64 at = (u64)e->ExceptionRecord->ExceptionAddress; HMODULE m = nullptr;
  GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)at, &m);
  if (m && m != GetModuleHandleA(nullptr)) { char n[260] = ""; GetModuleFileNameA(m, n, 260); host_log("access violation in %s+%llx, rsp %llx", n, (unsigned long long)(at - (u64)m), (unsigned long long)e->ContextRecord->Rsp); backtrace_log(); return EXCEPTION_CONTINUE_SEARCH; }
  host_log("access violation at %llx, rsp %llx rbp %llx", (unsigned long long)at, (unsigned long long)e->ContextRecord->Rsp, (unsigned long long)e->ContextRecord->Rbp); return on_fault(e);
}
// Debugging: a hardware watchpoint on four bytes of guest memory in every thread; the log names the first writers.
#include <tlhelp32.h>
static LONG WINAPI on_watch(EXCEPTION_POINTERS* e) {
  if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(e->ContextRecord->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
  static std::atomic<int> n{0}; e->ContextRecord->Dr6 = 0; if (n++ < 40) { u32 v = *(u32*)e->ContextRecord->Dr0; float f; memcpy(&f, &v, 4); host_log("watch: value %g, presents %u, host rva %llx", f, g_presents, (unsigned long long)(e->ContextRecord->Rip - (u64)GetModuleHandleA(nullptr))); backtrace_log(); }
  return EXCEPTION_CONTINUE_EXECUTION;
}
static DWORD WINAPI watch_thread(void* p) {
  AddVectoredExceptionHandler(1, on_watch); HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 t{}; t.dwSize = sizeof t;
  for (BOOL ok = Thread32First(s, &t); ok; ok = Thread32Next(s, &t)) if (t.th32OwnerProcessID == GetCurrentProcessId() && t.th32ThreadID != GetCurrentThreadId()) if (HANDLE h = OpenThread(THREAD_ALL_ACCESS, FALSE, t.th32ThreadID)) {
    SuspendThread(h); CONTEXT c{}; c.ContextFlags = CONTEXT_DEBUG_REGISTERS; GetThreadContext(h, &c); c.Dr0 = (u64)p; c.Dr6 = 0; c.Dr7 = 1 | 13u << 16; c.ContextFlags = CONTEXT_DEBUG_REGISTERS; SetThreadContext(h, &c); ResumeThread(h); CloseHandle(h); }
  CloseHandle(s); return 0;
}
void watch_memory(u32 a) { static bool once = false; if (once) return; once = true; host_log("watch: %08x", a); CloseHandle(CreateThread(nullptr, 0, watch_thread, g_mem + a, 0, nullptr)); }
static DWORD WINAPI audio_thread(void*) {   // silent: keeps the play cursors moving at the right speed; DW6_WAV=<file> writes the mix (16 bit stereo, 48 kHz, no header)
  static i16 b[480 * 2]; u64 t0 = plat_ticks(), n = 0; FILE* wav = getenv("DW6_WAV") ? fopen(getenv("DW6_WAV"), "wb") : nullptr;
  for (;;) { while ((plat_ticks() - t0) * 100 / plat_tick_rate() > n) { audio_mix(b, 480); ++n; if (wav) fwrite(b, 1, sizeof b, wav); } Sleep(5); }
}
void plat_audio_start() { static bool once = false; if (once) return; once = true; CloseHandle(CreateThread(nullptr, 0, audio_thread, nullptr, 0, nullptr)); }
// DW6_PROF=<s>: from that second on, sample the game thread about every millisecond; <write root>/prof.txt lists host addresses (tools/prof.py). DW6_PROF_WORKERS=1 samples
// every thread except the game thread instead.
static DWORD WINAPI profiler(void* main_thread) {
  static u32 hits[1 << 22]; u64 b = (u64)GetModuleHandleA(nullptr); u32 from = (u32)atoi(getenv("DW6_PROF")); u64 t0 = GetTickCount64(), last = t0; CONTEXT c; bool all = getenv("DW6_PROF_WORKERS"); std::vector<HANDLE> others;
  for (;;) {
    Sleep(1); u64 now = GetTickCount64(); if (now - t0 < from * 1000ull) continue;
    if (all && others.empty()) {
      HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 e{}; e.dwSize = sizeof e; DWORD me = GetCurrentThreadId(), game = GetThreadId(main_thread);
      for (BOOL more = Thread32First(snap, &e); more; more = Thread32Next(snap, &e)) if (e.th32OwnerProcessID == GetCurrentProcessId() && e.th32ThreadID != me && e.th32ThreadID != game) if (HANDLE h = OpenThread(THREAD_ALL_ACCESS, FALSE, e.th32ThreadID)) others.push_back(h);
      CloseHandle(snap);
    }
    for (HANDLE h : others.empty() ? std::vector<HANDLE>{main_thread} : others) {
      SuspendThread(h); c.ContextFlags = CONTEXT_CONTROL; bool ok = GetThreadContext(h, &c); ResumeThread(h);
      u64 o = ok ? c.Rip - b : 0; ++hits[o < 0x4000000 ? o >> 4 : 0];
    }
    if (now - last > 3000) { last = now; if (FILE* f = fopen((g_write + "prof.txt").c_str(), "w")) { for (u32 i = 0; i < 1 << 22; ++i) if (hits[i]) fprintf(f, "%x %u\n", i << 4, hits[i]); fclose(f); } }
  }
}
static DWORD WINAPI watchdog(void* p) { Sleep((DWORD)(size_t)p * 1000); if (getenv("DW6_STACK")) { trace_dump(); stack_dump_all(); } host_log("test time is over"); plat_exit(0); }
std::string plat_self() { const char* f = getenv("DW6_SELF"); return f ? f : ""; }   // to try the updater
int main(int argc, char** argv) {
  if (argc > 1) g_root = std::string(argv[1]) + "/";
  if (argc > 3) g_write = std::string(argv[3]) + "/";
  if (argc > 2) CreateThread(nullptr, 0, watchdog, (void*)(size_t)atoi(argv[2]), 0, nullptr);
  if (getenv("DW6_PROF")) { HANDLE m; DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m, 0, FALSE, DUPLICATE_SAME_ACCESS); CreateThread(nullptr, 0, profiler, m, 0, nullptr); }
  timeBeginPeriod(1); SetUnhandledExceptionFilter(on_fault); AddVectoredExceptionHandler(1, on_first);
  if (!load_image(g_root + "DW6_WIN.exe")) return 1;
  run_game(); return 0;
}
void plat_message(const char* text) { host_log("message: %s", text); }
std::string plat_assets() { return getenv("DW6_ASSETS") ? std::string(getenv("DW6_ASSETS")) + "/" : "build/romfs/"; }
bool plat_install(const std::string& f) { host_log("update: %s would be installed now", f.c_str()); return true; }
