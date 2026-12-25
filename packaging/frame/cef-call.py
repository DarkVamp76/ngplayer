import json, socket, base64, os, struct, urllib.request, sys
pages = json.load(urllib.request.urlopen("http://localhost:8080/json"))
sel = os.environ.get("PAGE", "SharedJSContext")
ws = [p["webSocketDebuggerUrl"] for p in pages if sel in p.get("title", "") or sel in p.get("url", "")][0]
host, path = ws[5:].split("/", 1); h, port = host.split(":")
s = socket.create_connection((h, int(port)), timeout=15)
key = base64.b64encode(os.urandom(16)).decode()
s.sendall(("GET /%s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n" % (path, host, key)).encode())
buf = b""
while b"\r\n\r\n" not in buf: buf += s.recv(4096)
buf = buf.split(b"\r\n\r\n", 1)[1]
def send(txt):
    d = txt.encode(); m = os.urandom(4); n = len(d)
    hd = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n) if n < 65536 else bytes([0x80 | 127]) + struct.pack(">Q", n))
    s.sendall(hd + m + bytes(b ^ m[i % 4] for i, b in enumerate(d)))
def recv():
    global buf
    def need(k):
        global buf
        while len(buf) < k: buf += s.recv(65536)
    need(2); n = buf[1] & 127; off = 2
    if n == 126: need(4); n = struct.unpack(">H", buf[2:4])[0]; off = 4
    elif n == 127: need(10); n = struct.unpack(">Q", buf[2:10])[0]; off = 10
    need(off + n); d = buf[off:off + n]; buf = buf[off + n:]; return d.decode("utf-8", "replace")
def cdp(i, method, params):
    send(json.dumps({"id": i, "method": method, "params": params}))
    while True:
        r = json.loads(recv())
        if r.get("id") == i: return r
def call(i, expr):
    send(json.dumps({"id": i, "method": "Runtime.evaluate", "params": {"expression": expr, "awaitPromise": True, "returnByValue": True}}))
    while True:
        r = json.loads(recv())
        if r.get("id") == i: return r
expr = open(sys.argv[1][1:]).read() if sys.argv[1].startswith("@") else sys.argv[1]
if expr.startswith("SHOT:"):
    r = cdp(1, "Page.captureScreenshot", {"format": "png"})
    d = r.get("result", {}).get("data")
    if d: open(expr[5:], "wb").write(base64.b64decode(d)); print("saved", expr[5:])
    else: print(json.dumps(r)[:300])
else:
    print(json.dumps(call(1, expr))[:600])
