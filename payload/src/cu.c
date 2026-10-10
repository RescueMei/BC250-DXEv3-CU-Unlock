/*
 * BC-250 CU unlock - native Xtensa SMU payload.
 *
 * Invoked from the firmware GPU-startup footer (the DXE driver patches the
 * branch at 0x2C28C to jump to cu_footer_entry). It performs the GPU CU
 * operations driven by a command block in SMU SRAM:
 *
 *   capture  snapshot CC/SPI/RLC/USER for the four banks (factory state)
 *   apply    program the requested per-bank WGP masks (unlock)
 *   restore  write the captured registers back (factory default)
 *
 * The GC registers are plain SMU-local memory accesses; the bank is selected by
 * writing GRBM_GFX_INDEX. Integer-only, no libc, no float.
 */
#include "sram.h"
#include "cu_map.h"
#include "cu_layout.h"
#include "cu_state.h"

#define S ((volatile cu_state_t *)(GOV_SRAM_BASE + CU_STATE_BASE))

static void cu_select(unsigned bank)
{
    REG(unsigned, CU_GRBM_GFX_INDEX) = CU_BANK_SEL(bank);
}

static void cu_capture(void)
{
    unsigned b;
    for (b = 0; b < CU_BANKS; b++) {
        cu_select(b);
        S->cc[b]   = REG(unsigned, CU_CC);
        S->spi[b]  = REG(unsigned, CU_SPI);
        S->rlc[b]  = REG(unsigned, CU_RLC);
        S->user[b] = REG(unsigned, CU_USER);
    }
}

static void cu_apply(void)
{
    unsigned b;
    for (b = 0; b < CU_BANKS; b++) {
        unsigned m = S->masks[b] & 0x1fu;
        cu_select(b);
        REG(unsigned, CU_CC)  = CU_CC_FROM_MASK(m);
        REG(unsigned, CU_SPI) = m;
        REG(unsigned, CU_RLC) = m;
    }
}

static void cu_restore(void)
{
    unsigned b;
    for (b = 0; b < CU_BANKS; b++) {
        cu_select(b);
        REG(unsigned, CU_CC)   = S->cc[b];
        REG(unsigned, CU_SPI)  = S->spi[b];
        REG(unsigned, CU_RLC)  = S->rlc[b];
        REG(unsigned, CU_USER) = S->user[b];
    }
}

/*
 * Called from the GPU-startup footer on every boot. Idempotent: it only does
 * work when the DXE driver has requested it through the command block.
 */
void cu_footer(void)
{
    unsigned sel;

    if (S->magic != CU_MAGIC || S->version != CU_VERSION) {
        S->magic    = CU_MAGIC;
        S->version  = CU_VERSION;
        S->captured = 0;
        S->status   = 0;
        return;
    }

    sel = REG(unsigned, CU_GRBM_GFX_INDEX);   /* preserve the bank selector */

    S->status = 1;
    if (S->capture != 0 && S->captured == 0) {
        cu_capture();
        S->captured = 1;
        S->capture  = 0;
    }
    if (S->restore != 0) {
        cu_restore();
        S->restore = 0;
    } else if (S->enable != 0) {
        cu_apply();
    }

    REG(unsigned, CU_GRBM_GFX_INDEX) = sel;   /* restore the bank selector */
}

/*
 * Called from a tick-handler slot installed by the DXE driver. Services
 * synchronous capture/restore requests only (never applies the profile, which
 * the startup footer owns so it lands at the right point).
 */
void cu_service(void)
{
    unsigned sel;

    if (S->magic != CU_MAGIC || S->version != CU_VERSION) {
        S->magic    = CU_MAGIC;
        S->version  = CU_VERSION;
        S->captured = 0;
        S->status   = 0;
        return;
    }

    sel = REG(unsigned, CU_GRBM_GFX_INDEX);

    S->status = 1;
    if (S->capture != 0 && S->captured == 0) {
        cu_capture();
        S->captured = 1;
        S->capture  = 0;
    }
    if (S->restore != 0) {
        cu_restore();
        S->restore = 0;
    }

    REG(unsigned, CU_GRBM_GFX_INDEX) = sel;
}
