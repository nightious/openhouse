/* Boot stub, layout "std" on UF2 boards (src/stub.c, src/banks.h): at the app start. Its payload (bank A's image, packed) sits in
   free flash past bank B, which no update ever writes (UF2 writes any address), so the stub keeps all the room beside
   it. The Nordic DFU boards of this layout use stub_std.ld (their bootloader writes one image from the app start). */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x00001000, LENGTH = 0x00010000 - 0x00001000
  PAYLOAD (r) : ORIGIN = 0x000D0000, LENGTH = 0x000EC000 - 0x000D0000   /* past bank B, below the pairing page */
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 0x3E000
}
ENTRY(stub_main)
SECTIONS
{
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) *(.rodata*) } > FLASH
  .payload : { KEEP(*(.payload)) } > PAYLOAD
  /DISCARD/ : { *(.data*) *(.bss*) *(.ARM.*) }
  __stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
