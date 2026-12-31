// Guest memory, image loader, indirect dispatch, threads.
#include <algorithm>
#include "host.h"
#ifdef __SWITCH__
#include <unistd.h>
#endif
thread_local u64 t_idle = 0;
#include <deque>
#include <map>
#include <mutex>
#include <unordered_map>

extern "C" { u8* g_mem; }
static thread_local GuestThread* t_thread;
static std::atomic<u32> g_next_tid{1000};

void host_log(const char* fmt, ...) {
  static std::mutex m; static FILE* f;
  std::lock_guard l(m);
  if (!f) {                                // the log of the session before stays as dw6-nx.old.log
    std::string p = plat_write_root() + "dw6-nx.log", old = plat_write_root() + "dw6-nx.old.log"; remove(old.c_str()); rename(p.c_str(), old.c_str()); f = fopen(p.c_str(), "w"); if (!f) f = stderr; }
  va_list ap; va_start(ap, fmt);
  fprintf(f, "[%8.3f %4u] ", (double)plat_ticks() / (double)plat_tick_rate(), t_thread ? t_thread->id : 0);
  vfprintf(f, fmt, ap); fputc('\n', f); fflush(f); va_end(ap);
#ifdef __SWITCH__
  fsync(fileno(f));                        // so that the log survives a crash
#endif
}

// ---- heap: address-ordered free map with coalescing; sizes are kept outside guest memory
namespace {
std::mutex g_heap_mutex;
std::map<u32, u32> g_free;                 // address -> size
std::unordered_map<u32, u32> g_used;
u32 g_low_water = 0xFFFFFFFF;
u64 g_free_bytes;
}
u32 guest_alloc(u32 size, u32 align, bool zero) {
  size = (std::max(size, 1u) + 15) & ~15u; align = std::max(align, 16u);
  u32 at = 0;
  {
    std::lock_guard l(g_heap_mutex);
    for (auto it = g_free.begin(); it != g_free.end(); ++it) {
      u32 p = (it->first + align - 1) & ~(align - 1), pad = p - it->first;
      if (it->second < pad || it->second - pad < size) continue;
      u32 base = it->first, left = it->second - pad - size;
      g_free.erase(it);
      if (pad) g_free[base] = pad;
      if (left) g_free[p + size] = left;
      g_used[p] = size; at = p; g_free_bytes -= size;
      if (g_free_bytes < g_low_water) g_low_water = (u32)g_free_bytes;
      break;
    }
  }
  if (!at) { host_log("guest heap: %u bytes refused, %u MB free", size, (u32)(g_free_bytes >> 20)); return 0; }
  if (zero) memset(g_mem + at, 0, size);
  return at;
}
u32 guest_msize(u32 p) { std::lock_guard l(g_heap_mutex); auto it = g_used.find(p); return it == g_used.end() ? 0 : it->second; }
void guest_free(u32 p) {
  if (!p) return;
  std::lock_guard l(g_heap_mutex);
  auto it = g_used.find(p);
  if (it == g_used.end()) return;
  u32 n = it->second; g_used.erase(it); g_free_bytes += n;
  auto nx = g_free.lower_bound(p);
  if (nx != g_free.end() && p + n == nx->first) { n += nx->second; nx = g_free.erase(nx); }
  if (nx != g_free.begin()) { auto pv = std::prev(nx); if (pv->first + pv->second == p) { pv->second += n; return; } }
  g_free[p] = n;
}
std::string guest_str(u32 p) { return p ? std::string((const char*)g_mem + p) : std::string(); }

// ---- host functions
namespace {
struct Host { std::string name; HostFn fn; u32 nargs; u64 calls; };
std::deque<Host>& hosts() { static std::deque<Host> v; return v; }   // stable addresses: host functions register more while they run
std::unordered_map<std::string, u32>& names() { static std::unordered_map<std::string, u32> m; return m; }
struct Fast { HostFn fn; u32 pop; Host* h; }; Fast g_fast[4096]; std::atomic<u32> g_fast_n{0}; bool g_count;
constexpr u32 kText0 = 0x401000, kText1 = 0x6E3000, kMod0 = 0xC01000, kMod1 = 0xC81000;   // the game, the module with the mod's features
}
extern "C" { GuestFn *g_direct, *g_direct2; }   // one slot per byte of .text, of the module's code
#ifdef __aarch64__
extern "C" void guest_enter(Cpu* c, GuestFn fn);
#else
static void guest_enter(Cpu* c, GuestFn fn) { fn(c); }
#endif
u32 host_register(const char* name, HostFn fn, u32 nargs) {
  auto it = names().find(name);
  if (it != names().end()) return it->second;
  u32 va = kImportBase + (u32)hosts().size() * 4;
  u32 n = (u32)hosts().size(); if (n >= 4096) { host_log("too many host functions"); plat_exit(3); }
  hosts().push_back({name, fn, nargs, 0}); names()[name] = va; g_fast[n] = {fn, 4 + 4 * nargs, &hosts().back()}; g_fast_n.store(n + 1, std::memory_order_release); return va;
}
u32 host_lookup(const char* name) { auto it = names().find(name); return it == names().end() ? 0 : it->second; }

// The last host calls of each thread, for trap reports. Threads never share a line here: this runs for every call out of translated code.
namespace {
struct Call { Host* h; u32 ret, value, arg[3]; }; struct alignas(64) Trace { u32 tid, at; Call call[24]; }; Trace g_trace[64];
}
void trace_dump() {                        // oldest first, repeats folded
  for (const Trace& t : g_trace) {
    const Call* last = nullptr; u32 same = 0;
    for (u32 i = 0; i < 24; ++i) {
      const Call& k = t.call[(t.at + i) % 24]; if (!k.h) continue;
      if (last && last->h == k.h && last->ret == k.ret) { ++same; continue; }
      if (same) host_log("    ... %u more", same);
      host_log("  %u: %s(%x, %x, %x) = %x  from %x", t.tid, k.h->name.c_str(), k.arg[0], k.arg[1], k.arg[2], k.value, k.ret); last = &k; same = 0;
    }
  }
}
void call_report(u32 frames) {             // DW6_CHECK=1: host calls per frame
  if (!g_count) { g_count = getenv("DW6_CHECK"); return; }
  std::vector<Host*> v; u64 all = 0; for (Host& h : hosts()) if (h.calls) { v.push_back(&h); all += h.calls; }
  std::sort(v.begin(), v.end(), [](Host* a, Host* b) { return a->calls > b->calls; }); std::string s;
  for (size_t i = 0; i < v.size() && i < 16; ++i) s += " " + v[i]->name + " " + std::to_string(v[i]->calls / frames);
  host_log("check: %u host calls per frame:%s", (u32)(all / frames), s.c_str()); for (Host* h : v) h->calls = 0;
}
void guest_dispatch(Cpu* c, u32 t) {
  if (t - kText0 < kText1 - kText0) { if (GuestFn f = g_direct[t - kText0]) return guest_enter(c, f); }
  else if (t - kMod0 < kMod1 - kMod0) { if (GuestFn f = g_direct2[t - kMod0]) return guest_enter(c, f); }
  else if (u32 n = (t - kImportBase) / 4; t >= kImportBase && n < g_fast_n.load(std::memory_order_acquire)) {
    const Fast& f = g_fast[n]; u32 sp = c->esp, ret = rd<u32>(sp);
    if (!f.fn) guest_trap(c, t, f.h->name.c_str());
    if (g_count) ++f.h->calls;
    u32 id = ((GuestThread*)c)->id; Trace& q = g_trace[id / 4 & 63]; Call& k = q.call[q.at]; q.tid = id; q.at = q.at == 23 ? 0 : q.at + 1;   // Cpu is the first member of GuestThread
    k = {f.h, ret, 0, {rd<u32>(sp + 4), rd<u32>(sp + 8), rd<u32>(sp + 12)}};
    u32 r = f.fn({c, sp + 4}); k.value = r; c->eax = r; c->esp = sp + f.pop; c->eip = ret; return;
  }
  guest_trap(c, t, "indirect target is not a known function");
}
void guest_cpuid(Cpu* c) {                 // a plain SSE2 processor
  if (c->eax == 0) { c->eax = 1; c->ebx = 0x756E6547; c->edx = 0x49656E69; c->ecx = 0x6C65746E; }
  else { c->eax = 0x6F6; c->ebx = 0; c->ecx = 0; c->edx = 0x07808111; }
}
void stack_dump(GuestThread* t) {           // return addresses as of the thread's last call out of translated code
  std::string s; u32 sp = t->cpu.esp;
  for (u32 p = sp, n = 0; p < kGuestSize - 4 && n < 40 && p < sp + 0x1000; p += 4) { u32 v = rd<u32>(p); if (v - kText0 < kText1 - kText0 || v - kMod0 < kMod1 - kMod0) { char b[16]; snprintf(b, sizeof b, " %x", v); s += b; ++n; } }
  host_log("  thread %u, code addresses on the stack:%s", t->id, s.c_str());
}
GuestThread* g_main_thread = nullptr;
void guest_trap(Cpu* c, u32 at, const char* why) {
  host_log("TRAP at %08x: %s", at, why);
  host_log("  eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x", c->eax, c->ecx, c->edx, c->ebx, c->esp, c->ebp, c->esi, c->edi);
  std::string s;
  for (u32 p = c->esp, n = 0; p < kGuestSize - 4 && n < 24 && p < c->esp + 0x800; p += 4) {
    u32 v = rd<u32>(p); if (v - kText0 < kText1 - kText0 || v - kMod0 < kMod1 - kMod0) { char b[16]; snprintf(b, sizeof b, " %x", v); s += b; ++n; }
  }
  host_log("  code addresses on the stack:%s", s.c_str());
  trace_dump(); backtrace_log(); plat_exit(3);
}

// ---- threads
GuestThread* cur_thread() { return t_thread; }
void thread_begin(GuestThread* t, u32 stack) {
  stack = std::max(stack, kGuestStack);
  t->stack_lo = guest_alloc(stack); t->cpu.esp = t->stack_lo + stack - 64;
  t->cpu.fcw = 0x27F; t->cpu.mxcsr = 0x1F80;
  u32 teb = guest_alloc(0x1000); t->cpu.fs_base = teb;
  wr<u32>(teb, 0xFFFFFFFF); wr<u32>(teb + 4, t->stack_lo + stack); wr<u32>(teb + 8, t->stack_lo); wr<u32>(teb + 0x18, teb); wr<u32>(teb + 0x24, t->id);
  t_thread = t;
}
static void thread_end(GuestThread* t) { guest_free(t->stack_lo); guest_free(t->cpu.fs_base); }
static std::mutex g_all_lock; static std::vector<GuestThread*> g_all;      // for stack_dump_all: threads are never freed
GuestThread* thread_new() { GuestThread* t = new GuestThread(); t->id = g_next_tid.fetch_add(4); std::lock_guard l(g_all_lock); g_all.push_back(t); return t; }
void stack_dump_all() { std::lock_guard l(g_all_lock); for (auto* t : g_all) stack_dump(t); }
void thread_main(GuestThread* t, u32 fn, u32 arg, u32 stack) {
  thread_begin(t, stack);
  if (!exit_point(t->exit_jump)) guest_call(fn, {arg});      // ExitThread lands here
  thread_end(cur_thread());
}
u32 guest_call(u32 fn, std::initializer_list<u32> args) {
  Cpu* c = &t_thread->cpu; u32 sp = c->esp, k = 0;
  c->esp -= 4 * (u32)args.size(); for (u32 v : args) wr<u32>(c->esp + 4 * k++, v);
  c->esp -= 4; wr<u32>(c->esp, 0xDEAD0000);
  guest_dispatch(c, fn); c->esp = sp; return c->eax;
}

// ---- image
bool load_image(const std::string& path) {
  FILE* f = fopen(path.c_str(), "rb"); if (!f) { host_log("cannot open %s", path.c_str()); return false; }
  std::vector<u8> d; fseek(f, 0, SEEK_END); d.resize((size_t)ftell(f)); fseek(f, 0, SEEK_SET);
  bool ok = fread(d.data(), 1, d.size(), f) == d.size(); fclose(f);
  auto u = [&](u32 o) { u32 v; memcpy(&v, &d[o], 4); return v; };
  if (!ok || d.size() < 0x1000) return false;
  u32 pe = u(0x3C);
  if (u(pe + 8) != 0x48B40000) { host_log("wrong DW6_WIN.exe build (%08x)", u(pe + 8)); return false; }
  g_mem = plat_reserve(kGuestSize); if (!g_mem) { host_log("no memory for the guest window"); return false; }
  g_free[kHeapBase] = kGuestSize - kHeapBase; g_free_bytes = kGuestSize - kHeapBase;
  memcpy(g_mem + kImageBase, d.data(), 0x1000);
  u32 n = u(pe + 6) & 0xFFFF, sec = pe + 24 + (u(pe + 20) & 0xFFFF);
  for (u32 i = 0; i < n; ++i, sec += 40) memcpy(g_mem + kImageBase + u(sec + 12), &d[u(sec + 20)], std::min(u(sec + 8), u(sec + 16)));
  u32 missing = 0;
  for (u32 im = kImageBase + u(pe + 24 + 104); rd<u32>(im + 12); im += 20) {
    std::string dll = guest_str(kImageBase + rd<u32>(im + 12));
    u32 ot = rd<u32>(im) ? rd<u32>(im) : rd<u32>(im + 16);
    for (u32 k = 0; u32 t = rd<u32>(kImageBase + ot + k); k += 4) {
      std::string nm = t >> 31 ? dll + "#" + std::to_string(t & 0xFFFF) : guest_str(kImageBase + t + 2);
      u32 h = host_lookup(nm.c_str());
      if (!h) { h = host_register(nm.c_str(), nullptr, 0); host_log("import not implemented: %s!%s", dll.c_str(), nm.c_str()); ++missing; }
      wr<u32>(kImageBase + rd<u32>(im + 16) + k, h);
    }
  }
  g_direct = (GuestFn*)calloc(kText1 - kText0, sizeof(GuestFn));
  g_direct2 = (GuestFn*)calloc(kMod1 - kMod0, sizeof(GuestFn));
  for (u32 i = 0; i < g_function_count; ++i) { u32 va = g_functions[i].va; (va >= kMod0 ? g_direct2[va - kMod0] : g_direct[va - kText0]) = g_functions[i].fn; }
  host_log("image loaded: %u functions, %u imports missing", g_function_count, missing);
  return true;
}
bool overhaul_start(); void launcher_run(); void plat_message(const char* text);
void run_game() {
  GuestThread* t = thread_new(); t->settled = true; thread_begin(t, 0x400000);  g_main_thread = t; launcher_run();
  if (!overhaul_start()) { plat_message("The folder mods is not complete.\nCopy output/switch/dw6-nx/mods to sdmc:/switch/dw6-nx/mods.\nDetails are in dw6-nx.log."); plat_exit(0); }
  u32 pe = rd<u32>(kImageBase + 0x3C);
  u32 entry = kImageBase + rd<u32>(kImageBase + pe + 40);
  host_log("entry %08x", entry); guest_call(entry, {}); host_log("entry returned %u", t->cpu.eax);
}
