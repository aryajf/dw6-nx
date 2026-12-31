// The part of kernel32/user32/winmm/shell32/ole32 that DW6_WIN.exe imports, over the platform layer.
#include "host.h"
#include "mods.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#include <unistd.h>
#define make_dir(p) mkdir(p, 0777)
#define fseek64 fseeko
#define ftell64 ftello
#endif

GuestThread* thread_new();
void thread_begin(GuestThread* t, u32 stack);
void thread_main(GuestThread* t, u32 fn, u32 arg, u32 stack);

// ---- handles; one lock covers every waitable object, each waiting thread sleeps on its own condition variable
namespace {
enum Kind { kFile, kEvent, kSemaphore, kThread };
struct Waiter { std::condition_variable cv; bool hit = false; void wake() { hit = true; cv.notify_one(); } };
struct Object { Kind kind; int refs = 1; std::vector<Waiter*> waiters; bool signaled = false, manual = false; i32 count = 0, max = 0; FILE* f = nullptr; std::string path; u32 fn = 0, arg = 0, stack = 0, exit = 259; i32 prio = 0; int suspended = 0; bool started = false; GuestThread* th = nullptr; u64 virtual_size = 0; ModFile mod; std::mutex io; };
std::mutex g_m; constexpr u32 kHandles = 1 << 16; std::atomic<Object*> g_handles[kHandles]; u32 g_next = 64;   // handle = 4 * slot, looked up without the lock
u32 handle(Object* o) { std::lock_guard l(g_m); for (u32 n = 0; n < kHandles && g_handles[g_next]; ++n) if (++g_next == kHandles) g_next = 64;
  u32 h = g_next; g_handles[h] = o; if (++g_next == kHandles) g_next = 64; return h * 4; }
Object* get(u32 h) { return h & 3 || h / 4 >= kHandles ? nullptr : g_handles[h / 4].load(std::memory_order_acquire); }
void err(u32 e) { cur_thread()->last_error = e; }

bool try_take(Object* o) {
  switch (o->kind) {
    case kEvent: if (!o->signaled) return false; if (!o->manual) o->signaled = false; return true;
    case kSemaphore: if (o->count <= 0) return false; --o->count; return true;
    default: return o->signaled;
  }
}
struct Message { u32 id, w, l, window = 0; };
struct Queue { std::deque<Message> q; bool fresh = false; Waiter* waiter = nullptr; }; std::map<u32, Queue> g_queues;   // thread messages, by thread id
void signal(Object* o) { for (Waiter* w : o->waiters) w->wake(); }   // call with g_m held
// Waits for n handles; with a queue, also returns n when a message arrives.
// The game's workers use one auto-reset event for "start" and for "work is ready". If a new thread is slow to reach its first wait,
// the second signal would vanish in the first one and the game would wait for ever, so SetEvent lets new threads get that far.
std::atomic<u32> g_starting{0};
void settle(GuestThread* t) { if (t && !t->settled) { t->settled = true; --g_starting; } }
u32 wait_many(u32 n, u32 list, bool all, u32 ms, Queue* q = nullptr) {
  std::unique_lock l(g_m); Object* small[8]; std::vector<Object*> big; Object** v = small; if (n > 8) { big.resize(n); v = big.data(); }
  for (u32 i = 0; i < n; ++i) if (!(v[i] = get(rd<u32>(list + 4 * i)))) { err(6); return 0xFFFFFFFF; }
  u32 hit = 0;
  auto ready = [&] {
    if (q && q->fresh) { hit = n; return true; }
    if (!n) return false;
    if (!all) { for (u32 i = 0; i < n; ++i) if (try_take(v[i])) { hit = i; return true; } return false; }
    for (u32 i = 0; i < n; ++i) if (!(v[i]->kind == kSemaphore ? v[i]->count > 0 : v[i]->signaled)) return false;
    for (u32 i = 0; i < n; ++i) try_take(v[i]);
    return true;
  };
  bool now = ready(); settle(cur_thread());
  if (now) return hit;
  if (!ms) return 258;
  Waiter me; for (u32 i = 0; i < n; ++i) { ++v[i]->refs; v[i]->waiters.push_back(&me); } if (q) q->waiter = &me;
  bool got; auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms == 0xFFFFFFFF ? 0 : ms);
  for (;;) {
    me.hit = false; if ((got = ready())) break;
    if (ms == 0xFFFFFFFF) me.cv.wait(l, [&] { return me.hit; });
    else if (!me.cv.wait_until(l, until, [&] { return me.hit; })) { got = ready(); break; }
  }
  if (q) q->waiter = nullptr;
  for (u32 i = 0; i < n; ++i) { auto& w = v[i]->waiters; w.erase(std::find(w.begin(), w.end(), &me)); --v[i]->refs; }
  return got ? hit : 258;
}
void thread_entry(void* p) {
  Object* o = (Object*)p; thread_main(o->th, o->fn, o->arg, o->stack);
  settle(o->th); std::lock_guard l(g_m); o->exit = o->th->cpu.eax; o->signaled = true; signal(o);
}

// ---- paths: the game sees C:\DW6 (its folder) and C:\SAVE (documents)
std::string host_path(std::string p) {
  for (char& ch : p) if (ch == '\\') ch = '/';
  auto starts = [&](const char* s) { size_t n = strlen(s); if (p.size() < n) return false; for (size_t i = 0; i < n; ++i) if (tolower(p[i]) != tolower(s[i])) return false; return true; };
  if (starts("c:/save")) return plat_write_root() + "save" + p.substr(7);
  if (starts("c:/dw6")) p = p.substr(6);
  size_t k = p.find_first_not_of("./"); if (k == std::string::npos) return plat_root();
  return plat_root() + p.substr(p[0] == '.' && k == 1 ? 0 : k);
}
u64 filetime() { return (u64)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count() * 10 + 116444736000000000ull; }
void put_str(u32 p, const std::string& s) { memcpy(g_mem + p, s.c_str(), s.size() + 1); }
u32 perm_str(const std::string& s) { u32 p = guest_alloc((u32)s.size() + 1); put_str(p, s); return p; }
void systemtime(u32 p, bool local) {
  time_t t = time(nullptr); tm v = local ? *localtime(&t) : *gmtime(&t);
  u16 w[8] = {(u16)(v.tm_year + 1900), (u16)(v.tm_mon + 1), (u16)v.tm_wday, (u16)v.tm_mday, (u16)v.tm_hour, (u16)v.tm_min, (u16)v.tm_sec, 0}; memcpy(g_mem + p, w, 16);
}
}  // namespace

// ---- files
API(CreateFileA, 7) {
  std::string g = guest_str(a(0)), p = host_path(g); u32 access = a(1), disp = a(4); bool write = access & 0x40000000;
  FILE* f = nullptr;
  if (disp == 1) { if ((f = fopen(p.c_str(), "rb"))) { fclose(f); err(80); return 0xFFFFFFFF; } }
  if (disp == 1 || disp == 2) f = fopen(p.c_str(), "wb+");
  else { f = fopen(p.c_str(), write ? "rb+" : "rb"); if (f && disp == 5) { fclose(f); f = fopen(p.c_str(), "wb+"); } if (!f && disp == 4) f = fopen(p.c_str(), "wb+"); }
  if (!f) { host_log("open failed: %s", p.c_str()); err(2); return 0xFFFFFFFF; }
  Object* o = new Object{kFile}; o->f = f; o->path = p; o->signaled = true; if (mods_archive(p)) { fseek64(f, 0, SEEK_END); o->virtual_size = mods_open((u64)ftell64(f)); fseek64(f, 0, SEEK_SET); } err(0); return handle(o);
}
// The C library cuts every read into pieces of 1 KB, each a request to the file system of the console. Large ones go there whole.
static u32 read_file(FILE* f, u8* to, u32 n) {
#ifdef __SWITCH__
  if (n >= 4096) {
    fflush(f); long at = ftell(f); int fd = fileno(f); u32 k = 0; lseek(fd, at, SEEK_SET);
    while (k < n) { ssize_t r = read(fd, to + k, std::min(n - k, 1u << 20)); if (r <= 0) break; k += (u32)r; }
    fseek(f, at + (long)k, SEEK_SET); return k;
  }
#endif
  return (u32)fread(to, 1, n, f);
}
API(ReadFile, 5) {
  Object* o = get(a(0)); if (!o || !o->f) { err(6); return 0; }
  std::lock_guard l(o->io);
  if (u32 ov = a(4)) { fseek64(o->f, (i64)rd<u64>(ov + 8), SEEK_SET); wr<u32>(ov, 0); }
  if (o->virtual_size) { i64 at = ftell64(o->f); if (mods_read(o->mod, (u64)at, g_mem + a(1), a(2))) { fseek64(o->f, at + a(2), SEEK_SET); if (a(3)) wr<u32>(a(3), a(2)); if (a(4)) wr<u32>(a(4) + 4, a(2)); return 1; } }
  u32 n = read_file(o->f, g_mem + a(1), a(2)); if (a(3)) wr<u32>(a(3), n); if (a(4)) wr<u32>(a(4) + 4, n);
  return 1;
}
API(WriteFile, 5) {
  Object* o = get(a(0)); if (!o || !o->f) { if (a(3)) wr<u32>(a(3), a(2)); return 1; }
  std::lock_guard l(o->io); u32 n = (u32)fwrite(g_mem + a(1), 1, a(2), o->f); if (a(3)) wr<u32>(a(3), n); return n == a(2);
}
API(SetFilePointer, 4) {
  Object* o = get(a(0)); if (!o || !o->f) { err(6); return 0xFFFFFFFF; }
  std::lock_guard l(o->io); i64 d = a(2) ? (i64)(((u64)rd<u32>(a(2)) << 32) | a(1)) : (i64)(i32)a(1);
  if (fseek64(o->f, d, a(3) == 0 ? SEEK_SET : a(3) == 1 ? SEEK_CUR : SEEK_END)) { err(131); return 0xFFFFFFFF; }
  u64 r = (u64)ftell64(o->f); if (a(2)) wr<u32>(a(2), (u32)(r >> 32)); err(0); return (u32)r;
}
static u64 file_size(Object* o) { std::lock_guard l(o->io); i64 at = ftell64(o->f); fseek64(o->f, 0, SEEK_END); u64 n = (u64)ftell64(o->f); fseek64(o->f, at, SEEK_SET); return std::max(n, o->virtual_size); }
API(GetFileSize, 2) { Object* o = get(a(0)); if (!o || !o->f) { err(6); return 0xFFFFFFFF; } u64 n = file_size(o); if (a(1)) wr<u32>(a(1), (u32)(n >> 32)); err(0); return (u32)n; }
API(GetFileSizeEx, 2) { Object* o = get(a(0)); if (!o || !o->f) { err(6); return 0; } wr<u64>(a(1), file_size(o)); return 1; }
API(FlushFileBuffers, 1) { Object* o = get(a(0)); if (o && o->f) fflush(o->f); return 1; }
API(SetEndOfFile, 1) { return 1; }
API(CloseHandle, 1) {
  std::lock_guard l(g_m); Object* o = get(a(0)); if (!o) { err(6); return 0; }
  g_handles[a(0) / 4] = nullptr; if (--o->refs == 0 && o->kind == kFile) { fclose(o->f); o->mod.close(); delete o; } return 1;
}
API(DuplicateHandle, 7) { Object* o = get(a(1)); if (!o) { wr<u32>(a(3), a(1)); return 1; } { std::lock_guard l(g_m); ++o->refs; } wr<u32>(a(3), handle(o)); return 1; }
API(GetFileAttributesA, 1) { struct stat s; std::string p = host_path(guest_str(a(0))); while (p.size() > 1 && p.back() == '/') p.pop_back(); if (stat(p.c_str(), &s)) { err(2); return 0xFFFFFFFF; } return S_ISDIR(s.st_mode) ? 0x10 : 0x80; }
API(SetFileAttributesA, 2) { return 1; }
API(DeleteFileA, 1) { return remove(host_path(guest_str(a(0))).c_str()) == 0; }
API(GetFullPathNameA, 4) { std::string s = guest_str(a(0)); if (s.size() < 2 || s[1] != ':') s = "C:\\DW6\\" + s; if (s.size() + 1 > a(1)) return (u32)s.size() + 1; put_str(a(2), s); if (a(3)) wr<u32>(a(3), a(2) + (u32)s.rfind('\\') + 1); return (u32)s.size(); }
API(GetDriveTypeA, 1) { return 3; }
API(GetCurrentDirectoryA, 2) { put_str(a(1), "C:\\DW6"); return 6; }
API(SetCurrentDirectoryA, 1) { return 1; }
API(GetFileType, 1) { Object* o = get(a(0)); return o && o->kind == kFile ? 1 : 2; }
API(GetStdHandle, 1) { return 0x10 + (a(0) & 0xF); }
API(SetStdHandle, 2) { return 1; }
API(SetHandleCount, 1) { return a(0); }
API(SHGetSpecialFolderPathA, 4) { put_str(a(1), "C:\\SAVE"); return 1; }
API(SHCreateDirectoryExA, 3) { std::string p = host_path(guest_str(a(1))); for (size_t k = plat_write_root().size(); (k = p.find('/', k)) != std::string::npos; ++k) make_dir(p.substr(0, k).c_str()); return make_dir(p.c_str()) == 0 ? 0 : 183; }

// ---- synchronisation
API(CreateEventA, 4) { Object* o = new Object{kEvent}; o->manual = a(1); o->signaled = a(2); return handle(o); }
API(SetEvent, 1) {
  Object* o = get(a(0)); if (!o) return 0;
  for (u32 i = 0; i < 100 && g_starting; ++i) { { std::lock_guard l(g_m); if (!o->signaled || o->manual) break; } plat_sleep_ms(1); }
  std::lock_guard l(g_m); o->signaled = true; signal(o); return 1; }
API(ResetEvent, 1) { Object* o = get(a(0)); if (!o) return 0; std::lock_guard l(g_m); o->signaled = false; return 1; }
API(CreateSemaphoreA, 4) { Object* o = new Object{kSemaphore}; o->count = (i32)a(1); o->max = (i32)a(2); return handle(o); }
API(ReleaseSemaphore, 3) { Object* o = get(a(0)); if (!o) return 0; { std::lock_guard l(g_m); if (a(2)) wr<i32>(a(2), o->count); if (o->count + (i32)a(1) > o->max) { err(298); return 0; } o->count += (i32)a(1); signal(o); } return 1; }
API(WaitForSingleObject, 2) { IdleTimer w; return wait_many(1, a.sp, false, a(1)); }
API(WaitForMultipleObjects, 4) { IdleTimer w; return wait_many(a(0), a(1), a(2), a(3)); }
static Queue* my_queue() { std::lock_guard l(g_m); return &g_queues[cur_thread()->id]; }
API(MsgWaitForMultipleObjects, 5) { IdleTimer w; return wait_many(a(0), a(1), a(2), a(3), my_queue()); }
static std::atomic<u32>& at32(u32 p) { return *(std::atomic<u32>*)(g_mem + p); }
API(InitializeCriticalSection, 1) { memset(g_mem + a(0), 0, 24); wr<u32>(a(0) + 4, 0xFFFFFFFF); return 0; }
API(InitializeCriticalSectionAndSpinCount, 2) { memset(g_mem + a(0), 0, 24); wr<u32>(a(0) + 4, 0xFFFFFFFF); return 1; }
API(DeleteCriticalSection, 1) { return 0; }
// On x86 every locked instruction is a full barrier, and the game's job queues count on it. Acquire and release alone let a
// thread look at a flag before the other side can see its own write.
static void full() { std::atomic_thread_fence(std::memory_order_seq_cst); }
API(EnterCriticalSection, 1) {           // owner id at +12, recursion at +8
  u32 p = a(0), me = cur_thread()->id, z = 0;
  if (at32(p + 12).load(std::memory_order_relaxed) == me) { wr<u32>(p + 8, rd<u32>(p + 8) + 1); return 0; }
  for (u32 n = 0; !at32(p + 12).compare_exchange_weak(z, me, std::memory_order_acquire); z = 0) if (++n > 64) plat_yield(cur_thread() == g_main_thread);
  wr<u32>(p + 8, 1); full(); return 0;
}
API(TryEnterCriticalSection, 1) { u32 p = a(0), me = cur_thread()->id, z = 0; if (at32(p + 12) == me) { wr<u32>(p + 8, rd<u32>(p + 8) + 1); return 1; } if (!at32(p + 12).compare_exchange_strong(z, me)) return 0; wr<u32>(p + 8, 1); full(); return 1; }
API(LeaveCriticalSection, 1) { u32 p = a(0), n = rd<u32>(p + 8) - 1; wr<u32>(p + 8, n); if (!n) { full(); at32(p + 12).store(0, std::memory_order_release); full(); } return 0; }
API(InterlockedIncrement, 1) { full(); u32 v = at32(a(0)).fetch_add(1) + 1; full(); return v; }
API(InterlockedDecrement, 1) { full(); u32 v = at32(a(0)).fetch_sub(1) - 1; full(); return v; }
API(InterlockedExchange, 2) { full(); u32 v = at32(a(0)).exchange(a(1)); full(); return v; }
API(InterlockedExchangeAdd, 2) { full(); u32 v = at32(a(0)).fetch_add(a(1)); full(); return v; }

// ---- threads
static bool start(Object* o) { o->started = true; ++g_starting; return plat_thread(thread_entry, o); }
API(CreateThread, 6) {
  Object* o = new Object{kThread}; o->stack = a(1); o->fn = a(2); o->arg = a(3); o->th = thread_new(); o->suspended = (a(4) & 4) ? 1 : 0;
  if (a(5)) wr<u32>(a(5), o->th->id);
  u32 h = handle(o); host_log("thread %u: entry %08x%s", o->th->id, o->fn, o->suspended ? " (suspended)" : "");
  if (!o->suspended && !start(o)) host_log("thread start failed");
  return h;
}
API(ResumeThread, 1) { Object* o = get(a(0)); if (!o) return 0xFFFFFFFF; u32 n = (u32)o->suspended; if (n && --o->suspended == 0 && !o->started) start(o); return n; }
API(ExitThread, 1) { GuestThread* t = cur_thread(); t->cpu.eax = a(0); longjmp(t->exit_jump, 1); }
API(GetExitCodeThread, 2) { Object* o = get(a(0)); wr<u32>(a(1), o ? o->exit : 0); return o != nullptr; }
API(SetThreadPriority, 2) { if (Object* o = get(a(0))) o->prio = (i32)a(1); return 1; }
API(GetThreadPriority, 1) { Object* o = get(a(0)); return o ? (u32)o->prio : 0; }
API(SetThreadAffinityMask, 2) { return 1; }
API(GetCurrentThread, 0) { return 0xFFFFFFFE; }
API(GetCurrentThreadId, 0) { return cur_thread()->id; }
API(GetCurrentProcess, 0) { return 0xFFFFFFFF; }
API(GetCurrentProcessId, 0) { return 4; }
// The archive loader rests for up to 50 ms after every megabyte it reads (return address 402509): needless, so it only yields there.
API(Sleep, 1) { IdleTimer w; if (u32 ms = rd<u32>(a.sp - 4) == 0x402509 ? 0 : a(0)) plat_sleep_ms(ms); else plat_yield(cur_thread() == g_main_thread); return 0; }
static std::atomic<u32> g_tls{0};
API(TlsAlloc, 0) { return g_tls++; }
API(TlsFree, 1) { return 1; }
API(TlsGetValue, 1) { err(0); return a(0) < 128 ? cur_thread()->tls[a(0)] : 0; }
API(TlsSetValue, 2) { if (a(0) >= 128) return 0; cur_thread()->tls[a(0)] = a(1); return 1; }
API(GetLastError, 0) { return cur_thread()->last_error; }
API(SetLastError, 1) { err(a(0)); return 0; }

// ---- memory
API(HeapCreate, 3) { return 0x20; }
API(HeapDestroy, 1) { return 1; }
API(GetProcessHeap, 0) { return 0x20; }
API(HeapAlloc, 3) { return guest_alloc(a(2)); }
API(HeapFree, 3) { guest_free(a(2)); return 1; }
API(HeapSize, 3) { return guest_msize(a(2)); }
static u32 regrow(u32 p, u32 n) { if (!p) return guest_alloc(n); u32 old = guest_msize(p); if (n <= old) return p; u32 q = guest_alloc(n); if (q) { memcpy(g_mem + q, g_mem + p, old); guest_free(p); } return q; }
API(HeapReAlloc, 4) { if ((a(1) & 0x10) && a(3) > guest_msize(a(2))) return 0; return regrow(a(2), a(3)); }
API(GlobalAlloc, 2) { return guest_alloc(a(1)); }
API(GlobalFree, 1) { guest_free(a(0)); return 0; }
API(CoTaskMemAlloc, 1) { return guest_alloc(a(0)); }
API(CoTaskMemFree, 1) { guest_free(a(0)); return 0; }
API(VirtualAlloc, 4) { return a(0) ? a(0) : guest_alloc((a(1) + 0xFFFF) & ~0xFFFFu, 0x10000); }
API(VirtualFree, 3) { if (a(2) & 0x8000) guest_free(a(0)); return 1; }

// ---- time
API(QueryPerformanceCounter, 1) { wr<u64>(a(0), plat_ticks()); return 1; }
API(QueryPerformanceFrequency, 1) { wr<u64>(a(0), plat_tick_rate()); return 1; }
static u32 ms_now() { return (u32)(plat_ticks() / (plat_tick_rate() / 1000)); }
API(GetTickCount, 0) { return ms_now(); }
API(timeGetTime, 0) { return ms_now(); }
API(timeBeginPeriod, 1) { return 0; }
API(timeEndPeriod, 1) { return 0; }
API(GetSystemTimeAsFileTime, 1) { wr<u64>(a(0), filetime()); return 0; }
API(GetSystemTime, 1) { systemtime(a(0), false); return 0; }
API(GetLocalTime, 1) { systemtime(a(0), true); return 0; }
namespace { struct Timer { u32 id, ms, fn, user; bool periodic; std::atomic<bool> dead{false}; GuestThread* th; }; std::map<u32, Timer*> g_timers; u32 g_timer_id = 1; }
static void timer_loop(void* p) {
  Timer* t = (Timer*)p; thread_begin(t->th, 0);     // its stack stays: the callbacks run on it
  do { plat_sleep_ms(std::max(t->ms, 1u)); if (!t->dead) guest_call(t->fn, {t->id, 0, t->user, 0, 0}); } while (t->periodic && !t->dead);
}
API(timeSetEvent, 5) { Timer* t = new Timer{g_timer_id++, a(0), a(2), a(3), (a(4) & 1) != 0}; t->th = thread_new(); { std::lock_guard l(g_m); g_timers[t->id] = t; } host_log("timer %u: every %u ms, %08x flags %x", t->id, t->ms, t->fn, a(4)); plat_thread(timer_loop, t); return t->id; }
API(timeKillEvent, 1) { std::lock_guard l(g_m); auto i = g_timers.find(a(0)); if (i != g_timers.end()) { i->second->dead = true; g_timers.erase(i); } return 0; }

// ---- process, locale, C runtime start-up
API(GetVersionExA, 1) { u32 p = a(0); wr<u32>(p + 4, 5); wr<u32>(p + 8, 1); wr<u32>(p + 12, 2600); wr<u32>(p + 16, 2); wr<u8>(p + 20, 0); return 1; }
API(GetSystemInfo, 1) { u32 p = a(0); memset(g_mem + p, 0, 36); wr<u32>(p + 4, 4096); wr<u32>(p + 8, 0x10000); wr<u32>(p + 12, 0x7FFEFFFF); wr<u32>(p + 16, 7); wr<u32>(p + 20, 3); wr<u32>(p + 24, 586); wr<u32>(p + 28, 0x10000); return 0; }
API(GetStartupInfoA, 1) { memset(g_mem + a(0), 0, 68); wr<u32>(a(0), 68); return 0; }
API(GetCommandLineA, 0) { static u32 p = perm_str("\"C:\\DW6\\DW6_WIN.exe\""); return p; }
API(GetEnvironmentStringsW, 0) { static u32 p = guest_alloc(16); return p; }
API(FreeEnvironmentStringsW, 1) { return 1; }
API(GetEnvironmentStrings, 0) { static u32 p = guest_alloc(16); return p; }
API(FreeEnvironmentStringsA, 1) { return 1; }
API(SetEnvironmentVariableA, 2) { return 1; }
API(GetModuleFileNameA, 3) { put_str(a(1), "C:\\DW6\\DW6_WIN.exe"); return 18; }
API(GetModuleFileNameW, 3) { const char* s = "C:\\DW6\\DW6_WIN.exe"; for (u32 i = 0; i <= 18; ++i) wr<u16>(a(1) + 2 * i, (u16)s[i]); return 18; }
API(GetModuleHandleA, 1) { return a(0) ? 0x30 : kImageBase; }
API(LoadLibraryA, 1) { host_log("LoadLibraryA %s", guest_str(a(0)).c_str()); return 0x30; }
API(LoadLibraryW, 1) { return 0; }
API(FreeLibrary, 1) { return 1; }
API(GetProcAddress, 2) { std::string n = guest_str(a(1)); u32 h = host_lookup(n.c_str()); if (!strstr(n.c_str(), "codePointer")) host_log("GetProcAddress %s -> %08x", n.c_str(), h);
  return h; }
API(ExitProcess, 1) { host_log("ExitProcess %u", a(0)); plat_exit((int)a(0)); }
API(TerminateProcess, 2) { host_log("TerminateProcess %u", a(1)); plat_exit((int)a(1)); }
API(SetUnhandledExceptionFilter, 1) { return 0; }
API(UnhandledExceptionFilter, 1) { guest_trap(a.c, 0, "UnhandledExceptionFilter"); }
API(IsDebuggerPresent, 0) { return 0; }
API(RaiseException, 4) { host_log("RaiseException %08x", a(0)); guest_trap(a.c, 0, "RaiseException"); }
API(RtlUnwind, 4) { guest_trap(a.c, 0, "RtlUnwind"); }
API(OutputDebugStringA, 1) { host_log("game: %s", guest_str(a(0)).c_str()); return 0; }
API(GetACP, 0) { return 1252; }
API(GetOEMCP, 0) { return 437; }
API(GetCPInfo, 2) { memset(g_mem + a(1), 0, 20); wr<u32>(a(1), 1); wr<u8>(a(1) + 4, '?'); return 1; }
API(IsValidCodePage, 1) { return 1; }
API(GetLocaleInfoA, 4) { return 0; }
API(MultiByteToWideChar, 6) { u32 n = a(3) == 0xFFFFFFFF ? (u32)strlen((char*)g_mem + a(2)) + 1 : a(3); if (!a(5)) return n; n = std::min(n, a(5)); for (u32 i = 0; i < n; ++i) wr<u16>(a(4) + 2 * i, rd<u8>(a(2) + i)); return n; }
API(WideCharToMultiByte, 8) { u32 n = a(3); if (n == 0xFFFFFFFF) for (n = 1; rd<u16>(a(2) + 2 * (n - 1)); ++n) {} if (!a(5)) return n; n = std::min(n, a(5)); for (u32 i = 0; i < n; ++i) { u16 w = rd<u16>(a(2) + 2 * i); wr<u8>(a(4) + i, w < 256 ? (u8)w : '?'); } return n; }
static u16 ctype1(u32 ch) { u16 r = 0; if (ch < 128) { if (isupper((int)ch)) r |= 0x101; if (islower((int)ch)) r |= 0x102; if (isdigit((int)ch)) r |= 4; if (isspace((int)ch)) r |= 8; if (ispunct((int)ch)) r |= 0x10; if (iscntrl((int)ch)) r |= 0x20; if (ch == ' ' || ch == 9) r |= 0x40; if (isxdigit((int)ch)) r |= 0x80; } return r; }
API(GetStringTypeW, 4) { for (u32 i = 0, n = a(2); i < n; ++i) wr<u16>(a(3) + 2 * i, ctype1(rd<u16>(a(1) + 2 * i))); return 1; }
API(GetStringTypeA, 5) { for (u32 i = 0, n = a(3); i < n; ++i) wr<u16>(a(4) + 2 * i, ctype1(rd<u8>(a(2) + i))); return 1; }
template <typename T> static u32 lcmap(Args a) { u32 n = a(3); if (n == 0xFFFFFFFF) for (n = 1; rd<T>(a(2) + (n - 1) * sizeof(T)); ++n) {} if (!a(5)) return n; n = std::min(n, a(5)); for (u32 i = 0; i < n; ++i) { u32 ch = rd<T>(a(2) + i * sizeof(T)); if (ch < 128) ch = (a(1) & 0x200) ? (u32)toupper((int)ch) : (a(1) & 0x100) ? (u32)tolower((int)ch) : ch; wr<T>(a(4) + i * sizeof(T), (T)ch); } return n; }
API(LCMapStringW, 6) { return lcmap<u16>(a); }
API(LCMapStringA, 6) { return lcmap<u8>(a); }
API(lstrlenA, 1) { return a(0) ? (u32)strlen((char*)g_mem + a(0)) : 0; }
API(lstrcpyA, 2) { put_str(a(0), guest_str(a(1))); return a(0); }
API(MulDiv, 3) { i64 d = (i32)a(2); if (!d) return 0xFFFFFFFF; i64 p = (i64)(i32)a(0) * (i32)a(1); return (u32)((p + (((p < 0) == (d < 0)) ? d / 2 : -d / 2)) / d); }
API(GetConsoleMode, 2) { return 0; }
API(GetConsoleCP, 0) { return 437; }
API(GetConsoleOutputCP, 0) { return 437; }
API(WriteConsoleA, 5) { return 1; }
API(WriteConsoleW, 5) { return 1; }

// ---- one full-screen window
static u32 g_wndproc; static constexpr u32 kHwnd = 0x40;
API(RegisterClassExA, 1) { g_wndproc = rd<u32>(a(0) + 8); return 1; }
API(UnregisterClassA, 2) { return 1; }
API(GetClassInfoExA, 3) { return 0; }
API(CreateWindowExA, 12) { host_log("window \"%s\" %ux%u", guest_str(a(2)).c_str(), a(6), a(7)); u32 cs = guest_alloc(48); wr<u32>(cs, a(11)); if (g_wndproc) { guest_call(g_wndproc, {kHwnd, 0x81, 0, cs}); guest_call(g_wndproc, {kHwnd, 1, 0, cs}); guest_call(g_wndproc, {kHwnd, 0x1C, 1, 0}); guest_call(g_wndproc, {kHwnd, 6, 1, 0}); } return kHwnd; }
static bool g_closed = false;
API(DestroyWindow, 1) { if (g_closed) return 0; g_closed = true; host_log("window closed by the game"); if (g_wndproc) guest_call(g_wndproc, {kHwnd, 2, 0, 0}); return 1; }   // WM_DESTROY
API(DefWindowProcA, 4) { if (a(1) == 0x10) return api_DestroyWindow({a.c, a.sp}) * 0; return a(1) == 0x81; }
API(ShowWindow, 2) { return 1; }
API(SetWindowPos, 7) { return 1; }
API(SetWindowLongA, 3) { return 0; }
API(SetForegroundWindow, 1) { return 1; }
API(GetLastActivePopup, 1) { return a(0); }
API(FindWindowA, 2) { return 0; }
API(IsIconic, 1) { return 0; }
API(GetMenu, 1) { return 0; }
API(SetMenu, 2) { return 1; }
static void rect(u32 p) { wr<u32>(p, 0); wr<u32>(p + 4, 0); wr<u32>(p + 8, config_int("resolution") >= 1080 ? 1920 : 1280); wr<u32>(p + 12, config_int("resolution") >= 1080 ? 1080 : 720); }
API(GetWindowRect, 2) { rect(a(1)); return 1; }
API(GetClientRect, 2) { rect(a(1)); return 1; }
API(SetRect, 5) { for (u32 i = 0; i < 4; ++i) wr<u32>(a(0) + 4 * i, a(1 + i)); return 1; }
API(ClipCursor, 1) { return 1; }
API(SetCursor, 1) { return 0; }
API(LoadIconA, 2) { return 1; }
API(LoadCursorA, 2) { return 1; }
API(GetStockObject, 1) { return 1; }
API(GetSystemMetrics, 1) { bool hd = config_int("resolution") >= 1080; return a(0) == 0 ? (hd ? 1920 : 1280) : a(0) == 1 ? (hd ? 1080 : 720) : 0; }
API(MessageBoxA, 4) { host_log("message box: %s: %s", guest_str(a(2)).c_str(), guest_str(a(1)).c_str()); if ((a(3) & 15) == 4) return 6; trace_dump(); backtrace_log(); return 1; }   // a yes/no question is about leaving: yes
API(RegisterWindowMessageA, 1) { static u32 n = 0xC000; return n++; }
API(GetQueueStatus, 1) { return 0; }
// Thread messages. The sound library reports "stream finished" to its service threads this way.
static bool take_message(Queue* q, u32 out, u32 lo, u32 hi, bool remove) {
  std::lock_guard l(g_m); q->fresh = false;
  for (auto i = q->q.begin(); i != q->q.end(); ++i) if ((!lo && !hi) || (i->id >= lo && i->id <= hi) || i->id == 0x12) {
    u32 m[7] = {i->window, i->id, i->w, i->l, (u32)(plat_ticks() * 1000 / plat_tick_rate()), 0, 0}; memcpy(g_mem + out, m, 28); if (remove) q->q.erase(i); return true;
  }
  return false;
}
API(PeekMessageA, 5) { return take_message(my_queue(), a(0), a(2), a(3), a(4) & 1); }
API(GetMessageA, 4) {                      // the main thread has no window messages to wait for: it gets an empty one
  Queue* q = my_queue(); IdleTimer w;
  while (!take_message(q, a(0), a(2), a(3), true)) { if (cur_thread() == g_main_thread) { plat_sleep_ms(1); memset(g_mem + a(0), 0, 28); return 1; } wait_many(0, 0, false, 0xFFFFFFFF, q); }
  return rd<u32>(a(0) + 4) != 0x12;
}
API(TranslateMessage, 1) { return 0; }
API(DispatchMessageA, 1) { u32 p = a(0), m[4] = {rd<u32>(p), rd<u32>(p + 4), rd<u32>(p + 8), rd<u32>(p + 12)}; return m[0] == kHwnd && g_wndproc ? guest_call(g_wndproc, {m[0], m[1], m[2], m[3]}) : 0; }
static void post_main(Message m) { std::lock_guard l(g_m); Queue& q = g_queues[g_main_thread->id]; q.q.push_back(m); q.fresh = true; if (q.waiter) q.waiter->wake(); }
API(PostMessageA, 4) { if (a(0) == kHwnd) { host_log("window message %x", a(1)); post_main({a(1), a(2), a(3), kHwnd}); } return 1; }
API(PostThreadMessageA, 4) { std::lock_guard l(g_m); Queue& q = g_queues[a(0)]; if (q.q.size() > 4096) return 0; q.q.push_back({a(1), a(2), a(3)}); q.fresh = true; if (q.waiter) q.waiter->wake(); return 1; }
// The game cleans up after this and ends. Should that hang, the program ends anyway: everything worth keeping is saved by then.
API(PostQuitMessage, 1) { host_log("PostQuitMessage"); post_main({0x12, a(0), 0}); plat_thread([](void*) { plat_sleep_ms(6000); host_log("quit: clean-up took too long"); plat_exit(0); }, nullptr); return 0; }

// ---- COM
std::string file_path(const std::string& p) { return host_path(p); }
API(CoInitialize, 1) { return 0; }
API(CoUninitialize, 0) { return 0; }
API(CoFreeUnusedLibraries, 0) { return 0; }
void signal_event(u32 h) { if (Object* o = get(h)) { std::lock_guard l(g_m); o->signaled = true; signal(o); } }
API(CoCreateInstance, 5) { u32 g = a(0); if (rd<u32>(g) == 0x3901CC3F || rd<u32>(g) == 0x47D4D946) { wr<u32>(a(4), dsound_create()); return 0; }
  if (u32 o = movie_create(rd<u32>(g))) { wr<u32>(a(4), o); return 0; }
  host_log("CoCreateInstance {%08x-%04x-%04x}: not available", rd<u32>(g), rd<u16>(g + 4), rd<u16>(g + 6)); wr<u32>(a(4), 0); return 0x80040154; }
static u32 sys_alloc_string(Args a) { u32 n = 0; while (a(0) && rd<u16>(a(0) + 2 * n)) ++n; u32 p = guest_alloc(2 * n + 6); wr<u32>(p, 2 * n); if (a(0)) memcpy(g_mem + p + 4, g_mem + a(0), 2 * n); return p + 4; }
static ImportReg reg_ole2("OLEAUT32.dll#2", sys_alloc_string, 1);
static ImportReg reg_ole6("OLEAUT32.dll#6", [](Args a) -> u32 { if (a(0)) guest_free(a(0) - 4); return 0; }, 1);
