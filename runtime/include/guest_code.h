// Conventions of the generated functions (tools/recomp/emit.py). SAVE and LOAD move a function's locals to and from the
// shared register state around calls: struct Cpu on the PC, real registers with GUEST_PINNED (see runtime/src/bridge_a64.cpp).
#pragma once
#include "guest.h"
extern "C" void guest_enter(Cpu* c, GuestFn fn);       // host -> pinned code
void guest_cpuid(Cpu*);
#ifdef GUEST_PINNED
#define HOT __attribute__((section(".text.hot.game")))
#define CPU
#define CPU_
#define c R_cpu
#define SG(r) R_##r = (u32)r;
#define LG(r) r = R_##r;
static inline void guest_spill() { Cpu* p = R_cpu; p->eax = R_eax; p->ecx = R_ecx; p->edx = R_edx; p->ebx = R_ebx; p->esp = R_esp; p->ebp = R_ebp; p->esi = R_esi; p->edi = R_edi; }
static inline void guest_fill() { Cpu* p = R_cpu; R_eax = p->eax; R_ecx = p->ecx; R_edx = p->edx; R_ebx = p->ebx; R_esp = p->esp; R_ebp = p->ebp; R_esi = p->esi; R_edi = p->edi; }
void guest_dispatch_pinned(u32 target);
[[noreturn]] void guest_trap_pinned(u32 at, const char* why);
#define guest_dispatch(p, t) guest_dispatch_pinned(t)
#define guest_trap(p, a, w) guest_trap_pinned(a, w)
#define guest_cpuid(p) (guest_spill(), guest_cpuid(p), guest_fill())
#define HOOKED(n) void hook_##n(Cpu*, GuestFn); static void t_##n(Cpu* p) { guest_enter(p, (GuestFn)o_##n); } void f_##n() { guest_spill(); hook_##n(R_cpu, t_##n); guest_fill(); }
#else
#define HOT
#define CPU Cpu* c
#define CPU_ c
#define SG(r) c->r = (u32)r;
#define LG(r) r = c->r;
#define HOOKED(n) void hook_##n(Cpu*, GuestFn); void f_##n(Cpu* c) { hook_##n(c, o_##n); }
#endif
#ifdef GUEST_PINNED
#define G(r) R_##r
#else
#define G(r) c->r
#endif
#define SX(k, part) c->x[k].part = x##k.part;
#define LX(k, part) x##k.part = c->x[k].part;
#ifdef GUEST_CHECK_RET
#define EIP c->eip = rd<u32>(esp);
#define RET(a) if (c->eip != (a)) guest_trap(c, (a), "return address");
#else
#define EIP
#define RET(a)
#endif
// Memory order between guest threads, see SYNC in emit.py. On x86 only the compiler has to keep the order.
#ifdef __aarch64__
#define ACQUIRE __asm__ volatile("dmb ishld" ::: "memory");
#define RELEASE __asm__ volatile("dmb ish" ::: "memory");
#else
#define ACQUIRE __asm__ volatile("" ::: "memory");
#define RELEASE ACQUIRE
#endif
