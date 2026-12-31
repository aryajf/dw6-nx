// AArch64 only: crossings between host code (AAPCS64) and translated code, which keeps the guest registers in x19-x28.
// Compiled with GUEST_PINNED, like the generated files.
#include "guest_code.h"
#undef c
#undef guest_dispatch
#undef guest_trap
extern "C" { extern GuestFn *g_direct, *g_direct2; }            // one slot per byte of .text, see core.cpp
__attribute__((noinline)) static void to_host(u32 t) { guest_spill(); guest_dispatch(R_cpu, t); guest_fill(); }
void guest_dispatch_pinned(u32 t) {
  if (t - 0x401000u < 0x6E3000u - 0x401000u) if (GuestFn f = g_direct[t - 0x401000u]) return ((void (*)())f)();
  if (t - 0xC01000u < 0x80000u) if (GuestFn f = g_direct2[t - 0xC01000u]) return ((void (*)())f)();
  to_host(t);
}
void guest_trap_pinned(u32 at, const char* why) { guest_spill(); guest_trap(R_cpu, at, why); }
asm(R"(
  .text
  .align 4
  .global guest_enter
  .type guest_enter, %function
guest_enter:
  stp x29, x30, [sp, #-160]!
  mov x29, sp
  stp x19, x20, [sp, #16]
  stp x21, x22, [sp, #32]
  stp x23, x24, [sp, #48]
  stp x25, x26, [sp, #64]
  stp x27, x28, [sp, #80]
  mov x28, x0
  adrp x27, :got:g_mem
  ldr x27, [x27, #:got_lo12:g_mem]
  ldr x27, [x27]
  ldp w19, w20, [x28]
  ldp w21, w22, [x28, #8]
  ldp w23, w24, [x28, #16]
  ldp w25, w26, [x28, #24]
  blr x1
  stp w19, w20, [x28]
  stp w21, w22, [x28, #8]
  stp w23, w24, [x28, #16]
  stp w25, w26, [x28, #24]
  ldp x19, x20, [sp, #16]
  ldp x21, x22, [sp, #32]
  ldp x23, x24, [sp, #48]
  ldp x25, x26, [sp, #64]
  ldp x27, x28, [sp, #80]
  ldp x29, x30, [sp], #160
  ret
  .size guest_enter, .-guest_enter
)");
