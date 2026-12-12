ENTRY(_start)
SECTIONS { . = 0x80008000; .text : { *(.text.start) *(.text*) } .rodata : { *(.rodata*) } .data : { *(.data*) } }
