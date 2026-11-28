#!/usr/bin/env python3
"""Butler 主机侧的节点接收端（最小可用版）。

板子（firmware/）通过 HTTP 与这个服务通信：
  POST /ingest   收到 WAV 分片，落盘到 inbox/
  GET  /command  告诉板子要不要说话：{"speak":1} 或 {"speak":0}
  GET  /speak    返回 outbox/ 里最新一个 WAV 给板子播放

跑起来：
    python3 butler_node_receiver.py --port 8421
再把板子的 host 设成 <本机 IP>:8421（USB 串口里 `host 192.168.1.10:8421`）。

依赖：只用标准库。想接 Butler 的编排层，把 on_chunk() 里改成调用你的 pipeline。
"""
from __future__ import annotations

import argparse
import json
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.abspath(__file__))
INBOX = os.path.join(ROOT, "inbox")
OUTBOX = os.path.join(ROOT, "outbox")

_state_lock = threading.Lock()
_last_seen: dict[str, float] = {}
_speak_round = 0
_delivered: dict[str, float] = {}


def _node_dir(node_id: str) -> str:
    """每台节点一个目录，避免多台设备撞名。"""
    safe = "".join(c if c.isalnum() or c in "-_" else "_" for c in node_id)
    d = os.path.join(INBOX, safe)
    os.makedirs(d, exist_ok=True)
    return d


def _latest_outbox() -> str | None:
    files = [f for f in os.listdir(OUTBOX) if f.lower().endswith(".wav")]
    if not files:
        return None
    files.sort(key=lambda f: os.path.getmtime(os.path.join(OUTBOX, f)))
    return os.path.join(OUTBOX, files[-1])


def on_chunk(node_id: str, seq: int, path: str) -> None:
    """收到一个分片后的钩子。这里只打印，接 Butler 就在这里起 run。"""
    dur = max(0.0, (os.path.getsize(path) - 44) / 2 / 16000)
    print(f"[ingest] node={node_id} seq={seq:05d} {dur:.1f}s -> {path}", flush=True)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # 少刷屏
        pass

    def _json(self, code: int, obj: dict) -> None:
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if self.path != "/ingest":
            self._json(404, {"err": "no such endpoint"})
            return

        node = self.headers.get("X-Node-Id", "unknown")
        seq = int(self.headers.get("X-Seq", "0"))
        kind = self.headers.get("X-Kind", "audio")
        length = int(self.headers.get("Content-Length", "0"))

        d = _node_dir(node)
        ext = "wav" if kind == "audio" else ("jpg" if kind == "photo" else "bin")
        path = os.path.join(d, f"{kind}_{seq:05d}.{ext}")

        if os.path.exists(path):
            self._json(409, {"err": "exists"})  # 板子看到 409 也会把本地分片标成已完成
            return

        tmp = path + ".part"
        remaining = length
        with open(tmp, "wb") as f:
            while remaining > 0:
                chunk = self.rfile.read(min(65536, remaining))
                if not chunk:
                    break
                f.write(chunk)
                remaining -= len(chunk)

        if remaining != 0:
            os.unlink(tmp)
            self._json(400, {"err": "short body"})
            return

        os.replace(tmp, path)
        with _state_lock:
            _last_seen[node] = time.time()

        self._json(200, {"ok": 1})
        on_chunk(node, seq, path)

    def do_GET(self):
        if self.path == "/command":
            node = self.headers.get("X-Node-Id", "unknown")
            with _state_lock:
                seen = _last_seen.get(node, 0)
                online = (time.time() - seen) < 60 if seen else False
                out = _latest_outbox()
                delivered = _delivered.get(node, 0)
            # 有新 outbox 文件、且这台节点还没听过，就让它播
            speak = 0
            if out and online and os.path.getmtime(out) > delivered:
                speak = 1
            self._json(200, {"speak": speak, "online": int(online), "ts": int(time.time())})
            return

        if self.path == "/speak":
            out = _latest_outbox()
            if not out:
                self._json(404, {"err": "no speech"})
                return
            data = open(out, "rb").read()
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            node = self.headers.get("X-Node-Id", "unknown")
            with _state_lock:
                _delivered[node] = os.path.getmtime(out)
            print(f"[speak] sent {os.path.basename(out)} ({len(data)} B)", flush=True)
            return

        if self.path == "/status":
            with _state_lock:
                seen = {k: int(time.time() - v) for k, v in _last_seen.items()}
            self._json(200, {"nodes": seen, "inbox": INBOX})
            return

        self._json(404, {"err": "no such endpoint"})


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8421)
    ap.add_argument("--host", default="0.0.0.0")
    args = ap.parse_args()

    os.makedirs(INBOX, exist_ok=True)
    os.makedirs(OUTBOX, exist_ok=True)

    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    print(f"Butler node receiver on http://{args.host}:{args.port}", flush=True)
    print(f"  inbox  {INBOX}\n  outbox {OUTBOX}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
