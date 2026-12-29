/** @file
  只給 StandaloneMmCore 使用的 ArmSvcLib。

  StandaloneMM 拒絕請求時（例如緩衝區位址錯誤），EDK2 用 FFA_ERROR 回覆。初始化完成後 Hafnium 不接受這個呼叫，
  會直接回傳錯誤；EDK2 又把它當成下一個請求而拒絕，如此無限重複，呼叫端的核心就不會返回。
  這裡把它換成 direct message 的回覆，錯誤碼放在 x3（成功時 x3 是 ARM_FID_SPM_MM_SP_EVENT_COMPLETE）。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmSvcLib.h>

VOID
StmmRawSvc (
  IN OUT ARM_SVC_ARGS  *Args
  );

// 初始化完成，開始接收請求。EDK2 重新定位自己之前也會呼叫 ArmCallSvc()，當時資料區還是唯讀，所以在這之前不可寫入變數
STATIC BOOLEAN  mReady;

// 正在處理的請求的 x0 與 x1
STATIC UINTN  mRequestId;
STATIC UINTN  mRequestEndpoints;

/**
  把 FFA_ERROR 換成 Hafnium 接受的呼叫。

  @param[in, out] Args  EDK2 要送出的 FFA_ERROR，x2 是錯誤碼
**/
STATIC
VOID
ReplaceError (
  IN OUT ARM_SVC_ARGS  *Args
  )
{
  UINTN  Error;

  Error      = Args->Arg2;
  Args->Arg1 = 0;
  Args->Arg2 = 0;

  // stmm.dts 的 messaging-method 只允許這兩種請求
  if (mRequestId == ARM_FID_FFA_MSG_SEND_DIRECT_REQ_AARCH64) {
    Args->Arg0 = ARM_FID_FFA_MSG_SEND_DIRECT_RESP_AARCH64;
  } else if (mRequestId == ARM_FID_FFA_MSG_SEND_DIRECT_REQ_AARCH32) {
    Args->Arg0 = ARM_FID_FFA_MSG_SEND_DIRECT_RESP_AARCH32;
  } else {
    // 不是請求（例如非安全世界呼叫 FFA_RUN），沒有人在等回覆，繼續等待下一個
    Args->Arg0 = ARM_FID_FFA_WAIT;
    return;
  }

  // 回覆時，傳送端與接收端對調
  Args->Arg1 = ((mRequestEndpoints & 0xffff) << 16) | ((mRequestEndpoints >> 16) & 0xffff);
  Args->Arg3 = Error;
}

/**
  與 EDK2 的 ArmCallSvc() 相同，另外處理 FFA_ERROR。

  @param[in, out] Args  SVC 的參數與回傳值
**/
VOID
ArmCallSvc (
  IN OUT ARM_SVC_ARGS  *Args
  )
{
  BOOLEAN  EndOfRequest;

  if (mReady && (Args->Arg0 == ARM_FID_FFA_ERROR)) {
    ReplaceError (Args);
  }

  // 這些呼叫返回時，帶回來的是下一個請求；其他呼叫（例如輸出 log）是處理請求的途中發出的
  EndOfRequest = (Args->Arg0 == ARM_FID_FFA_WAIT) ||
                 (Args->Arg0 == ARM_FID_FFA_MSG_SEND_DIRECT_RESP_AARCH64) ||
                 (Args->Arg0 == ARM_FID_FFA_MSG_SEND_DIRECT_RESP_AARCH32);

  StmmRawSvc (Args);

  if (EndOfRequest) {
    mReady            = TRUE;
    mRequestId        = Args->Arg0;
    mRequestEndpoints = Args->Arg1;
  }
}
