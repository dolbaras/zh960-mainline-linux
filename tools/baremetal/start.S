	.arm
	.section .text.start
	.global _start
_start:
	cpsid	aif
	movw	sp, #0x0000
	movt	sp, #0x8010          @ стек 0x80100000
	bl	main
1:	b	1b
