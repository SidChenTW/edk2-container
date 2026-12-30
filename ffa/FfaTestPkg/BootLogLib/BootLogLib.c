/** @file
  把開機過程的 DEBUG log 存到系統磁碟的 \BOOTLOG.TXT，上一次開機的留在 \BOOTLOG.OLD。

  磁碟在開機後段才能使用，所以 EDK2 的 MemDebugLogLib 從第一行 DEBUG 起就先把 log 放在記憶體。
  這個 library 每秒把新增的部分接到檔案後面；韌體卡住時，磁碟上最多只少最後約一秒。
  作業系統接手（ExitBootServices）與重開機之前，會再存一次。

  只寫入有 \EFI 目錄的磁碟（EFI 系統分割區都有），以免寫到不相干的隨身碟。

  SPDX-License-Identifier: MIT
**/

#include <PiDxe.h>
#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/MemDebugLogLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/ResetNotification.h>
#include <Protocol/SimpleFileSystem.h>

#define LOG_FILE      L"\\BOOTLOG.TXT"
#define OLD_LOG_FILE  L"\\BOOTLOG.OLD"

// 不斷重複印出訊息的程式不能把系統磁碟寫滿
#define MAX_FILE_SIZE  SIZE_16MB

STATIC MEM_DEBUG_LOG_HDR  *mLog;
STATIC EFI_HANDLE         mVolume;     // 存放 log 的磁碟，還沒找到時為 NULL
STATIC UINT64             mSaved;      // log 緩衝區內，下一個要存的位置
STATIC UINT64             mFileSize;
STATIC BOOLEAN            mStopped;

/**
  把上一次開機的 log 改名保留，再建立新的檔案。

  為什麼重要：開機失敗後，往往要再開一次機才能讀取磁碟，這時不能蓋掉失敗那次的 log。
**/
STATIC
EFI_STATUS
CreateLogFile (
  IN  EFI_FILE_PROTOCOL  *Root,
  OUT EFI_FILE_PROTOCOL  **File
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *Old;
  UINTN              Size;

  // FileName 之後的空間要放得下 LOG_FILE 與 OLD_LOG_FILE，兩者一樣長
  union {
    EFI_FILE_INFO    Info;
    UINT8            Bytes[SIZE_OF_EFI_FILE_INFO + sizeof (OLD_LOG_FILE)];
  } Buffer;

  Status = Root->Open (Root, &Old, LOG_FILE, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
  if (!EFI_ERROR (Status)) {
    Status = Root->Open (Root, File, OLD_LOG_FILE, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    if (!EFI_ERROR (Status)) {
      (*File)->Delete (*File);
    }

    Size   = sizeof (Buffer);
    Status = Old->GetInfo (Old, &gEfiFileInfoGuid, &Size, &Buffer);
    if (!EFI_ERROR (Status)) {
      Buffer.Info.Size = sizeof (Buffer);
      CopyMem (Buffer.Info.FileName, OLD_LOG_FILE, sizeof (OLD_LOG_FILE));
      Status = Old->SetInfo (Old, &gEfiFileInfoGuid, sizeof (Buffer), &Buffer);
    }

    Old->Close (Old);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  return Root->Open (Root, File, LOG_FILE, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
}

STATIC
EFI_STATUS
OpenRoot (
  IN  EFI_HANDLE         Volume,
  OUT EFI_FILE_PROTOCOL  **Root
  )
{
  EFI_STATUS                       Status;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem;

  Status = gBS->HandleProtocol (Volume, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&FileSystem);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return FileSystem->OpenVolume (FileSystem, Root);
}

/**
  開啟 log 檔案並移到結尾；第一次會先尋找磁碟並建立檔案。
**/
STATIC
EFI_STATUS
OpenLogFile (
  OUT EFI_FILE_PROTOCOL  **File
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *Root;
  EFI_FILE_PROTOCOL  *EfiDirectory;
  EFI_HANDLE         *Handles;
  UINTN              Count;
  UINTN              Index;

  if (mVolume != NULL) {
    Status = OpenRoot (mVolume, &Root);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Status = Root->Open (Root, File, LOG_FILE, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    Root->Close (Root);
    if (!EFI_ERROR (Status)) {
      Status = (*File)->SetPosition (*File, MAX_UINT64);
      if (EFI_ERROR (Status)) {
        (*File)->Close (*File);
      }
    }

    return Status;
  }

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (Index = 0; Index < Count; Index++) {
    Status = OpenRoot (Handles[Index], &Root);
    if (EFI_ERROR (Status)) {
      continue;
    }

    Status = Root->Open (Root, &EfiDirectory, L"\\EFI", EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR (Status)) {
      EfiDirectory->Close (EfiDirectory);
      Status = CreateLogFile (Root, File);
    }

    Root->Close (Root);
    if (!EFI_ERROR (Status)) {
      mVolume = Handles[Index];
      break;
    }
  }

  FreePool (Handles);
  return Status;
}

STATIC
EFI_STATUS
Append (
  IN EFI_FILE_PROTOCOL  *File,
  IN UINT64             Start,
  IN UINT64             End
  )
{
  UINTN  Size;

  Size       = (UINTN)(End - Start);
  mFileSize += Size;
  return File->Write (File, &Size, (UINT8 *)mLog + mLog->HeaderSize + Start);
}

/**
  把還沒存的 log 接到檔案後面。
**/
STATIC
VOID
SaveLog (
  VOID
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  EFI_TPL            OldTpl;
  UINT64             Tail;

  // 檔案系統只能在 TPL_CALLBACK 以下使用；重開機可能在更高的 TPL 發生
  if (mStopped || (EfiGetCurrentTpl () > TPL_CALLBACK)) {
    return;
  }

  // 避免儲存到一半又被計時器呼叫
  OldTpl = gBS->RaiseTPL (TPL_CALLBACK);

  // 存檔本身也可能印出 DEBUG，所以先記下結尾，之後的留到下一次
  Tail = mLog->DebugLogTailOffset;
  if (Tail == mSaved) {
    goto Done;
  }

  // 還沒有磁碟，或 driver 正在重新連接，下一次再試
  Status = OpenLogFile (&File);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  // 緩衝區是環狀的，寫滿後從頭覆蓋
  if ((mFileSize == 0) && (mLog->Truncated != 0)) {
    mSaved = mLog->DebugLogHeadOffset;
    DEBUG ((DEBUG_ERROR, "BootLog: the memory buffer overflowed, the start of the log is missing\n"));
  }

  if (Tail < mSaved) {
    Status = Append (File, mSaved, mLog->DebugLogSize);
    mSaved = 0;
  }

  if (!EFI_ERROR (Status)) {
    Status = Append (File, mSaved, Tail);
    mSaved = Tail;
  }

  File->Close (File);

  if (EFI_ERROR (Status) || (mFileSize >= MAX_FILE_SIZE)) {
    mStopped = TRUE;
    DEBUG ((DEBUG_ERROR, "BootLog: stopped after %ld bytes: %r\n", mFileSize, Status));
  }

Done:
  gBS->RestoreTPL (OldTpl);
}

STATIC
VOID
EFIAPI
OnEvent (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  SaveLog ();
}

STATIC
VOID
EFIAPI
OnReset (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  SaveLog ();
}

EFI_STATUS
EFIAPI
BootLogLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                       Status;
  EFI_HOB_GUID_TYPE                *Hob;
  EFI_EVENT                        Timer;
  EFI_EVENT                        BeforeExitBootServices;
  EFI_RESET_NOTIFICATION_PROTOCOL  *ResetNotification;

  // 一律回傳成功：無法存 log 不應該影響開機
  Hob = GetFirstGuidHob (&gMemDebugLogHobGuid);
  if (Hob == NULL) {
    DEBUG ((DEBUG_ERROR, "BootLog: no memory log buffer\n"));
    return EFI_SUCCESS;
  }

  mLog = (MEM_DEBUG_LOG_HDR *)(UINTN)((MEM_DEBUG_LOG_HOB_DATA *)GET_GUID_HOB_DATA (Hob))->MemDebugLogBufAddr;

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnEvent, NULL, &Timer);
  if (!EFI_ERROR (Status)) {
    Status = gBS->SetTimer (Timer, TimerPeriodic, EFI_TIMER_PERIOD_SECONDS (1));
  }

  ASSERT_EFI_ERROR (Status);

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  OnEvent,
                  NULL,
                  &gEfiEventBeforeExitBootServicesGuid,
                  &BeforeExitBootServices
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->LocateProtocol (&gEfiResetNotificationProtocolGuid, NULL, (VOID **)&ResetNotification);
  if (!EFI_ERROR (Status)) {
    Status = ResetNotification->RegisterResetNotify (ResetNotification, OnReset);
  }

  ASSERT_EFI_ERROR (Status);
  return EFI_SUCCESS;
}
