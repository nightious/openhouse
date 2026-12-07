/* Firmware image for bank B, layout "valve" (src/banks.h; the Valve radios): after the bank's 4 KB header page.
   Ends at 0xD0000: the pages up to the pairing page (0xDF000) are left for Valve's stock app (src/banks.h). */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x00089000, LENGTH = 0x000D0000 - 0x00089000
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 0x0003E000
}
INCLUDE "nrf_common.ld"
