/*
 * STM32F103C8Tx linker script - rtos-avionics-data-monitor
 *
 * Memory map (RM0008 section 3.3, DS5319 table 2):
 *   Flash : 0x08000000, 64 KB  (STM32F103C8; many parts contain 128 KB but
 *                               only 64 KB is specified for the C8 - do not
 *                               rely on the upper half)
 *   SRAM  : 0x20000000, 20 KB
 *
 * Symbols required by startup_stm32f103xb.s:
 *   _estack, _sidata, _sdata, _edata, _sbss, _ebss
 *
 * Stack usage: the main stack (MSP) is used by main() before the scheduler
 * starts and by all interrupt handlers afterwards; task stacks are static
 * arrays inside .bss. There is no heap: FreeRTOS uses static allocation and
 * the application never calls malloc. _sbrk is intentionally not provided,
 * so any library function that needs a heap fails at link time instead of
 * at run time.
 */

ENTRY(Reset_Handler)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 64K
    RAM   (xrw) : ORIGIN = 0x20000000, LENGTH = 20K
}

_estack = ORIGIN(RAM) + LENGTH(RAM);   /* top of RAM, 8-byte aligned */
_Min_Main_Stack_Size = 0x400;          /* 1 KB for main() + nested ISRs */

SECTIONS
{
    .isr_vector :
    {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
        . = ALIGN(4);
    } > FLASH

    .text :
    {
        . = ALIGN(4);
        *(.text)
        *(.text*)
        *(.glue_7)
        *(.glue_7t)
        *(.eh_frame)
        KEEP(*(.init))
        KEEP(*(.fini))
        . = ALIGN(4);
        _etext = .;
    } > FLASH

    .rodata :
    {
        . = ALIGN(4);
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH

    .ARM :
    {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } > FLASH

    .preinit_array :
    {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array*))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } > FLASH

    .init_array :
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array*))
        PROVIDE_HIDDEN(__init_array_end = .);
    } > FLASH

    .fini_array :
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT(.fini_array.*)))
        KEEP(*(.fini_array*))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } > FLASH

    /* Initialised data: stored in flash, copied to RAM by the startup code */
    _sidata = LOADADDR(.data);

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    .bss :
    {
        . = ALIGN(4);
        _sbss = .;
        __bss_start__ = _sbss;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
        __bss_end__ = _ebss;
    } > RAM

    /* Not initialised at reset: holds the crash record across a reset */
    .noinit (NOLOAD) :
    {
        . = ALIGN(4);
        *(.noinit)
        *(.noinit*)
        . = ALIGN(4);
    } > RAM

    PROVIDE(end = .);
    PROVIDE(_end = .);

    /* Link-time check that the main stack still fits below _estack */
    ._main_stack_check (NOLOAD) :
    {
        . = ALIGN(8);
        . = . + _Min_Main_Stack_Size;
        . = ALIGN(8);
    } > RAM

    .ARM.attributes 0 : { *(.ARM.attributes) }
}
