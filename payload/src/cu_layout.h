/*
 * Shared SMU-SRAM layout for the CU-unlock payload (C and assembly glue).
 *
 * The DXE driver injects the payload into this driver's lane of the canonical
 * shared SMU map (payload 0x3C000, state/scratch 0x3C400).  The command/scratch
 * block is a fixed SMU-SRAM address used by both the DXE driver and the payload.
 * The Xtensa toolchain cannot include the EDK2 shared header, so the constants
 * below mirror shared MeiMeiDXEv3SmuMap.h; the DXE side asserts the match.
 *
 * Block layout (at CU_STATE_ADDR):
 *   +0x000  save[8]     a0..a7 preserved by the startup-footer glue
 *   +0x040  stack[256]  stack used while the footer glue calls into C
 *   +0x140  cu_state_t  command block (see cu.c)
 */
#ifndef BC250_CU_LAYOUT_H
#define BC250_CU_LAYOUT_H

#ifndef CU_STATE_ADDR
#define CU_STATE_ADDR  0x0003C400u
#endif

#define CU_SAVE_OFF    0x000u
#define CU_SAVE_ADDR   (CU_STATE_ADDR + CU_SAVE_OFF)
#define CU_STACK_OFF   0x040u
#define CU_STACK_SIZE  0x100u
#define CU_STACK_TOP   (CU_STATE_ADDR + CU_STACK_OFF + CU_STACK_SIZE)
#define CU_STATE_OFF   0x140u
#define CU_STATE_BASE  (CU_STATE_ADDR + CU_STATE_OFF)

#endif /* BC250_CU_LAYOUT_H */
