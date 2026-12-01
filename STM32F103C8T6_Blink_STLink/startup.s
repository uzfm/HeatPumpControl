.syntax unified
.cpu cortex-m3
.thumb
.section .isr_vector,"a",%progbits
.word 0x20002800
.word Reset_Handler
.rept 46
.word Default_Handler
.endr
.text
.thumb_func
.global Reset_Handler
Reset_Handler:
  ldr r0, =__bss_start__
  ldr r1, =__bss_end__
  movs r2, #0
0: cmp r0, r1
  bcs 2f
  str r2, [r0], #4
  b 0b
2:
  bl main
1: b 1b
.thumb_func
.global Default_Handler
Default_Handler:
  b Default_Handler
