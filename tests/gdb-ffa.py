"""由 env-test.sh 執行：在同一個請求經過的每一層停下來，確認對應到正確的原始碼，且看到的是同一筆資料。"""
import os

import gdb


def run_to(location, source):
    """執行到 location，確認停在 source 這個檔案"""
    gdb.Breakpoint(location, temporary=True)
    gdb.execute("continue", to_string=True)
    frame = gdb.newest_frame()
    where = frame.find_sal()
    actual = os.path.basename(where.symtab.filename) if where.symtab else None
    print(f"STOP {frame.name()} {actual}:{where.line}")
    assert actual == source, f"{location} 應停在 {source}"


def value(expression):
    result = int(gdb.parse_and_eval(expression))
    print(f"  {expression} = {result:#x}")
    return result


# 記憶體分享：UEFI 把 handle 交給 Secure Partition，中間經過 TF-A 與 Hafnium
run_to("RequestInvert", "FfaTestSp.c")
handle = value("Handle")
COMMAND = 0x4D454D31   # SP_CMD_MEM_INVERT；handle 可能是 0，所以也比對這個值
run_to("spmd_smc_handler if smc_fid == 0xC400006F", "spmd_main.c")
assert (value("x3"), value("x4")) == (handle, COMMAND)
run_to("hvc_smc_handler if args.func == 0xC400006F", "handler.c")
assert (value("args.arg3"), value("args.arg4")) == (handle, COMMAND)
run_to("mem_invert", "ffa-test-sp-mem.c")
assert value("handle") == handle

# StandaloneMM：UEFI 送出 16 byte，MM driver 收到它加上 8 byte 的計數。driver 在連線前就已載入
run_to("FfaStmmTest.c:Request", "FfaStmmTest.c")
size = value("DataSize")
run_to("TestHandler", "FfaStmmTestMm.c")
assert value("*CommBufferSize") == size + 8
before = value("mCount")
gdb.execute("finish", to_string=True)
print(f"STOP {gdb.newest_frame().name()}")
assert gdb.newest_frame().name() == "MmiManage", "呼叫堆疊應回到 MM Core"
assert value("mCount") == before + 1
print("GDB_TEST_PASS")
