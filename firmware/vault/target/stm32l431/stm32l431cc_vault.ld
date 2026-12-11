/* STM32L431CCT6 Vault linker script.
 * Flash map (docs/protocols.md §4, knd/hw_config.hpp): firmware may only use
 * pages 0..59 (0x0800_0000..0x0801_DFFF, 120 KB). Pages 60..61 strike log,
 * 62..63 device config, 64..127 vault banks A/B: never linked into.
 * RAM: SRAM1 48 KB + SRAM2 16 KB are contiguous at 0x2000_0000 (64 KB). */

ENTRY(Reset_Handler)

MEMORY
{
  FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 120K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 64K
}

_estack = ORIGIN(RAM) + LENGTH(RAM);
_min_stack = 8K;

SECTIONS
{
  .isr_vector : ALIGN(4)
  {
    KEEP(*(.isr_vector))
  } > FLASH

  .text : ALIGN(4)
  {
    *(.text .text.*)
    *(.glue_7) *(.glue_7t) *(.eh_frame)
    KEEP(*(.init)) KEEP(*(.fini))
    *(.rodata .rodata.*)
    . = ALIGN(4);
  } > FLASH

  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
  .ARM.exidx : { __exidx_start = .; *(.ARM.exidx* .gnu.linkonce.armexidx.*) __exidx_end = .; } > FLASH

  .preinit_array : ALIGN(4)
  {
    __preinit_array_start = .;
    KEEP(*(.preinit_array*))
    __preinit_array_end = .;
  } > FLASH
  .init_array : ALIGN(4)
  {
    __init_array_start = .;
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array*))
    __init_array_end = .;
  } > FLASH
  .fini_array : ALIGN(4)
  {
    KEEP(*(SORT(.fini_array.*)))
    KEEP(*(.fini_array*))
  } > FLASH

  _sidata = LOADADDR(.data);
  .data : ALIGN(4)
  {
    _sdata = .;
    *(.data .data.*)
    . = ALIGN(4);
    _edata = .;
  } > RAM AT > FLASH

  .bss (NOLOAD) : ALIGN(4)
  {
    _sbss = .;
    __bss_start__ = _sbss;
    *(.bss .bss.*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
    __bss_end__ = _ebss;
  } > RAM

  /* No heap: the firmware never allocates. end/_end only for newlib stubs. */
  PROVIDE(end = _ebss);
  PROVIDE(_end = _ebss);

  ASSERT(_ebss + _min_stack <= _estack, "RAM overflow: less than 8 KB left for the stack")
  ASSERT(LOADADDR(.data) + SIZEOF(.data) <= 0x0801E000, "Firmware overflows pages 0..59 into the strike log")
}
