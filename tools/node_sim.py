#!/usr/bin/env python3
"""模拟板子，验证主机接收端（不接硬件也能跑通整条链路）。

    python3 butler_node_receiver.py --port 8421 &
    python3 node_sim.py --host 127.0.0.1:8421

它会：POST 两个 30 秒 WAV 分片 → 读 /command → 若 speak=1 就拉 /speak 落盘。

接收端默认拒绝未签名节点（403）。调试时二选一：
    python3 node_sim.py --host 127.0.0.1:8421 --token <nodes.json 里的 token>
    python3 butler_node_receiver.py --allow-anonymous   # 仅本机调试
"""
import argparse
import hashlib
import hmac
import io
import json
import os
import struct
import urllib.request
import wave

NODE = "M35-SIM01"


def make_wav(seconds: int, tone_hz: int = 440) -> bytes:
    """生成一段正弦波 16k/16bit/单声道 WAV，用标准库写。"""
    import math
    frames = []
    for i in range(16000 * seconds):
        frames.append(int(3000 * math.sin(2 * math.pi * tone_hz * i / 16000)))
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(struct.pack("<%dh" % len(frames), *frames))
    return buf.getvalue()


def sign(token_hex: str, seq: int, kind: str = "audio") -> str:
    key = bytes.fromhex(token_hex)
    msg = f"POST\n/ingest\n{NODE}\n{seq}\n{kind}".encode()
    return hmac.new(key, msg, hashlib.sha256).hexdigest()


def post(url: str, data: bytes, seq: int, token_hex: str | None) -> int:
    req = urllib.request.Request(url + "/ingest", data=data, method="POST")
    req.add_header("X-Node-Id", NODE)
    if token_hex:
        mac = sign(token_hex, seq)
        req.add_header("Authorization", f"M35 {NODE}:{seq}:{mac}")
    req.add_header("X-Seq", str(seq))
    req.add_header("X-Kind", "audio")
    req.add_header("Content-Type", "audio/wav")
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status
    except urllib.error.HTTPError as e:
        return e.code


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1:8421")
    ap.add_argument("--chunks", type=int, default=2)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "sim_out"))
    ap.add_argument("--token", help="已配对 token（64 hex）；不给就用 --allow-anonymous 模式")
    args = ap.parse_args()

    base = "http://" + args.host
    os.makedirs(args.out, exist_ok=True)

    token = args.token
    if not token:
        nodes_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "nodes.json")
        if os.path.exists(nodes_path):
            try:
                token = json.load(open(nodes_path, encoding="utf-8")).get(NODE, {}).get("token")
            except ValueError:
                token = None
    print(f"[sim] node={NODE} -> {base} 签名={'有' if token else '无（需 --allow-anonymous）'}")
    for i in range(1, args.chunks + 1):
        wav = make_wav(2)                       # 2 秒就够快，板子上是 30 秒
        code = post(base, wav, i, token)
        print(f"[sim] POST seq={i} -> {code} ({len(wav)} B)")

    req = urllib.request.Request(base + "/command")
    req.add_header("X-Node-Id", NODE)
    with urllib.request.urlopen(req, timeout=10) as r:
        cmd = r.read().decode()
    print(f"[sim] command -> {cmd}")

    if '"speak": 1' in cmd or '"speak":1' in cmd:
        req = urllib.request.Request(base + "/speak")
        req.add_header("X-Node-Id", NODE)
        with urllib.request.urlopen(req, timeout=10) as r:
            data = r.read()
        path = os.path.join(args.out, "speak_from_host.wav")
        open(path, "wb").write(data)
        print(f"[sim] /speak saved {path} ({len(data)} B)")
    else:
        print("[sim] 主机没有要播的内容（outbox 为空，属正常）")

    with urllib.request.urlopen(base + "/status", timeout=10) as r:
        print("[sim] status ->", r.read().decode())


if __name__ == "__main__":
    main()
