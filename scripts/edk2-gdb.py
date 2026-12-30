"""./run.sh debug 載入的 GDB 腳本：連到 QEMU，把執行中的每個映像對應到原始碼。

位址固定的（TF-A、Hafnium、測試用 Secure Partition、MM Core）連線時就載入；
UEFI 與 StandaloneMM 的 driver 位址由開機時決定，所以從它們自己的清單讀取，之後每載入一個就自動補上。
用法: gdb-multiarch -x edk2-gdb.py（由 edk2-gdb 執行）
"""
import glob
import io
import os
import sys

import gdb

BUILD_DIR = "/work/ffa/NOOPT"
SCRIPTS = os.environ.get("EDK2_DIR", "/work/edk2") + "/BaseTools/Scripts"
# StandaloneMM 的 FV 在記憶體內的位址：ffa/sp/stmm.dts 的 load-address + entrypoint-offset
STMM_FV_BASE = 0x0E803000
# edk2-qemu 給 QEMU 的 RAM：從 0x40000000 開始，1 GB
RAM = range(0x40000000, 0x80000000, 0x400000)

# mi-async 讓 VS Code 能在執行中暫停，要在連線前設定；直接使用 GDB 時沒有影響
for setting in ("architecture aarch64", "pagination off", "confirm off", "breakpoint pending on", "mi-async on"):
    gdb.execute("set " + setting, to_string=True)
# EDK2 內建的 GDB 工具。載入後也會有 efi 指令，並把 GUID、EFI_STATUS 等型別顯示成看得懂的文字
sys.path.append(SCRIPTS)
gdb.execute("python import efi_gdb", to_string=True)   # 不顯示它載入時的訊息：它會先尋找 EDK2 模擬器的符號
from efi_debugging import EFI_SYSTEM_TABLE_POINTER, EfiConfigurationTable, PeTeImage  # noqa: E402
from efi_gdb import GdbFileObject  # noqa: E402

images = {}   # 載入位址: PeTeImage


def read_image(file, base):
    """讀取從 base 開始的 PE 映像。不是 PE 或沒有除錯資訊時回傳 None"""
    image = PeTeImage(file, None)
    return image if image.pcToPeCoff(base, max_range=1) else None


def add_image(image):
    """載入一個映像的符號。同一段記憶體之前是別的映像時，先移除舊的，否則會對應到錯的原始碼"""
    if image is None or not os.path.exists(image.CodeViewPdb):
        return
    for old in list(images.values()):
        if old.LoadAddress <= image.EndLoadAddress and image.LoadAddress <= old.EndLoadAddress:
            if (old.LoadAddress, old.CodeViewPdb) == (image.LoadAddress, image.CodeViewPdb):
                return
            gdb.execute(f"remove-symbol-file -a {old.TextAddress:#x}", to_string=True)
            del images[old.LoadAddress]
    gdb.execute(f"add-symbol-file {image.CodeViewPdb} {image.TextAddress:#x} -s .data {image.DataAddress:#x}", to_string=True)
    images[image.LoadAddress] = image


def objfile(name):
    return next(o for o in gdb.objfiles() if os.path.basename(o.filename) == name)


def function_address(name, symbol):
    value = objfile(name).lookup_static_symbol(symbol) or objfile(name).lookup_global_symbol(symbol)
    return int(value.value().address)


class ImageLoaded(gdb.Breakpoint):
    """EDK2 載入並重定位每個映像後都會呼叫這個函式，參數是 PE_COFF_LOADER_IMAGE_CONTEXT。不會停下來"""

    def __init__(self, core):
        super().__init__(f"*{function_address(core, 'PeCoffLoaderRelocateImageExtraAction'):#x}", internal=True)
        self.context = gdb.lookup_type("PE_COFF_LOADER_IMAGE_CONTEXT").pointer()

    def stop(self):
        context = gdb.parse_and_eval("$x0").cast(self.context)
        add_image(read_image(GdbFileObject(), int(context["ImageAddress"])))
        return False


class MmRequest(gdb.Breakpoint):
    """StandaloneMM 的 driver 在連線之前就已載入，但一般世界讀不到安全世界的記憶體，所以等它第一次處理請求時才讀取"""

    def __init__(self):
        super().__init__(f"*{function_address('StandaloneMmCore.dll', 'MmEntryPoint'):#x}", internal=True)

    def stop(self):
        head = objfile("StandaloneMmCore.dll").lookup_global_symbol("mDiscoveredList").value()
        entry = gdb.lookup_type("EFI_MM_DRIVER_ENTRY")
        offset = next(f.bitpos // 8 for f in entry.fields() if f.name == "Link")
        link = head["ForwardLink"]
        while link != head.address:
            driver = gdb.Value(int(link) - offset).cast(entry.pointer())
            if int(driver["ImageBuffer"]):
                add_image(read_image(GdbFileObject(), int(driver["ImageBuffer"])))
            link = link["ForwardLink"]
        return False


def add_fixed():
    """TF-A、Hafnium 與測試用 Secure Partition：ELF 內的位址就是執行時的位址"""
    elfs = [f"{BUILD_DIR}/tf-a/qemu/debug/{b}/{b}.elf" for b in ("bl2", "bl31")]   # 不含 BL1：它在位址 0，NULL 會被顯示成它的函式
    elfs += glob.glob("/work/hafnium-*/out/reference/secure_qemu_aarch64_clang/hafnium.elf")
    elfs += [f"{BUILD_DIR}/ffa-test-sp.elf", f"{BUILD_DIR}/ffa-test-sp2.elf"]
    for elf in elfs:
        gdb.execute(f"add-symbol-file {elf}", to_string=True)


def add_mm_core():
    """MM Core 直接在 FV 內執行，所以在 FV 檔案內的位移就是它在記憶體內的位移"""
    with open(f"{BUILD_DIR}/stmm.bin", "rb") as f:
        fv = f.read()
    for offset in range(0, len(fv), 0x1000):
        image = read_image(io.BytesIO(fv), offset)
        if image and os.path.basename(image.CodeViewPdb) == "StandaloneMmCore.dll":
            image.TextAddress += STMM_FV_BASE
            image.DataAddress += STMM_FV_BASE
            image.LoadAddress += STMM_FV_BASE
            image.EndLoadAddress += STMM_FV_BASE
            add_image(image)
            return
    raise gdb.GdbError(f"{BUILD_DIR}/stmm.bin 內找不到 StandaloneMmCore")


def add_uefi():
    """從 UEFI 規格定義的 EFI_SYSTEM_TABLE_POINTER 找到已載入的映像。還沒開機到 DXE 時回傳 False"""
    memory = GdbFileObject()
    # 停下來的核心可能正在安全世界，所以直接讀實體位址；UEFI 的虛擬位址等於實體位址
    gdb.execute("maintenance packet Qqemu.PhyMemMode:1", to_string=True)
    try:
        for address in RAM:
            memory.seek(address)
            data = memory.read(24)
            if data[:8] == b"IBI SYST":
                table = EFI_SYSTEM_TABLE_POINTER.from_buffer_copy(data).EfiSystemTableBase
                for base, _ in EfiConfigurationTable(memory, table).DebugImageInfo():
                    add_image(read_image(memory, base))
                return True
        return False
    finally:
        gdb.execute("maintenance packet Qqemu.PhyMemMode:0", to_string=True)


try:
    gdb.execute(f"target remote {os.environ['EDK2_GDB_SOCKET']}", to_string=True)
except gdb.error as error:
    os.write(2, f"錯誤：無法連線到 QEMU。同一時間只能有一個 ./run.sh debug。（{error}）\n".encode())
    gdb.execute("quit 1")
add_fixed()
add_mm_core()
ImageLoaded("StandaloneMmCore.dll")
MmRequest()
if add_uefi():
    ImageLoaded("DxeCore.dll")
    message = f"已連線，QEMU 暫停中。載入 {len(images)} 個 EDK2 映像，以及 TF-A、Hafnium 與測試用 Secure Partition 的符號。"
else:
    message = "已連線，QEMU 暫停中。UEFI 還沒開機到 DXE，所以沒有 UEFI 的符號：請用 quit 離開，等 Shell 出現後再執行一次。"
if "EDK2_GDB_MI" not in os.environ:   # VS Code 不用輸入指令，而且無法正確顯示 GDB 轉送的中文
    print(message)
    print("設定中斷點後輸入 continue 繼續執行。quit 離開，QEMU 會繼續執行。")
