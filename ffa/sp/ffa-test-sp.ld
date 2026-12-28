/*
 * 全部放進同一個 section，讓轉出的二進位檔包含 .bss 的 0，且 _start 在最前面。
 * SP_BASE 由 edk2-build.sh 指定，等於 manifest 的 load-address；0x4000 是 entrypoint-offset。
 *
 * SPDX-License-Identifier: MIT
 */
ENTRY(_start)
SECTIONS
{
	. = SP_BASE + 0x4000;
	.text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.bss*) }
	/DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
