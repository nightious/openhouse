/* Boot stub, layout "833_sd" (src/stub.c, src/banks.h; nRF52833 whose bootloader keeps S140 7.3.0: the SoftDevice
   area (0x1000-0x26FFF) is left alone): at the app start. Its payload (bank A's image, packed) goes in bank B's place,
   as in layout "sd": the 44 KB below bank A ran out once signed builds carry the signature check. A first install has
   nothing in bank B, and the first update overwrites the payload; the stub then finds no payload (its magic gone) and
   boots the newest bank as always. Its one board installs from UF2, which writes any address. */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x00027000, LENGTH = 0x00032000 - 0x00027000
  PAYLOAD (r) : ORIGIN = 0x00048000, LENGTH = 0x0005E000 - 0x00048000   /* bank B */
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 0x1E000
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
