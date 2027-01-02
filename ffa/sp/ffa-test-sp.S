/*
 * 測試用 FF-A Secure Partition（S-EL1），由 Hafnium 啟動。同一份程式碼編成兩個 Secure Partition，
 * 差別只有載入位址 SP_BASE（由 edk2-build.sh 指定）與各自的 manifest。
 * - 一般的 direct message：把 x3 反相、其餘 payload 原樣送回，讓呼叫端確認訊息真的經過安全世界。
 *   只用暫存器、不碰記憶體，所以多核心可共用同一份程式碼。
 * - x4 = SP_CMD_MEM_INVERT：x3 是共享記憶體的 handle，交給 ffa-test-sp-mem.c 處理，x3 送回結果。
 *   只有開機核心有 stack，其他核心會回 NOT_SUPPORTED。
 * - x4 = SP_CMD_GET_ID：x3 送回自己的 partition ID（向 Hafnium 查詢），x4 送回傳送端的 ID。
 * - x4 = SP_CMD_RELAY：由自己傳送 SP_CMD_GET_ID 給 x3 指定的 Secure Partition，把它的 x3、x4 送回。
 * - x4 = SP_CMD_HOLD：停在這裡，直到另一個核心送來 SP_CMD_RELEASE（x3 送回 1）或約 1 秒後逾時（x3 送回 0）。
 *   用來驗證多個核心能否同時在同一個 Secure Partition 內執行。
 * - x4 = SP_CMD_GET_ADDR：x3 送回測試資料 test_data 的位址。
 * - x4 = SP_CMD_READ、SP_CMD_WRITE：不經 FF-A，直接讀寫 x3 指定的位址，寫入的值在 x5。用來驗證記憶體隔離。
 *   x3 送回讀到的值，x4 送回 ACCESS_*，x5、x6 是被擋下時的 ESR_EL1 與 FAR_EL1。
 * - Direct message 2（FF-A 1.2）：把 payload x4-x17 全部反相送回。x2、x3 是服務的 UUID，
 *   Hafnium 會拒絕不屬於這個 partition 的 UUID；這裡只有一個服務，所以不用再比對。
 *
 * SPDX-License-Identifier: MIT
 */

#define FFA_ERROR                 0x60        /* 功能編號 */
#define FFA_ID_GET                0x84000069
#define FFA_MSG_WAIT              0x8400006B
#define FFA_MSG_SEND_DIRECT_REQ   0x6F        /* 功能編號，SMC32 與 SMC64 共用 */
#define FFA_MSG_SEND_DIRECT_REQ2  0x8D        /* 功能編號，只有 SMC64 */
#define FFA_SECONDARY_EP_REGISTER 0xC4000087
#define FFA_NOT_SUPPORTED         -1

/* 與 FfaTestSp.h 相同 */
#define SP_CMD_MEM_INVERT         0x4D454D31
#define SP_CMD_GET_ID             0x49444731
#define SP_CMD_RELAY              0x524C5931
#define SP_CMD_HOLD               0x484F4C31
#define SP_CMD_RELEASE            0x52454C31
#define SP_CMD_GET_ADDR           0x41445231
#define SP_CMD_READ               0x52454431
#define SP_CMD_WRITE              0x57524931

#define ACCESS_DONE               0           /* 存取完成 */
#define ACCESS_NOT_MAPPED         1           /* 自己的頁表就不允許，沒有測到 Hafnium 的隔離 */
#define ACCESS_BLOCKED            2           /* 自己的頁表允許，但存取時發生 data abort */

/* 兩個 Secure Partition 的載入位址，與 ffa-test-sp.dts、ffa-test-sp2.dts 相同 */
#define SP1_BASE    0x0e400000
#define SP2_BASE    0x0e600000

/* 位址對應：虛擬位址等於實體位址，皆為 Normal、write-back、inner shareable */
#define PT_TABLE    0x3
#define PT_BLOCK    (0x1 | (3 << 8) | (1 << 10))
#define PT_NS       (1 << 5)                  /* 非安全世界的實體位址 */
#define PT_PAGE     (0x3 | (3 << 8) | (1 << 10))
#define PT_RO       (1 << 7)                  /* 唯讀 */
#define PT_GP       (1 << 50)                 /* 間接跳躍只能到 BTI 指令（guarded page） */
#define PT_XN       (3 << 53)                 /* 不可執行 */

	.section .text.entry, "ax"
	.global _start
_start:
	adrp	x0, stack_top
	add	x0, x0, :lo12:stack_top
	mov	sp, x0
	bl	mmu_on
	bl	mem_init

	/* 登記其他核心的進入點，之後 PSCI CPU_ON 時 SPMC 會從這裡啟動它們。只有一個執行環境時會被拒絕，也不需要 */
	ldr	x0, =FFA_SECONDARY_EP_REGISTER
	adr	x1, secondary
	smc	#0
	b	wait

mmu_on:
	adr	x0, vectors
	msr	vbar_el1, x0
	/* 沒有 MMU 時記憶體存取不經過 cache，會讀不到 UEFI 剛寫入 cache 的資料 */
	ldr	x0, =0xff                       /* attribute 0：Normal write-back */
	msr	mair_el1, x0
	ldr	x0, =0x803520                   /* 4 GB 位址空間、4 KB 頁面、只用 TTBR0 */
	msr	tcr_el1, x0
	adrp	x0, l1_table
	msr	ttbr0_el1, x0
	isb
	tlbi	vmalle1
	dsb	nsh
	isb
	mrs	x0, sctlr_el1
	/* 啟用 PAuth。這個金鑰只來自計時器與位址，不是真正的亂數；產品要改用硬體亂數 */
	mrs	x1, cntvct_el0
	msr	apiakeylo_el1, x1
	eor	x1, x30, x1, ror #13
	msr	apiakeyhi_el1, x1
	ldr	x1, =0x80081005                 /* EnIA（PAuth）、WXN（可寫的記憶體一律不可執行）、I、C、M */
	orr	x0, x0, x1
	msr	sctlr_el1, x0
	isb
	ret

secondary:
	bl	mmu_on
wait:
	ldr	x0, =FFA_MSG_WAIT
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	mov	x4, xzr
	mov	x5, xzr
	mov	x6, xzr
	mov	x7, xzr
	smc	#0

message:
	and	w19, w0, #0xff          /* 不能用 x8-x17：direct message 2 用它們傳資料 */
	cmp	w19, #FFA_MSG_SEND_DIRECT_REQ2
	b.eq	message2
	cmp	w19, #FFA_MSG_SEND_DIRECT_REQ
	b.ne	wait

	add	w0, w0, #1              /* DIRECT_RESP 緊接在 DIRECT_REQ 之後，保留 SMC32/64 */
	ror	w1, w1, #16             /* 對調來源與目的 partition ID */

	ldr	x8, =SP_CMD_MEM_INVERT
	cmp	x4, x8
	b.eq	mem_command
	ldr	x8, =SP_CMD_GET_ID
	cmp	x4, x8
	b.eq	id_command
	ldr	x8, =SP_CMD_RELAY
	cmp	x4, x8
	b.eq	relay_command
	ldr	x8, =SP_CMD_HOLD
	cmp	x4, x8
	b.eq	hold_command
	ldr	x8, =SP_CMD_RELEASE
	cmp	x4, x8
	b.eq	release_command
	ldr	x8, =SP_CMD_GET_ADDR
	cmp	x4, x8
	b.eq	addr_command
	ldr	x8, =SP_CMD_READ
	cmp	x4, x8
	b.eq	read_command
	ldr	x8, =SP_CMD_WRITE
	cmp	x4, x8
	b.eq	write_command

	mvn	x3, x3
respond:
	tbnz	w0, #30, 1f
	mov	w3, w3                  /* SMC32：只使用低 32 位元 */
1:	smc	#0                      /* 送出回應；返回時帶著下一則訊息 */
	b	message

message2:
	add	w0, w0, #1              /* DIRECT_RESP2 緊接在 DIRECT_REQ2 之後 */
	ror	w1, w1, #16             /* 對調來源與目的 partition ID */
	mov	x2, xzr                 /* 回應的 x2、x3 必須為 0 */
	mov	x3, xzr
	.irp	n, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17
	mvn	x\n, x\n
	.endr
	smc	#0                      /* 送出回應；返回時帶著下一則訊息 */
	b	message

mem_command:
	mrs	x8, mpidr_el1
	tst	x8, #0xff               /* 執行環境的編號，0 是開機核心 */
	b.ne	2f
	mov	w19, w0
	mov	w20, w1
	mov	x0, x3                  /* handle */
	and	w1, w1, #0xffff         /* 對調後，低 16 位元是傳送端 ID */
	lsr	w2, w20, #16            /* 自己的 ID */
	bl	mem_invert
	sxtw	x3, w0
	mov	w0, w19
	mov	w1, w20
	b	3f
2:	mov	x3, #FFA_NOT_SUPPORTED
3:	mov	x2, xzr
	mov	x4, xzr
	mov	x5, xzr
	mov	x6, xzr
	mov	x7, xzr
	b	respond

id_command:
	mov	w19, w0
	mov	w20, w1
	ldr	x0, =FFA_ID_GET
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	mov	x4, xzr
	mov	x5, xzr
	mov	x6, xzr
	mov	x7, xzr
	smc	#0
	and	x3, x2, #0xffff
	and	x4, x20, #0xffff        /* 對調後，低 16 位元是傳送端 ID */
	b	relay_done

relay_command:
	mov	w19, w0
	mov	w20, w1
	sub	w0, w0, #1              /* 與收到的 DIRECT_REQ 相同 */
	bfxil	w1, w3, #0, #16         /* 傳送端是自己，目的是 x3 */
	mov	x2, xzr
	mov	x3, xzr
	ldr	x4, =SP_CMD_GET_ID
	mov	x5, xzr
	mov	x6, xzr
	mov	x7, xzr
	smc	#0
	and	w8, w0, #0xff
	cmp	w8, #FFA_ERROR
	b.ne	relay_done
	sxtw	x3, w2                  /* 對方沒有收到，送回 FF-A 錯誤碼 */
	mov	x4, xzr
relay_done:
	mov	w0, w19
	mov	w1, w20
	mov	x2, xzr
	mov	x5, xzr
	mov	x6, xzr
	mov	x7, xzr
	b	respond

hold_command:
	adrp	x8, released
	add	x8, x8, :lo12:released
	stlr	wzr, [x8]
	mrs	x9, cntfrq_el0
	isb
	mrs	x10, cntvct_el0
	add	x9, x9, x10             /* 1 秒後逾時 */
1:	ldar	w3, [x8]
	cbnz	w3, respond
	isb
	mrs	x10, cntvct_el0
	cmp	x10, x9
	b.lo	1b
	b	respond

release_command:
	adrp	x8, released
	add	x8, x8, :lo12:released
	mov	w9, #1
	stlr	w9, [x8]
	b	respond

addr_command:
	adrp	x3, test_data
	add	x3, x3, :lo12:test_data
	b	respond

	/* AT 指令只查自己的頁表（stage 1）。先確認它允許，之後的 data abort 才能歸因於 Hafnium 的頁表（stage 2） */
read_command:
	at	s1e1r, x3
	bl	check_stage1
	mov	x9, x3
	mov	x3, xzr
probe_read:
	ldr	x3, [x9]
	b	respond

write_command:
	mov	x10, x5
	at	s1e1w, x3
	bl	check_stage1
	mov	x9, x3
	mov	x3, xzr
probe_write:
	str	x10, [x9]
	b	respond

check_stage1:
	isb
	mrs	x8, par_el1
	mov	x4, #ACCESS_NOT_MAPPED
	mov	x5, xzr
	mov	x6, xzr
	tbnz	x8, #0, respond         /* PAR_EL1.F：轉換失敗 */
	mov	x4, #ACCESS_DONE
	ret

	/* 只處理 probe_read、probe_write 的 data abort：記錄原因並跳過該指令。其他例外都是程式錯誤，停住讓測試逾時 */
data_abort:
	mrs	x8, elr_el1
	adr	x9, probe_read
	cmp	x8, x9
	adr	x9, probe_write
	ccmp	x8, x9, #4, ne
	b.ne	.
	mov	x4, #ACCESS_BLOCKED
	mrs	x5, esr_el1
	mrs	x6, far_el1
	add	x8, x8, #4
	msr	elr_el1, x8
	eret

	.balign	2048
vectors:                                        /* 16 個進入點，每個 128 bytes */
	.rept	4
	b	.
	.balign	128
	.endr
	b	data_abort                      /* 目前 EL、SP_ELx 的同步例外 */
	.balign	128
	.rept	11
	b	.
	.balign	128
	.endr

	.section .data, "aw"
	.balign	8
test_data:
	.quad	0
	.balign	4
released:
	.word	0
	.balign	4096
l1_table:                                       /* 每項 1 GB */
	.quad	l2_table + PT_TABLE
	.quad	0x40000000 + PT_BLOCK + PT_NS + PT_XN   /* QEMU 的 RAM；範圍要與 ffa-test-sp-mem.c 相同 */
	.balign	4096
l2_table:                                       /* 每項 2 MB。兩個 Secure Partition 的記憶體都對應，才能測試直接存取對方時由 Hafnium 擋下 */
	.fill	SP1_BASE >> 21, 8, 0
	.if	SP_BASE == SP1_BASE
	.quad	l3_table + PT_TABLE
	.quad	SP2_BASE + PT_BLOCK + PT_XN
	.else
	.quad	SP1_BASE + PT_BLOCK + PT_XN
	.quad	l3_table + PT_TABLE
	.endif
	.balign	4096
l3_table:                                       /* 自己的記憶體，每項 4 KB。範圍與 ffa-test-sp.ld 相同，其餘不對應 */
	.fill	4, 8, 0
	.set	page, 0x4000
	.rept	12                              /* 程式碼：唯讀 */
	.quad	SP_BASE + page + PT_PAGE + PT_RO + PT_GP
	.set	page, page + 0x1000
	.endr
	.rept	16                              /* 資料與 stack：不可執行 */
	.quad	SP_BASE + page + PT_PAGE + PT_XN
	.set	page, page + 0x1000
	.endr
	.balign	4096
	.space	4096
stack_top:
