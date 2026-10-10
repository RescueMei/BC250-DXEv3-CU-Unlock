/*
 * Startup-footer entry glue for the CU payload.
 *
 * The DXE driver patches the firmware branch at SMU 0x2C28C to jump here; this
 * runs at GPU startup (before the GC masks are consumed), executes the C
 * cu_footer() operation, then returns to the firmware continuation 0x2C291.
 *
 * Register contract (mirrors the reference footer): the live a0-a7 are saved to
 * the payload scratch block and restored; a8-a15 are call-clobbered. A private
 * stack (in the scratch block) is used for the windowed call into C.
 */
#include "cu_layout.h"

    .section .literal, "a"
    .align  4
.Lsave:
    .word   CU_SAVE_ADDR
.Lstack:
    .word   CU_STACK_TOP

    .section .text.cu_entry, "ax"
    .literal_position
    .global cu_footer_entry
    .type   cu_footer_entry, @function
    .align  4
cu_footer_entry:
    l32r    a8, .Lsave
    s32i    a0, a8, 0
    s32i    a1, a8, 4
    s32i    a2, a8, 8
    s32i    a3, a8, 12
    s32i    a4, a8, 16
    s32i    a5, a8, 20
    s32i    a6, a8, 24
    s32i    a7, a8, 28

    l32r    a1, .Lstack
    call8   cu_footer

    l32r    a8, .Lsave
    l32i    a0, a8, 0
    l32i    a1, a8, 4
    l32i    a2, a8, 8
    l32i    a3, a8, 12
    l32i    a4, a8, 16
    l32i    a5, a8, 20
    l32i    a6, a8, 24
    l32i    a7, a8, 28

    movi    a13, 1
    s8i     a13, a7, 0x64
    j       0x2c291
    .size   cu_footer_entry, . - cu_footer_entry

/*
 * Tick-handler entry. The DXE driver installs this address into a free SMU
 * tick-handler slot so it can drive synchronous capture/restore through the
 * command block. Standard windowed entry (the tick runner calls via callx8).
 */
    .section .text.cu_service, "ax"
    .literal_position
    .global cu_service_entry
    .type   cu_service_entry, @function
    .align  4
cu_service_entry:
    entry   a1, 48
    call8   cu_service
    retw.n
    .size   cu_service_entry, . - cu_service_entry
