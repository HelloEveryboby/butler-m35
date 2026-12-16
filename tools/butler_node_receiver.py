#!/usr/bin/env python3
"""Butler 主机侧的节点接收端（配对版）。

板子（firmware/）通过 HTTP 与这个服务通信：
  POST /pair     配对：设备开热点时由本脚本调用，用配对码换 token（设备侧实现）
  POST /ingest   收到 WAV 分片，落盘到 inbox/；带 HMAC 签名则校验
  GET  /bootstrap 开机握手：会话 id、语速倍率、上下文包规模（设备不重复探测）
  GET  /command  告诉板子要不要说话：{"speak":1} 或 {"speak":0}
  GET  /speak    返回 outbox/ 里最新一个 WAV 给板子播放

配对（一次性，之后不用再管）：
    # 1. 设备进配对模式后，电脑连它的热点 M35-XXXXXX（密码看串口）
    python3 butler_node_receiver.py --pair 192.168.4.1 --code 123456 \
        --ssid 家里WiFi --wifi-pass 密码
    # 2. 正常起服务
    python3 butler_node_receiver.py --port 8421

鉴权模型：
  * 已配对节点必须带 `Authorization: M35 <node>:<seq>:<hmac_hex>`，
    签名串 = POST\\n/ingest\\n<node>\\n<seq>\\n<kind>，key 是配对拿到的 token。
  * 签名不对 / 缺签名 → 401；节点没配对过 → 403。
  * 只有显式 --allow-anonymous 才放行未签名节点（兼容老固件）。
  * 每节点记 last_seq，回退或重复的 seq 一律拒绝。

依赖：只用标准库。mDNS 广播可选，装了 zeroconf 才启用。
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlencode
from urllib.request import Request, urlopen

ROOT = os.path.dirname(os.path.abspath(__file__))
INBOX = os.path.join(ROOT, "inbox")
OUTBOX = os.path.join(ROOT, "outbox")
NODES = os.path.join(ROOT, "nodes.json")

_state_lock = threading.Lock()
_last_seen: dict[str, float] = {}
_speak_round = 0
_delivered: dict[str, float] = {}
_nodes: dict[str, dict] = {}
_allow_anonymous = False

# 开机握手下发给设备的东西；都能用环境变量覆盖，避免写死在代码里
SESSION_ID = os.environ.get("BUTLER_SESSION_ID") or time.strftime("%Y%m%d-%H%M%S")
SPEECH_RATE = float(os.environ.get("BUTLER_SPEECH_RATE", "1.0") or 1.0)
GREET_TEXT = os.environ.get("BUTLER_GREET", "我在。")
CONTEXT_PACK = os.environ.get(
    "BUTLER_CONTEXT_PACK",
    os.path.join(os.path.expanduser("~"), "Butler", ".butler", "context_pack.md"),
)


def context_pack_chars() -> int:
    """Butler 那边的仓库预热包有多大；拿不到就回 0，不影响握手。"""
    try:
        with open(CONTEXT_PACK, "r", encoding="utf-8") as f:
            return len(f.read())
    except OSError:
        return 0


# ---------------------------------------------------------------- 节点台账

def load_nodes() -> dict[str, dict]:
    if not os.path.exists(NODES):
        return {}
    try:
        with open(NODES, "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError) as exc:
        print(f"[warn] 读 {NODES} 失败：{exc}", flush=True)
        return {}


def save_nodes(nodes: dict[str, dict]) -> None:
    """0600 落盘：token 等价于设备的长期口令。"""
    tmp = NODES + ".tmp"
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        json.dump(nodes, f, ensure_ascii=False, indent=2, sort_keys=True)
    os.replace(tmp, NODES)
    os.chmod(NODES, 0o600)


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


# ---------------------------------------------------------------- 签名

def canonical(method: str, path: str, node: str, seq: int, kind: str) -> bytes:
    return f"{method}\n{path}\n{node}\n{seq}\n{kind}".encode()


def sign(token_hex: str, method: str, path: str, node: str, seq: int,
         kind: str) -> str:
    key = bytes.fromhex(token_hex)
    return hmac.new(key, canonical(method, path, node, seq, kind),
                    hashlib.sha256).hexdigest()


def parse_auth(header: str) -> tuple[str, int, str] | None:
    """解析 `M35 <node>:<seq>:<hmac_hex>`，非法返回 None。"""
    if not header.startswith("M35 "):
        return None
    rest = header[4:]
    parts = rest.split(":")
    if len(parts) != 3:
        return None
    node, seq_s, mac = parts
    if not node or len(node) > 15:
        return None
    if not seq_s.isdigit() or len(seq_s) > 10:
        return None
    if len(mac) != 64 or any(c not in "0123456789abcdefABCDEF" for c in mac):
        return None
    return node, int(seq_s), mac.lower()


# ---------------------------------------------------------------- HTTP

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

    def _reject(self, code: int, err: str, **extra) -> None:
        """拒收时关连接：body 没读，keep-alive 会错位。"""
        self.close_connection = True
        self._json(code, {"err": err, **extra})

    def _drain(self, length: int) -> None:
        remaining = length
        while remaining > 0:
            chunk = self.rfile.read(min(65536, remaining))
            if not chunk:
                break
            remaining -= len(chunk)

    # ------------------------------------------------------------ /ingest

    def do_POST(self):
        if self.path != "/ingest":
            self._reject(404, "no such endpoint")
            return

        hdr_node = self.headers.get("X-Node-Id", "")
        hdr_seq = int(self.headers.get("X-Seq", "0") or 0)
        kind = self.headers.get("X-Kind", "audio")
        length = int(self.headers.get("Content-Length", "0"))

        node = hdr_node
        seq = hdr_seq

        auth = self.headers.get("Authorization", "")
        if auth:
            parsed = parse_auth(auth)
            if parsed is None:
                self._reject(401, "malformed authorization")
                return
            a_node, a_seq, a_mac = parsed
            if hdr_node and a_node != hdr_node:
                self._reject(401, "node mismatch")
                return
            if hdr_seq and a_seq != hdr_seq:
                self._reject(401, "seq mismatch")
                return
            node, seq = a_node, a_seq

            with _state_lock:
                rec = dict(_nodes.get(node) or {})
            if not rec:
                self._reject(403, "unknown node", hint="先 --pair 配对")
                return
            want = sign(rec["token"], "POST", "/ingest", node, seq, kind)
            if not hmac.compare_digest(want, a_mac):
                print(f"[auth] 签名不对 node={node} seq={seq}", flush=True)
                self._reject(401, "bad signature")
                return
        else:
            with _state_lock:
                known = node in _nodes
            if known:
                self._reject(401, "signature required")
                return
            if not _allow_anonymous:
                self._reject(403, "anonymous rejected",
                             hint="固件需配对；调试可加 --allow-anonymous")
                return

        if not node:
            self._reject(400, "missing node id")
            return

        # seq 单调：重放与回退都拒（409 让板子把该分片标成已处理，不再纠缠）
        last = None
        with _state_lock:
            rec = _nodes.get(node)
            if rec:
                last = rec.get("last_seq")
        if last is not None and seq <= last:
            print(f"[auth] seq 回退/重复 node={node} seq={seq} last={last}", flush=True)
            self._drain(length)
            self._json(409, {"err": "stale seq", "last": last})
            return

        d = _node_dir(node)
        ext = "wav" if kind == "audio" else ("jpg" if kind == "photo" else "bin")
        path = os.path.join(d, f"{kind}_{seq:05d}.{ext}")

        if os.path.exists(path):
            self._drain(length)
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
            if node in _nodes:
                _nodes[node]["last_seq"] = seq
                save_nodes(_nodes)

        self._json(200, {"ok": 1})
        on_chunk(node, seq, path)

    # ------------------------------------------------------------ GET

    def do_GET(self):
        if self.path == "/bootstrap":
            node = self.headers.get("X-Node-Id", "")
            with _state_lock:
                known = node in _nodes
                seq = _nodes.get(node, {}).get("last_seq", 0)
            if not known:
                self._reject(403, "unknown node", hint="先在手机上 --pair 配对一次")
                return
            self._json(200, {
                "node": node,
                "session": SESSION_ID,
                "rate": SPEECH_RATE,
                "greet": GREET_TEXT,
                "pack_chars": context_pack_chars(),
                "seq": seq,
                "ts": int(time.time()),
            })
            return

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
                paired = {k: {"last_seq": v.get("last_seq")} for k, v in _nodes.items()}
            self._json(200, {"nodes": seen, "paired": paired, "inbox": INBOX,
                             "anonymous_allowed": _allow_anonymous})
            return

        self._json(404, {"err": "no such endpoint"})


# ---------------------------------------------------------------- 配对客户端

def local_ip_for(target: str) -> str:
    """探一下对端地址用哪块网卡出去，用来填默认 host。"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect((target, 80))
        return s.getsockname()[0]
    except OSError:
        return "0.0.0.0"
    finally:
        s.close()


def do_pair(host: str, code: str, ssid: str, wifi_pass: str, port: int,
            host_override: str | None) -> int:
    base = host if host.startswith("http") else f"http://{host}"
    bare = base.split("//", 1)[1].split(":")[0]
    host_field = host_override or f"{local_ip_for(bare)}:{port}"

    body = urlencode({"code": code, "ssid": ssid, "pass": wifi_pass,
                      "host": host_field}).encode()
    req = Request(base + "/pair", data=body, method="POST",
                  headers={"Content-Type": "application/x-www-form-urlencoded"})
    print(f"[pair] POST {base}/pair  ssid={ssid} host={host_field}", flush=True)
    try:
        with urlopen(req, timeout=10) as resp:
            raw = resp.read().decode("utf-8", "replace")
            status = resp.status
    except Exception as exc:  # URLError / HTTPError / timeout
        status = getattr(exc, "code", None)
        try:
            raw = exc.read().decode("utf-8", "replace")   # type: ignore[attr-defined]
        except Exception:
            raw = str(exc)
        print(f"[pair] 失败 HTTP {status}: {raw}", flush=True)
        if status is None:
            print("[pair] 连不上设备：先把电脑连到设备热点 M35-XXXXXX"
                  "（密码在串口日志里），例如\n"
                  "       nmcli dev wifi connect M35-XXXXXX password <热点密码>",
                  flush=True)
        return 1

    if status != 200:
        print(f"[pair] 失败 HTTP {status}: {raw}", flush=True)
        return 1

    try:
        obj = json.loads(raw)
        node, token = obj["node"], obj["token"]
    except (ValueError, KeyError):
        print(f"[pair] 返回格式异常: {raw}", flush=True)
        return 1

    with _state_lock:
        _nodes[node] = {"token": token, "last_seq": -1,
                        "paired_at": int(time.time()), "host": host_field}
        save_nodes(_nodes)

    print(f"[pair] 成功 node={node}", flush=True)
    print(f"       token 已写入 {NODES}（0600）: {token[:8]}…", flush=True)
    print("[pair] 设备 1.2 s 后重启并连家里 Wi-Fi；断开热点，正常起服务即可", flush=True)
    return 0


# ---------------------------------------------------------------- mDNS（可选）

def start_mdns(port: int) -> None:
    try:
        from zeroconf import ServiceInfo, Zeroconf  # type: ignore
    except ImportError:
        print("[mdns] 未安装 zeroconf，跳过广播（pip install zeroconf 可启用）", flush=True)
        return

    ip = local_ip_for("8.8.8.8")
    info = ServiceInfo(
        "_butler._tcp.local.",
        "Butler Node Receiver._butler._tcp.local.",
        addresses=[socket.inet_aton(ip)],
        port=port,
        properties={"v": "1"},
        server="butler-receiver.local.",
    )
    zc = Zeroconf()
    zc.register_service(info)
    print(f"[mdns] 广播 _butler._tcp.local. -> {ip}:{port}", flush=True)


# ---------------------------------------------------------------- main

def main() -> None:
    global _allow_anonymous, _nodes

    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8421)
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--pair", metavar="IP", help="配对模式：设备热点地址，如 192.168.4.1")
    ap.add_argument("--code", help="6 位配对码（串口日志里）")
    ap.add_argument("--ssid", help="设备要连的 Wi-Fi 名称")
    ap.add_argument("--wifi-pass", default="", help="设备要连的 Wi-Fi 密码")
    ap.add_argument("--device-host", default=None,
                    help="告诉设备的回连地址，默认本机 IP:port")
    ap.add_argument("--allow-anonymous", action="store_true",
                    help="放行未签名节点（兼容老固件，仅调试用）")
    ap.add_argument("--no-mdns", action="store_true", help="不广播 mDNS")
    args = ap.parse_args()

    os.makedirs(INBOX, exist_ok=True)
    os.makedirs(OUTBOX, exist_ok=True)

    with _state_lock:
        _nodes = load_nodes()
    _allow_anonymous = args.allow_anonymous

    if args.pair:
        if not args.code or not args.ssid:
            print("--pair 需要同时给 --code 和 --ssid", file=sys.stderr)
            raise SystemExit(2)
        raise SystemExit(do_pair(args.pair, args.code, args.ssid, args.wifi_pass,
                                 args.port, args.device_host))

    if _allow_anonymous:
        print("[warn] --allow-anonymous 已开启：未配对节点也能上传，仅限调试", flush=True)

    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    print(f"Butler node receiver on http://{args.host}:{args.port}", flush=True)
    print(f"  inbox  {INBOX}\n  outbox {OUTBOX}\n  nodes  {NODES}"
          f"（已配对 {len(_nodes)} 台）", flush=True)
    if not args.no_mdns:
        start_mdns(args.port)
    srv.serve_forever()


if __name__ == "__main__":
    main()