#!/usr/bin/env python3
"""测 plat_http 用的假服务器，只听本机。仿真器里的固件用 10.0.2.1 访问它。

  http_peer.py <目录>               起四个端口：18080、18081 明文，18443 证书由测试机构签，18444 证书没人认识
  http_peer.py <目录> --certs       只生成证书（目录里已经有就不动）。ca.pem 要在编固件之前就有
"""
import hashlib, json, os, socket, ssl, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

HOST = "10.0.2.1"


def certs(d):
    def ssl_cmd(*a):
        subprocess.run(["openssl", *a], cwd=d, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if os.path.exists(f"{d}/ca.pem"):
        return
    with open(f"{d}/san.txt", "w") as f:
        f.write(f"subjectAltName=IP:{HOST}\n")
    for ca in ("ca", "other"):      # 密钥只在这个临时目录里，用完就删
        srv = "good" if ca == "ca" else "bad"
        ssl_cmd("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", f"{ca}.key")
        ssl_cmd("req", "-x509", "-new", "-sha256", "-key", f"{ca}.key", "-out", f"{ca}.pem", "-days", "30", "-subj", f"/O=PISEN Test/CN=PISEN Test {ca}")
        ssl_cmd("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", f"{srv}.key")
        ssl_cmd("req", "-new", "-sha256", "-key", f"{srv}.key", "-out", f"{srv}.csr", "-subj", f"/CN={HOST}")
        ssl_cmd("x509", "-req", "-sha256", "-in", f"{srv}.csr", "-CA", f"{ca}.pem", "-CAkey", f"{ca}.key", "-set_serial", "1", "-days", "30", "-extfile", "san.txt", "-out", f"{srv}.pem")


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, f, *a):
        print(self.server.server_port, f % a, flush=True)

    def out(self, code, body=b"", **h):
        self.send_response(code)
        for k, v in h.items():
            self.send_header(k.replace("_", "-"), v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def chunks(self, parts):
        self.send_response(200)
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        for p in parts:
            self.wfile.write(b"%x\r\n%s\r\n" % (len(p), p))
            self.wfile.flush()
        self.wfile.write(b"0\r\n\r\n")

    def hang_up(self):
        self.close_connection = True

    def any(self):
        u = urlsplit(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        p = u.path
        if p == "/early403":                    # 正文一个字节都不读就拒绝，和对象存储签名不对时一样
            self.out(403, b'{"why":"signature"}', Connection="close")
            return self.hang_up()
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if p == "/json":
            self.out(200, b'{"ok":true}', Content_Type="application/json")
        elif p == "/echo":
            h = {k.lower(): v for k, v in self.headers.items()}
            self.out(200, json.dumps({"method": self.command, "len": len(body), "sha": hashlib.sha256(body).hexdigest(), "auth": h.get("authorization"), "key": h.get("x-api-key"),
                                      "type": h.get("content-type"), "ua": h.get("user-agent")}).encode())
        elif p == "/chunked":
            self.chunks([b"one-", b"two-", b"three"])
        elif p == "/nolen":
            self.send_response(200)
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(b"until-close")
            self.hang_up()
        elif p == "/204":
            self.send_response(204)
            self.end_headers()
        elif p == "/to":
            self.out(int(q["code"]), b"moved", Location=q["to"])
        elif p == "/loop":
            self.out(302, b"", Location="/loop")
        elif p == "/slow":
            time.sleep(4)
            self.out(200, b"late")
        elif p == "/big":
            self.out(200, b"x" * int(q["n"]))
        elif p == "/bigchunk":
            self.chunks([b"x" * 30000] * 10)
        elif p == "/cut":
            self.send_response(200)
            self.send_header("Content-Length", "1000")
            self.end_headers()
            self.wfile.write(b"x" * 500)
            self.hang_up()
        else:
            self.out(404, b"nope")

    do_GET = do_POST = do_PUT = do_HEAD = any


def serve(port, d=None, name=None):
    s = ThreadingHTTPServer(("127.0.0.1", port), H)
    s.daemon_threads = True
    if name:
        c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        c.load_cert_chain(f"{d}/{name}.pem", f"{d}/{name}.key")
        s.socket = c.wrap_socket(s.socket, server_side=True, do_handshake_on_connect=False)
    threading.Thread(target=s.serve_forever, daemon=True).start()


if __name__ == "__main__":
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    certs(d)
    if "--certs" not in sys.argv:
        serve(18080)
        serve(18081)
        serve(18443, d, "good")
        serve(18444, d, "bad")
        print("起来了", flush=True)
        threading.Event().wait()
