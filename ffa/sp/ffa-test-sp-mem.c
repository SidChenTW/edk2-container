/*
 * 記憶體分享的接收端：取得（retrieve）UEFI 分享的記憶體、把內容反相，再歸還（relinquish）。
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>

#define FFA_ERROR               0x84000060
#define FFA_RX_RELEASE          0x84000065
#define FFA_RXTX_MAP            0xC4000066
#define FFA_MEM_RETRIEVE_REQ    0x84000074
#define FFA_MEM_RETRIEVE_RESP   0x84000075
#define FFA_MEM_RELINQUISH      0x84000076

#define FFA_INVALID_PARAMETERS  -2

#define SP_ID                   0x8001          /* spmc.dts 的 vm1 */
#define PAGE_SIZE               4096

/* ffa-test-sp.S 的 l1_table 對應的非安全世界記憶體 */
#define NS_RAM_BASE             0x40000000ULL
#define NS_RAM_END              0x80000000ULL

#define MEM_ATTR_NORMAL_WB_ISH  0x2f            /* Normal、write-back、inner shareable */
#define MEM_PERM_RW             0x02            /* 分享時不可指定執行權限，由 SPMC 決定 */
#define MEM_FLAG_SHARE          (1 << 3)

/* FF-A v1.1 的 memory transaction descriptor，後面接著接收端清單 */
struct mem_transaction {
	uint16_t sender_id;
	uint16_t attributes;
	uint32_t flags;
	uint64_t handle;
	uint64_t tag;
	uint32_t receiver_size;
	uint32_t receiver_count;
	uint32_t receiver_offset;
	uint32_t reserved[3];
};

struct mem_receiver {
	uint16_t id;
	uint8_t permissions;
	uint8_t flags;
	uint32_t region_offset;         /* mem_region 相對於 mem_transaction 開頭的位置 */
	uint64_t reserved;
};

struct mem_region {
	uint32_t page_count;
	uint32_t range_count;
	uint64_t reserved;
	struct {
		uint64_t address;
		uint32_t page_count;
		uint32_t reserved;
	} range[];
};

struct mem_relinquish {
	uint64_t handle;
	uint32_t flags;
	uint32_t endpoint_count;
	uint16_t endpoint[1];
};

static uint8_t rx[PAGE_SIZE] __attribute__((aligned(PAGE_SIZE)));
static uint8_t tx[PAGE_SIZE] __attribute__((aligned(PAGE_SIZE)));

/* 發出 FF-A 呼叫，回傳 w0 */
static uint32_t ffa_call(uint64_t fid, uint64_t a1, uint64_t a2, uint64_t a3)
{
	register uint64_t x0 __asm__("x0") = fid;
	register uint64_t x1 __asm__("x1") = a1;
	register uint64_t x2 __asm__("x2") = a2;
	register uint64_t x3 __asm__("x3") = a3;
	register uint64_t x4 __asm__("x4") = 0;
	register uint64_t x5 __asm__("x5") = 0;
	register uint64_t x6 __asm__("x6") = 0;
	register uint64_t x7 __asm__("x7") = 0;

	__asm__ volatile("smc #0"
			 : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3),
			   "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
			 :
			 : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
			   "x16", "x17", "memory");
	return (uint32_t)x0;
}

/* 開機時登記 RX/TX buffer。失敗時不必處理，之後的 retrieve 會回報錯誤 */
void mem_init(void)
{
	ffa_call(FFA_RXTX_MAP, (uintptr_t)tx, (uintptr_t)rx, 1);
}

/* 把 RX buffer 描述的每一段記憶體反相 */
static int invert_region(void)
{
	const struct mem_transaction *mem = (const void *)rx;
	const struct mem_receiver *receiver = (const void *)(rx + mem->receiver_offset);
	const struct mem_region *region = (const void *)(rx + receiver->region_offset);

	/* 位址由非安全世界提供。先全部檢查，避免只改了一部分才發現有問題 */
	for (uint32_t i = 0; i < region->range_count; i++) {
		uint64_t start = region->range[i].address;
		uint64_t size = (uint64_t)region->range[i].page_count * PAGE_SIZE;

		if (start < NS_RAM_BASE || start >= NS_RAM_END || size > NS_RAM_END - start)
			return FFA_INVALID_PARAMETERS;
	}

	for (uint32_t i = 0; i < region->range_count; i++) {
		volatile uint64_t *data = (volatile uint64_t *)region->range[i].address;
		uint64_t count = (uint64_t)region->range[i].page_count * PAGE_SIZE / sizeof(*data);

		for (uint64_t j = 0; j < count; j++)
			data[j] = ~data[j];
	}
	return 0;
}

/* 處理 SP_CMD_MEM_INVERT。成功回傳 0，否則回傳 FF-A 錯誤碼 */
int mem_invert(uint64_t handle, uint16_t sender_id)
{
	struct mem_transaction *mem = (void *)tx;
	struct mem_receiver *receiver = (void *)(mem + 1);
	struct mem_relinquish *relinquish = (void *)tx;
	uint32_t size = sizeof(*mem) + sizeof(*receiver);
	int status;

	/* 1. 取得記憶體。SPMC 會核對 handle、傳送端與接收端，再把位址寫進 RX buffer */
	*mem = (struct mem_transaction) {
		.sender_id = sender_id,
		.attributes = MEM_ATTR_NORMAL_WB_ISH,
		.flags = MEM_FLAG_SHARE,
		.handle = handle,
		.receiver_size = sizeof(*receiver),
		.receiver_count = 1,
		.receiver_offset = sizeof(*mem),
	};
	*receiver = (struct mem_receiver) {
		.id = SP_ID,
		.permissions = MEM_PERM_RW,
	};
	if (ffa_call(FFA_MEM_RETRIEVE_REQ, size, size, 0) != FFA_MEM_RETRIEVE_RESP)
		return FFA_INVALID_PARAMETERS;

	/* 2. 使用記憶體，然後交還 RX buffer，下次 retrieve 才能再用 */
	status = invert_region();
	ffa_call(FFA_RX_RELEASE, 0, 0, 0);

	/* 3. 歸還記憶體，UEFI 才能收回 */
	*relinquish = (struct mem_relinquish) {
		.handle = handle,
		.endpoint_count = 1,
		.endpoint = { SP_ID },
	};
	if (ffa_call(FFA_MEM_RELINQUISH, 0, 0, 0) == FFA_ERROR)
		return FFA_INVALID_PARAMETERS;
	return status;
}
