"""Drive the production CLI against isolated HTTP, SSE and WebSocket services."""
import base64
import hashlib
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import subprocess
import sys
import tempfile
import threading
import time

class LocalServer(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], ConnectionError):
            super().handle_error(request, client_address)

class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_):
        pass

    def do_GET(self):
        if self.path == "/ws":
            self.send_response(101)
            self.send_header("Upgrade", "websocket")
            self.send_header("Connection", "Upgrade")
            key = self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
            self.send_header("Sec-WebSocket-Accept", base64.b64encode(hashlib.sha1(key.encode()).digest()).decode())
            self.end_headers()
            self.connection.settimeout(5)
            for _ in range(2):
                head = self.rfile.read(2)
                if len(head) != 2:
                    return
                opcode, length = head[0] & 15, head[1] & 127
                assert length < 126 and head[1] & 128
                mask = self.rfile.read(4)
                data = bytes(byte ^ mask[i % 4] for i, byte in enumerate(self.rfile.read(length)))
                self.wfile.write(bytes([128 | opcode, length]) + data)
            self.close_connection = True
            return
        if self.path.startswith("/redirect"):
            self.send_response(302)
            self.send_header("Location", self.server.other + "/forbidden" if self.path.endswith("out") else "/body")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if self.path == "/stall":
            time.sleep(1.5)
        if self.path == "/forbidden":
            self.server.forbidden += 1
        if self.path == "/stream":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            try:
                started=time.monotonic()
                for i in range(60):
                    piece = f"data: {i}\n\n".encode()
                    self.wfile.write(f"{len(piece):X}\r\n".encode() + piece + b"\r\n")
                    pause=started+(i+1)/200-time.monotonic()
                    if pause>0: time.sleep(pause)
                self.wfile.write(b"0\r\n\r\n")
                self.server.stream_rates.append(60/(time.monotonic()-started))
            except (ConnectionError, OSError):
                pass
            return
        data = '{"text":"你好"}'.encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        data = self.rfile.read(int(self.headers["Content-Length"]))
        self.send_response(201)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("X-Probe", self.headers["X-Probe"])
        self.end_headers()
        self.wfile.write(data)

source = """
import {test,expect} from 'inlay:test';
let status='waiting',markdown='Network';
export function render(){return <Col><Text>{status}</Text><Doc id="result" markdown={markdown} height={240}/></Col>;}
const origin=__ORIGIN__, socket=__SOCKET__, other=__OTHER__;
async function drive(t, fn){
  await fn();
}
test('fetch headers, post, JSON and redirects', async t=>drive(t,async()=>{
  let r=await fetch(origin+'/redirect-in');expect((await r.json()).text).toBe('你好');
  r=await fetch(origin+'/body',{method:'POST',headers:{'X-Probe':'checked'},body:'héllo'});
  expect(r.status).toBe(201);expect(r.headers.get('x-probe')).toBe('checked');expect(await r.text()).toBe('héllo');
  for(const u of [other+'/forbidden',origin+'/redirect-out']){
    let denied=false;try{await fetch(u);}catch{denied=true;}expect(denied).toBeTruthy();
  }
}));
test('stream frames into a document and abort', async t=>drive(t,async()=>{
  const control=new AbortController(),r=await fetch(origin+'/stream',{signal:control.signal});
  expect(r.headers.get('content-type')).toBe('text/event-stream');
  const reader=r.body.getReader();let text='';
  while(!text.includes('data: 5')){
    const part=await reader.read();if(part.done)break;
    text+=String.fromCharCode(...part.value);markdown=text;
  }
  expect(markdown).toContain('data: 5');control.abort();let cancelled=false;
  try{await reader.read();}catch(e){cancelled=e.name==='AbortError';}expect(cancelled).toBeTruthy();
}));
test('SSE completes under a two-hundred-chunk-per-second producer',async t=>drive(t,async()=>{
  const r=await fetch(origin+'/stream');markdown=await r.text();expect(markdown).toContain('data: 59');
}));
test('WebSocket text echo and normal close',async t=>drive(t,()=>new Promise((resolve,reject)=>{
  const ws=new WebSocket(socket+'/ws');ws.onopen=()=>ws.send('你好 echo');
  ws.onmessage=e=>{try{expect(e.data).toBe('你好 echo');ws.close();}catch(err){reject(err);}};
  ws.onerror=e=>reject(Error(e.message));ws.onclose=e=>{try{expect(e.code).toBe(1000);resolve();}catch(err){reject(err);}};
})));
"""

def run(exe, root, script, renderer):
    (root / "app.test.tsx").write_text(script, encoding="utf8")
    flags=[] if renderer=="metal" else ["--renderer",renderer]
    result = subprocess.run([str(exe), "test", str(root / "app.test.tsx"), "--trace", "--json", *flags],
                            capture_output=True, text=True, timeout=50)
    print(result.stdout, flush=True)
    if result.returncode:
        raise RuntimeError(result.stderr or f"runner exited {result.returncode}")
    report = json.loads(result.stdout)
    assert report["ok"] and report["failed"] == 0 and report["idle_js_ticks"] == 0
    return report

def main():
    servers = [LocalServer(("127.0.0.1", 0), Handler) for _ in range(2)]
    first, second = servers
    for server in servers:
        server.other = f"http://127.0.0.1:{second.server_port}"
        server.forbidden = 0
        server.stream_rates=[]
        threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        with tempfile.TemporaryDirectory(dir=sys.argv[2]) as directory:
            root = Path(directory)
            exe = Path(sys.argv[1]).resolve()
            renderer = sys.argv[4] if len(sys.argv)>4 else ("direct3d12" if sys.platform=="win32" else "metal" if sys.platform=="darwin" else "vulkan")
            run(exe,root,"import {test,expect} from 'inlay:test'; test('unmounted',()=>{expect(typeof fetch).toBe('undefined');expect(typeof WebSocket).toBe('undefined');});",renderer)
            origin = f"http://127.0.0.1:{first.server_port}"
            ws = f"ws://127.0.0.1:{first.server_port}"
            (root/"inlay.json").write_text(json.dumps({"permissions":{"net":[origin,ws]}}))
            report = run(exe,root,source.replace("__ORIGIN__",repr(origin)).replace("__SOCKET__",repr(ws)).replace("__OTHER__",repr(first.other)),renderer)
            assert report["passed"]==4 and second.forbidden==0
            perf = subprocess.run([sys.argv[3],origin,renderer],capture_output=True,text=True,timeout=20)
            print(perf.stdout,flush=True)
            assert perf.returncode==0,perf.stderr
            print(json.dumps({"producer_chunks_per_second":first.stream_rates}),flush=True)
            if len(sys.argv)>5 and sys.argv[5]=="--perf":
                assert json.loads(perf.stdout)["frame_p95_ms"]<=4.0
    finally:
        for server in servers:
            server.shutdown()
            server.server_close()
if __name__ == "__main__":
    main()
