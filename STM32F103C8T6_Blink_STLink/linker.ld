MEMORY { FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 32K
          RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 10K }
SECTIONS { .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
           .text : { *(.text*) *(.rodata*) } > FLASH
           .data : { *(.data*) } > RAM AT > FLASH
           .bss : { __bss_start__ = .; *(.bss*) *(COMMON) __bss_end__ = .; } > RAM }
