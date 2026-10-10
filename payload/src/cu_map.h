/*
 * GC (GC 10.1.3 / Cyan Skillfish) banked register addresses, SMU-local.
 *
 * The SMU runs these as plain memory accesses (the GC block is mapped into the
 * SMU-local address space); the bank is chosen by writing GRBM_GFX_INDEX.
 */
#ifndef BC250_CU_MAP_H
#define BC250_CU_MAP_H

#define CU_GRBM_GFX_INDEX  0x01130800u  /* bank selector */
#define CU_CC              0x011089bcu  /* CC_GC_SHADER_ARRAY_CONFIG */
#define CU_USER            0x011089c0u  /* GC_USER_SHADER_ARRAY_CONFIG */
#define CU_SPI             0x0110935cu  /* SPI_PG_ENABLE_STATIC_WGP_MASK */
#define CU_RLC             0x0113b14cu  /* RLC_PG_ALWAYS_ON_WGP_MASK */

#define CU_BANKS           4u
#define CU_BANK_SEL(b)     (0x40000000u | (((b) / 2u) << 16) | (((b) % 2u) << 8))

/* Inactive CC field for an active WGP mask: CC = 0xFFFF0000 & ~(mask << 16). */
#define CU_CC_FROM_MASK(m) (0xffff0000u & ~(((unsigned)(m) & 0x1fu) << 16))

#endif /* BC250_CU_MAP_H */
