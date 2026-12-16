/* Included before every C file of the driver. Puts its code in the same locked
 * segment as velcore.asm: the driver runs where a page fault is fatal. The
 * linker script makes the data segment locked too. */
#pragma code_seg("_LTEXT", "LCODE")
