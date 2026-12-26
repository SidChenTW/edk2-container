/*
 * 測試用 FF-A Secure Partition（S-EL1），由 TF-A 的 EL3 SPMC 啟動。
 * 收到 direct message 後把 x3 反相、其餘 payload 原樣送回，讓呼叫端確認訊息真的經過安全世界。
 * 只用暫存器、不碰記憶體，所以不需要 stack 與 MMU，多核心可共用同一份程式碼。
 *
 * SPDX-License-Identifier: MIT
 */

#define FFA_MSG_WAIT              0x8400006B
#define FFA_MSG_SEND_DIRECT_REQ   0x6F        /* 功能編號，SMC32 與 SMC64 共用 */
#define FFA_SECONDARY_EP_REGISTER 0xC4000087

	.section .text, "ax"
	.global _start
_start:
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
	and	w8, w0, #0xff
	cmp	w8, #FFA_MSG_SEND_DIRECT_REQ
	b.ne	wait

	add	w0, w0, #1              /* DIRECT_RESP 緊接在 DIRECT_REQ 之後，保留 SMC32/64 */
	ror	w1, w1, #16             /* 對調來源與目的 partition ID */
	mvn	x3, x3
	tbnz	w0, #30, 1f
	mov	w3, w3                  /* SMC32：只使用低 32 位元 */
1:	smc	#0                      /* 送出回應；返回時帶著下一則訊息 */
	b	message
