"""由 env-test.sh 執行：在執行中的韌體裡模擬攻擊，確認 CPU 會擋下。每個元件的每種攻擊印出一行 ON 或 OFF。

只檢查編譯選項或 SCTLR 不夠：BTI 還要頁表標示才有作用，而每個核心、每個 Exception Level 的設定各自獨立。
所以在元件執行到一半時改寫暫存器，單步執行真正的指令，看是否發生預期的例外。之後還原暫存器，讓韌體繼續執行。
- PAuth：用沒有簽章的返回位址返回（stack 上的返回位址被竄改）
- BTI：間接跳躍到不是合法進入點的指令（函式指標被竄改）
- XN：執行 stack 上的資料
"""
import glob
import os
import struct
import subprocess
import tempfile

import gdb

BUILD_TYPE = os.environ["BUILD_TYPE"]
FFA_DIR = f"/work/ffa/{BUILD_TYPE}"
TFA_ELF = f"{FFA_DIR}/tf-a/qemu/{'release' if BUILD_TYPE == 'RELEASE' else 'debug'}/bl31/bl31.elf"
HAFNIUM_ELF = max(glob.glob("/work/hafnium-*/out/reference/secure_qemu_aarch64_clang/hafnium.elf"), key=os.path.getmtime)
STMM_EFI = f"{os.environ['EDK2_DIR']}/Build/FfaTestStmm/{BUILD_TYPE}_{os.environ['TOOLCHAIN']}/AARCH64"
STMM_FV_BASE = 0x0E803000   # ffa/sp/stmm.dts 的 load-address + entrypoint-offset
STMM_HEAP = 0x0EA00000      # ffa/sp/stmm.dts 的 heap；MM driver 會載入到這裡
STMM_HEAP_SIZE = 0x200000
CPUS = 4                    # 與 edk2-qemu 的 -smp 相同

RET = 0xD65F03C0
AUTIASP = 0xD50323BF
RETAA = 0xD65F0BFF
BR_X16 = 0xD61F0200
SVC = 0xD4000001
ERET = 0xD69F03E0

EC_BTI = 0x0D
EC_PAUTH = 0x1C
EC_INSTRUCTION_ABORT = (0x20, 0x21)   # 來自較低的 EL、來自同一個 EL
PERMISSION_FAULT = 0b0011             # IFSC 的高 4 位元

BTYPE = 0b11 << 10   # PSTATE 內記錄上一個指令是哪一種間接跳躍
REGISTERS = [f"x{i}" for i in range(31)] + ["sp", "pc", "cpsr"]


def run(command):
    return gdb.execute(command, to_string=True)


def reg(name):
    return int(gdb.parse_and_eval(f"${name}")) & 0xFFFFFFFFFFFFFFFF


def set_regs(values):
    for name, value in values.items():
        run(f"set ${name} = {value:#x}")


def symbols(elf):
    """回傳 {名稱: 位址}。不讓 GDB 載入符號，否則它會依除錯資訊推算暫存器，被改寫過的狀態就無法還原"""
    lines = subprocess.run(["aarch64-linux-gnu-nm", elf], check=True, capture_output=True, text=True).stdout.splitlines()
    return {name: int(address, 16) for address, _, name in (line.split() for line in lines)}


def read_memory(start, size):
    """用目前核心的頁表讀取。Inferior.read_memory() 固定用第一個核心，它可能正在別的 Exception Level"""
    with tempfile.NamedTemporaryFile() as f:
        run(f"dump binary memory {f.name} {start:#x} {start + size:#x}")
        return f.read()


def read_code(start, size):
    """回傳 {位址: 指令}"""
    data = read_memory(start, size)
    return {start + 4 * i: word for i, word in enumerate(struct.unpack(f"<{size // 4}I", data))}


def pe_text(path):
    """EDK2 的 .efi 檔的程式碼區段"""
    with open(path, "rb") as f:
        data = f.read()
    _, _, size, offset = struct.unpack_from("<4I", data, data.index(b".text\0\0\0") + 8)
    return data[offset:offset + size]


def run_to(*addresses, cpu=None):
    """執行到其中一個位址；有指定 cpu 時，只在該核心停下來"""
    points = [gdb.Breakpoint(f"*{a:#x}", gdb.BP_HARDWARE_BREAKPOINT, internal=True) for a in addresses]
    for point in points:
        point.thread = cpu
    run("continue")
    for point in points:
        point.delete()
    assert reg("pc") in addresses, f"應停在 {[hex(a) for a in addresses]}，實際在 {reg('pc'):#x}"


def return_from_exception(saved):
    """從 Secure Partition 進入 Hafnium 的例外返回。GDB 不能寫 ELR 與 SPSR，也不能直接換 EL，所以借用 Hafnium 自己的指令"""
    code = read_code(*hafnium_text)
    for name, register in ("pc", 0xD51C4020), ("cpsr", 0xD51C4000):   # msr elr_el2, xN 與 msr spsr_el2, xN
        address, word = next((a, w) for a, w in code.items() if w & ~0x1F == register)
        set_regs({f"x{word & 0x1F}": saved[name], "pc": address})
        run("stepi")
    set_regs({k: v for k, v in saved.items() if k.startswith("x")})
    set_regs({"pc": next(a for a, w in code.items() if w == ERET)})
    run("stepi")
    set_regs({"sp": saved["sp"]})


def attack(component, code, data=None):
    """在目前停下的狀態逐一嘗試三種攻擊。code 是元件自己的程式碼，data 是要嘗試執行的資料，預設是 stack"""
    pc = reg("pc")
    if data is None:
        data = (reg("sp") & ~3) - 16   # stack 是空的時候，sp 指向 stack 之外

    def nearest(match):
        return min((a for a, w in code.items() if match(w)), key=lambda a: abs(a - pc), default=None)

    ret = nearest(lambda w: w == RET)
    authenticate = nearest(lambda w: w in (AUTIASP, RETAA))
    branch = nearest(lambda w: w & 0xFFDFFC1F == 0xD61F0000)   # br xN、blr xN
    original = None
    if not branch:   # 測試用 Secure Partition 沒有間接跳躍，所以在 ret 前面暫時放一個；頁表的設定仍是它自己的
        branch = ret - 4
        original, code[branch] = code[branch], BR_X16
        run(f"set *(unsigned int *) {branch:#x} = {BR_X16:#x}")
    attempts = {
        # 名稱: (每次嘗試改寫的暫存器, 單步次數, 應該發生的例外, 發生例外的位址)
        # 簽章可能只有 7 個位元，沒有簽章的位址有 1/128 的機會剛好通過。所以再試只差一個簽章位元的位址，兩者不可能都通過
        "PAuth": authenticate and ([{"x30": ret, "pc": authenticate}, {"x30": ret ^ 1 << 53, "pc": authenticate}], 1,
                                   lambda esr: esr >> 26 == EC_PAUTH, authenticate),
        "BTI": ([{f"x{code[branch] >> 5 & 0x1F}": ret, "pc": branch}], 2, lambda esr: esr >> 26 == EC_BTI, ret),
        "XN": ([{"pc": data}], 1,
               lambda esr: esr >> 26 in EC_INSTRUCTION_ABORT and esr >> 2 & 0xF == PERMISSION_FAULT, data),
    }
    for name, attempt in attempts.items():
        if not attempt:
            print(f"PROTECTION {component} {name} OFF 程式碼內沒有對應的指令")
            continue
        tries, steps, expected, fault = attempt
        caught = False
        for changes in tries:
            saved = {r: reg(r) for r in REGISTERS}
            set_regs({**changes, "cpsr": saved["cpsr"] & ~BTYPE})   # 停下來的地方可能剛被間接呼叫
            for _ in range(steps):
                run("stepi")
            el = reg("cpsr") >> 2 & 3   # 發生例外後所在的 Exception Level
            esr, elr = (reg(f"ESR_EL{el}"), reg(f"ELR_EL{el}")) if el else (0, 0)   # 還在 EL0 代表沒有發生例外
            caught |= reg("pc") != fault and elr == fault and expected(esr)
            detail = f"pc={reg('pc'):#x} ESR_EL{el}={esr:#x}"
            if el != saved["cpsr"] >> 2 & 3:
                return_from_exception(saved)
            else:
                set_regs(saved)
            wrong = [f"{r}={reg(r):#x}（原本 {saved[r]:#x}）" for r in REGISTERS if reg(r) != saved[r]]
            assert not wrong, f"暫存器沒有還原：{wrong}"
        print(f"PROTECTION {component} {name} {'ON' if caught else 'OFF'} {detail}")
    if original:
        run(f"set *(unsigned int *) {branch:#x} = {original:#x}")


for setting in ("architecture aarch64", "pagination off", "confirm off"):
    run("set " + setting)
run("target remote /tmp/edk2-gdb/socket")
run("set scheduler-locking step")   # 單步時不讓其他核心執行；要在連線後設定
tfa = symbols(TFA_ELF)
hafnium = symbols(HAFNIUM_ELF)
sp, sp2 = (symbols(f"{FFA_DIR}/{name}.elf") for name in ("ffa-test-sp", "ffa-test-sp2"))
tfa_text = tfa["__TEXT_START__"], tfa["__TEXT_END__"] - tfa["__TEXT_START__"]
hafnium_text = hafnium["text_begin"], hafnium["text_end"] - hafnium["text_begin"]

# UEFI 的 SMC 進入 TF-A 時，ELR_EL3 就是它的返回位址
run_to(tfa["std_svc_smc_handler"])
while not reg("SCR_EL3") & 1:   # NS：略過來自安全世界的呼叫
    run_to(tfa["std_svc_smc_handler"])
run_to(reg("ELR_EL3"))
attack("UEFI", read_code((reg("pc") & ~0xFFF) - 0x4000, 0x8000))

# 每個核心的設定各自獨立，其他核心由 FfaMultiCore.efi 啟動
for cpu in range(1, CPUS + 1):
    run_to(tfa["std_svc_smc_handler"], cpu=cpu)
    attack(f"TF-A/CPU{cpu - 1}", read_code(*tfa_text))
    run_to(hafnium["smc_handler_from_nwd"], cpu=cpu)
    attack(f"Hafnium/CPU{cpu - 1}", read_code(*hafnium_text))
    run_to(sp["message"], cpu=cpu)
    attack(f"ffa-test-sp/CPU{cpu - 1}", read_code(sp["_start"], 0x2000), sp["test_data"])   # 只有開機核心有 stack
    if cpu == 1:   # ffa-test-sp2 只有一個執行環境
        run_to(sp2["message"])
        attack("ffa-test-sp2", read_code(sp2["_start"], 0x2000), sp2["test_data"])

# StandaloneMM 平時停在 svc 等待請求，收到時從下一個指令繼續
text = pe_text(f"{STMM_EFI}/StandaloneMmCore.efi")
with open(f"{FFA_DIR}/stmm.bin", "rb") as f:
    core = STMM_FV_BASE + f.read().index(text)
run_to(*(core + i + 4 for i in range(0, len(text), 4) if text[i:i + 4] == struct.pack("<I", SVC)))
attack("StandaloneMM", read_code(core, len(text)))
text = pe_text(f"{STMM_EFI}/FfaStmmTestMm.efi")
driver = STMM_HEAP + read_memory(STMM_HEAP, STMM_HEAP_SIZE).index(text)
attack("StandaloneMM-driver", read_code(driver, len(text)))
