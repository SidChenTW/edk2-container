/*
 * 全部放進同一個 section，讓轉出的二進位檔包含 .bss 的 0，且 _start 在最前面。
 * 位址必須等於 TF-A qemu 平台載入 BL32 的位址（BL32_BASE）。
 *
 * SPDX-License-Identifier: MIT
 */
ENTRY(_start)
SECTIONS
{
	. = 0x0e100000;
	.text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.bss*) }
	/DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
