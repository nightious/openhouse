/* Firmware image for bank A, layout "valve" (src/banks.h; the Valve radios): after the bank's 4 KB header page.
   Started by the boot stub. RAM: all of it up to the crash record page (the SoftDevice is never enabled). */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x00041000, LENGTH = 0x00088000 - 0x00041000
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 0x0003E000
}
INCLUDE "nrf_common.ld"
