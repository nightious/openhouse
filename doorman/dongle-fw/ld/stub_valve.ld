/* Boot stub, layout "valve" (src/stub.c, src/banks.h; the Valve radios: Index HMD and NekoVR receiver, S140 6.1.1 and
   Valve's serial-DFU bootloader): at the app start (0x26000), followed by its payload (bank A's image). Valve's bootloader
   installs and checks only this image, so it must end below bank A, and the banks never touch it: the linker checks. */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x00026000, LENGTH = 0x00040000 - 0x00026000
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 0x3E000
}
ENTRY(stub_main)
SECTIONS
{
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) *(.rodata*) } > FLASH
  .payload : { KEEP(*(.payload)) } > FLASH
  /DISCARD/ : { *(.data*) *(.bss*) *(.ARM.*) }
  __stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
