"""./run.sh gui 的網頁伺服器：左半是 UEFI Shell（noVNC），右半即時顯示 DEBUG log。

用法: edk2-gui.py <VNC unix socket> <密碼檔> <log 檔>
"""
import hmac, multiprocessing, sys, time
from pathlib import Path
from websockify.websocketproxy import ProxyRequestHandler, WebSocketProxy

vnc, password_file, log = sys.argv[1:]
PASSWORD = Path(password_file).read_text()
PAGE = Path(__file__).with_name("edk2-gui.html").read_bytes()


class Handler(ProxyRequestHandler):
    def do_GET(self):
        if self.path == "/":
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(PAGE)))
            self.end_headers()
            self.wfile.write(PAGE)
        elif self.path == "/log":
            self.stream_log()
        else:
            super().do_GET()

    def stream_log(self):
        """從頭送出 log，之後持續送出新增的內容。與 Shell 一樣需要密碼，因為任何網頁都能連到本機的連接埠"""
        if not hmac.compare_digest(self.headers.get("Authorization", "").encode(), f"Bearer {PASSWORD}".encode()):
            self.send_error(403)
            return
        self.close_connection = True
        self.send_response(200)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        with open(log, "rb") as f:
            while True:
                data = f.read(65536)
                if data:
                    self.wfile.write(data)
                else:
                    time.sleep(0.2)


# websockify 每個連線用一個子行程處理，需要沿用父行程的狀態；Python 3.14 起預設不再是 fork
multiprocessing.set_start_method("fork")
WebSocketProxy(RequestHandlerClass=Handler, listen_port=6080, unix_target=vnc, web="/usr/share/novnc").start_server()
