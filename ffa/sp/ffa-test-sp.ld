/*
 * 程式碼與資料分開，才能設定不同的權限；範圍與 ffa-test-sp.S 的 l3_table 相同。
 * .bss 與 .data 放進同一個 section，讓轉出的二進位檔包含 .bss 的 0。
 * SP_BASE 由 edk2-build.sh 指定，等於 manifest 的 load-address；0x4000 是 entrypoint-offset。
 *
 * SPDX-License-Identifier: MIT
 */
ENTRY(_start)
SECTIONS
{
	. = SP_BASE + 0x4000;
	.text : { *(.text.entry) *(.text*) *(.rodata*) }
	ASSERT(. <= SP_BASE + 0x10000, "程式碼超出 l3_table 的範圍")
	. = SP_BASE + 0x10000;
	.data : { *(.data*) *(.bss*) }
	ASSERT(. <= SP_BASE + 0x20000, "資料超出 l3_table 的範圍")
	/DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
