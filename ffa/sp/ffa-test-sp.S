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

/* 位址對應：虛擬位址等於實體位址，皆為 Normal、write-back、inner shareable */
#define PT_TABLE    0x3
#define PT_BLOCK    (0x1 | (3 << 8) | (1 << 10))
#define PT_NS       (1 << 5)                  /* 非安全世界的實體位址 */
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
	ldr	x1, =0x1005                     /* I、C、M */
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

	.section .data, "aw"
	.balign	4
released:
	.word	0
	.balign	4096
l1_table:                                       /* 每項 1 GB */
	.quad	l2_table + PT_TABLE
	.quad	0x40000000 + PT_BLOCK + PT_NS + PT_XN   /* QEMU 的 RAM；範圍要與 ffa-test-sp-mem.c 相同 */
	.balign	4096
l2_table:                                       /* 每項 2 MB，只對應本程式所在的安全世界記憶體 */
	.fill	SP_BASE >> 21, 8, 0
	.quad	SP_BASE + PT_BLOCK
	.balign	4096
	.space	4096
stack_top:
