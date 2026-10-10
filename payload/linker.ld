/*
 * Linker script for the BC-250 CU-unlock SMU payload.
 *
 * The image is linked at a free SMU-SRAM address (verified all-zero before
 * injection by the DXE driver; the raw binary is copied verbatim there, so
 * image offset must equal the target address).
 *
 * cu_footer_entry (in .text.cu_entry) is the handler the DXE driver installs as
 * the 0x2C28C hook target. Literals are placed first (before the code) so the
 * assembler-generated l32r literal pool resolves cleanly.
 *
 * NOTE: the default base below must not collide with the SMU governor payload
 * (0x3AE00) / state (0x3C000). Confirm the free region for your firmware.
 */
ENTRY(cu_footer_entry)

SECTIONS
{
    . = 0x3C200;

    .text : {
        *(.literal)
        *(.literal.*)
        KEEP(*(.text.cu_entry))
        KEEP(*(.text.cu_service))
        *(.text)
        *(.text.*)
    }

    .rodata : ALIGN(4) {
        *(.rodata)
        *(.rodata.*)
    }

    .data : ALIGN(4) {
        *(.data)
        *(.data.*)
    }

    .bss : ALIGN(4) {
        *(.bss)
        *(.bss.*)
        *(COMMON)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.xtensa.info)
        *(.xt.prop*)
    }
}
