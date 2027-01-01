/* FUN68 own firmware: runs behind the vendor IAP bootloader (0x08000000-0x08004FFF). */
ENTRY(Reset_Handler)

MEMORY
{
  HDR    (r)   : ORIGIN = 0x08005000, LENGTH = 0x200     /* "AT32F405 8KMKB  " checked by the bootloader */
  APP    (rx)  : ORIGIN = 0x08005200, LENGTH = 0x22E00   /* up to 0x08027FFF: the 70 pages the bootloader erases */
  RAM    (rwx) : ORIGIN = 0x20000000, LENGTH = 0xFF00
  NOINIT (rw)  : ORIGIN = 0x2000FF00, LENGTH = 0x100     /* boot guard, survives warm resets */
}

_estack = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS
{
  .app_header :
  {
    KEEP(*(.app_header))
    . = ORIGIN(HDR) + LENGTH(HDR);
  } > HDR = 0x00

  .isr_vector :
  {
    KEEP(*(.isr_vector))
  } > APP

  .text :
  {
    *(.rodata*.str1*) /* the texts first: the code names the packed ones by the low 16 bits of the address */
    ASSERT(. < 0x08010000, "the texts must lie in the first 64 KB");
    *(.text*)
    *(.rodata*)
    . = ALIGN(4);
  } > APP

  _sidata = LOADADDR(.data);
  .data :
  {
    _sdata = .;
    *(.data*)
    . = ALIGN(4);
    _edata = .;
  } > RAM AT > APP

  .bss (NOLOAD) :
  {
    _sbss = .;
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
  } > RAM
  /* all that is left is the stack. Saving the settings keeps two pages on it: with 1.7 KB left (a bench build with an
   * 8 KB log, 31.12) every save overwrote the USB state, the scan went on and the computer got no answer */
  ASSERT(_estack - _ebss >= 8K, "less than 8 KB left for the stack")

  .noinit (NOLOAD) :
  {
    *(.noinit*)
  } > NOINIT

  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
