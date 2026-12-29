"""連到 ./run.sh gui 的視窗（與瀏覽器相同的 WebSocket + VNC），輸入一行指令並確認畫面有變化。

用法: vnc-type.py <密碼> <指令>
結束碼：0 成功；2 密碼被拒絕；3 畫面沒有變化；其他為連線錯誤
"""
import socket, struct, subprocess, sys, time

password, command = sys.argv[1:]
# 自己處理 WebSocket：websockify 內建的 client 在握手回應與第一筆資料一起到達時會卡住
sock = socket.create_connection(("127.0.0.1", 6080), timeout=30)
stream = sock.makefile("rb")
sock.sendall(b"GET /websockify HTTP/1.1\r\nHost: 127.0.0.1:6080\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
             b"Sec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\nSec-WebSocket-Version: 13\r\n\r\n")
status = stream.readline()
assert b" 101 " in status, status
while stream.readline().strip():
    pass
buf = bytearray()


def send(data):
    # 0x82 = 完整的 binary frame；client 必須帶 mask，用 0 就不必轉換內容。這裡送的都小於 126 bytes
    sock.sendall(bytes([0x82, 0x80 | len(data)]) + bytes(4) + data)


def read(n):
    while len(buf) < n:
        head = stream.read(2)
        if len(head) < 2 or head[0] & 15 == 8:  # 8 = close
            raise ConnectionError("連線被關閉")
        size = head[1]
        if size == 126:
            size = struct.unpack(">H", stream.read(2))[0]
        elif size == 127:
            size = struct.unpack(">Q", stream.read(8))[0]
        data = stream.read(size)
        if head[0] & 15 <= 2:  # 略過 ping
            buf.extend(data)
    out = bytes(buf[:n])
    del buf[:n]
    return out


def lit_pixels():
    """要求整個畫面，回傳不是黑色的像素數"""
    send(struct.pack(">BBHHHH", 3, 0, 0, 0, width, height))
    while True:
        kind = read(1)[0]
        if kind == 0:  # FramebufferUpdate；沒有要求其他編碼，所以都是 Raw、每像素 4 bytes
            lit = 0
            for _ in range(struct.unpack(">xH", read(3))[0]):
                _, _, w, h, encoding = struct.unpack(">HHHHi", read(12))
                assert encoding == 0, encoding
                pixels = read(w * h * 4)
                lit += sum(any(pixels[i:i + 3]) for i in range(0, len(pixels), 4))
            return lit
        if kind == 3:  # ServerCutText
            read(struct.unpack(">3xI", read(7))[0])
        elif kind != 2:  # 2 = Bell
            raise ValueError(f"未預期的 VNC 訊息 {kind}")


send(read(12))  # 版本
types = read(read(1)[0])
assert types == b"\x02", f"必須只接受密碼驗證，實際為 {list(types)}"
send(b"\x02")
# VNC 驗證是 DES，金鑰的每個 byte 位元順序相反；三把金鑰相同的 3DES 等於 DES
key = bytes(int(f"{b:08b}"[::-1], 2) for b in password.encode()[:8].ljust(8, b"\0")).hex()
send(subprocess.run(["openssl", "enc", "-des-ede3", "-nopad", "-K", key * 3],
                          input=read(16), stdout=subprocess.PIPE, check=True).stdout)
if struct.unpack(">I", read(4))[0] != 0:
    sys.exit(2)
send(b"\x01")
width, height = struct.unpack(">HH", read(4))
bpp = read(16)[0]
assert bpp == 32, bpp
read(struct.unpack(">I", read(4))[0])

before = lit_pixels()
for key in [ord(c) for c in command] + [0xFF0D]:  # 0xFF0D = Enter
    # 與真的鍵盤一樣，大寫字母與冒號要同時按住 Shift（0xFFE1）
    keys = [0xFFE1, key] if chr(key).isupper() or key == ord(":") else [key]
    for down, k in [(1, k) for k in keys] + [(0, k) for k in reversed(keys)]:
        send(struct.pack(">BBxxI", 4, down, k))
        time.sleep(0.05)
time.sleep(2)
after = lit_pixels()
print(f"{width}x{height}，亮點 {before} -> {after}")
sys.exit(0 if before and after != before else 3)
