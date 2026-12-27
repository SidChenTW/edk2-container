/*
 * 測試用 FF-A Secure Partition（S-EL1），由 TF-A 的 EL3 SPMC 啟動。
 * - 一般的 direct message：把 x3 反相、其餘 payload 原樣送回，讓呼叫端確認訊息真的經過安全世界。
 *   只用暫存器、不碰記憶體，所以多核心可共用同一份程式碼。
 * - x4 = SP_CMD_MEM_INVERT：x3 是共享記憶體的 handle，交給 ffa-test-sp-mem.c 處理，x3 送回結果。
 *   只有開機核心設定了 stack 與 MMU，其他核心會回 NOT_SUPPORTED。
 * - Direct message 2（FF-A 1.2）：x2、x3 是服務的 UUID，相符時把 payload x4-x17 全部反相送回；
 *   不符時 x4 回 NOT_SUPPORTED。TF-A 只轉送 UUID、不檢查，所以要自己比對。
 *
 * SPDX-License-Identifier: MIT
 */

#define FFA_MSG_WAIT              0x8400006B
#define FFA_MSG_SEND_DIRECT_REQ   0x6F        /* 功能編號，SMC32 與 SMC64 共用 */
#define FFA_MSG_SEND_DIRECT_REQ2  0x8D        /* 功能編號，只有 SMC64 */
#define FFA_SECONDARY_EP_REGISTER 0xC4000087
#define FFA_NOT_SUPPORTED         -1

#define SP_CMD_MEM_INVERT         0x4D454D31  /* 與 FfaMemShare.c 相同 */

/* ffa-test-sp.dts 的 uuid，每 8 個 byte 為 little-endian */
#define SP_UUID_LO                0xd5442f212ea912a2
#define SP_UUID_HI                0xd5b8971d171e91ae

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

	bl	mem_init

	/* 登記其他核心的進入點，之後 PSCI CPU_ON 時 SPMC 會從這裡啟動它們 */
	ldr	x0, =FFA_SECONDARY_EP_REGISTER
	adr	x1, wait
	smc	#0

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

	mvn	x3, x3
respond:
	tbnz	w0, #30, 1f
	mov	w3, w3                  /* SMC32：只使用低 32 位元 */
1:	smc	#0                      /* 送出回應；返回時帶著下一則訊息 */
	b	message

message2:
	add	w0, w0, #1              /* DIRECT_RESP2 緊接在 DIRECT_REQ2 之後 */
	ror	w1, w1, #16             /* 對調來源與目的 partition ID */
	ldr	x19, =SP_UUID_LO
	ldr	x20, =SP_UUID_HI
	cmp	x2, x19
	ccmp	x3, x20, #0, eq         /* 前半相符才比對後半 */
	mov	x2, xzr                 /* 回應的 x2、x3 必須為 0 */
	mov	x3, xzr
	b.ne	4f
	.irp	n, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17
	mvn	x\n, x\n
	.endr
	b	5f
4:	mov	x4, #FFA_NOT_SUPPORTED
	.irp	n, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17
	mov	x\n, xzr
	.endr
5:	smc	#0                      /* 送出回應；返回時帶著下一則訊息 */
	b	message

mem_command:
	mrs	x8, sctlr_el1
	tbz	x8, #0, 2f              /* MMU 沒開，不是開機核心 */
	mov	w19, w0
	mov	w20, w1
	mov	x0, x3                  /* handle */
	and	w1, w1, #0xffff         /* 對調後，低 16 位元是傳送端 ID */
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

	.section .data, "aw"
	.balign	4096
l1_table:                                       /* 每項 1 GB */
	.quad	l2_table + PT_TABLE
	.quad	0x40000000 + PT_BLOCK + PT_NS + PT_XN   /* QEMU 的 RAM；範圍要與 ffa-test-sp-mem.c 相同 */
	.balign	4096
l2_table:                                       /* 每項 2 MB，只對應本程式所在的安全世界記憶體 */
	.fill	0x0e000000 >> 21, 8, 0
	.quad	0x0e000000 + PT_BLOCK
	.balign	4096
	.space	4096
stack_top:
