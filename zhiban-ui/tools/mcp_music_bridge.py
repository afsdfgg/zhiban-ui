#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""影音 · 小智点歌 MCP 桥（可选组件，跑在 NAS / 电脑 / 任意能访问设备的主机上）

为什么需要它：小智（xiaozhi.me 智能体）只能调用「MCP 接入点」暴露的工具，
而设备本身在家庭局域网里，云端无法直连。这个脚本把设备 :9002 的音乐接口
包装成标准 MCP 工具，你把它的公网地址填进小智控制台的 MCP 接入点即可，
之后说「小智，放一首小星星」就会走到设备上播放。

用法：
    python3 mcp_music_bridge.py --device 192.168.1.23 --port 8765
    # 局域网自测：curl -s http://127.0.0.1:8765/ -d '{"jsonrpc":"2.0","id":1,"method":"tools/list"}'

对外暴露的工具：
    play_music(query)        按歌名模糊搜索并播放（设备会自动切到音乐播放页）
    list_music(limit)        查看设备歌单
    music_control(action)    play / pause / toggle / next / prev / stop

设备端接口（zhiban-ui 内置，端口 9002）：
    GET  /api/music/status          当前播放状态
    GET  /api/music/list            歌单
    POST /api/music/play            {"q":"歌名"} 或 {"idx":0}
    POST /api/music/control         {"action":"pause"}
    POST /api/music/push            {"url":"http://.../a.mp3"}
手机扫码推歌页： http://<设备IP>:9002/music
"""

import argparse
import json
import sys
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DEVICE = "192.168.1.1"
PORT = 8765
TIMEOUT = 8

TOOLS = [
    {
        "name": "play_music",
        "description": "在智伴1X设备上按歌名搜索并播放本地歌曲（歌单来自语音/手机推送的音乐）。",
        "inputSchema": {
            "type": "object",
            "properties": {
                "query": {"type": "string", "description": "歌名或文件名关键词，例如 小星星"},
            },
            "required": ["query"],
        },
    },
    {
        "name": "list_music",
        "description": "查看设备上已有的歌曲列表。",
        "inputSchema": {
            "type": "object",
            "properties": {
                "limit": {"type": "integer", "description": "最多返回多少首，默认 20", "default": 20},
            },
        },
    },
    {
        "name": "music_control",
        "description": "控制设备音乐播放：play/pause/toggle/next/prev/stop。",
        "inputSchema": {
            "type": "object",
            "properties": {
                "action": {
                    "type": "string",
                    "enum": ["play", "pause", "toggle", "next", "prev", "stop"],
                },
            },
            "required": ["action"],
        },
    },
]


def http_json(method, path, payload=None):
    url = "http://%s:9002%s" % (DEVICE, path)
    data = None
    headers = {}
    if payload is not None:
        data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=TIMEOUT) as resp:
            return json.loads(resp.read().decode("utf-8", "replace") or "{}")
    except urllib.error.HTTPError as e:
        body = e.read().decode("utf-8", "replace")
        try:
            return json.loads(body)
        except Exception:
            return {"ok": False, "error": "HTTP %s" % e.code}
    except Exception as e:  # 设备离线 / IP 填错
        return {"ok": False, "error": "设备不可达：%s" % e}


def call_tool(name, args):
    if name == "play_music":
        q = (args.get("query") or "").strip()
        if not q:
            return "请告诉我歌名"
        r = http_json("POST", "/api/music/play", {"q": q})
        if r.get("ok"):
            return "正在播放《%s》" % r.get("title", q)
        if r.get("error"):
            return "播放失败：" + str(r.get("error"))
        return "歌单里没找到《%s》，可以换个关键词，或让家长扫码推歌" % q

    if name == "list_music":
        r = http_json("GET", "/api/music/list")
        items = r.get("items") or []
        limit = int(args.get("limit") or 20)
        if not items:
            return "设备上还没有歌曲，扫码打开 /music 页面推送一首吧"
        lines = ["共 %d 首：" % len(items)]
        for it in items[:limit]:
            lines.append("%d. %s" % (it.get("i", 0) + 1, it.get("title", "")))
        return "\n".join(lines)

    if name == "music_control":
        action = args.get("action") or ""
        r = http_json("POST", "/api/music/control", {"action": action})
        return "已执行 %s" % action if r.get("ok") else "控制失败：%s" % r.get("error", "")

    return "未知工具：" + name


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # 静音，避免刷屏
        pass

    def _send(self, code, obj):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        # 健康检查；MCP 客户端一般用 POST
        if self.path in ("/", "/healthz"):
            self._send(200, {"ok": True, "device": DEVICE, "tools": [t["name"] for t in TOOLS]})
        else:
            self._send(404, {"error": "not found"})

    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length) if length else b"{}"
        try:
            msg = json.loads(raw.decode("utf-8"))
        except Exception:
            self._send(400, {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "parse error"}})
            return

        rid = msg.get("id")
        method = msg.get("method") or ""
        params = msg.get("params") or {}

        if method == "initialize":
            self._send(200, {
                "jsonrpc": "2.0",
                "id": rid,
                "result": {
                    "protocolVersion": params.get("protocolVersion") or "2024-11-05",
                    "capabilities": {"tools": {"listChanged": False}},
                    "serverInfo": {"name": "zhiban-music-bridge", "version": "1.0.0"},
                },
            })
            return

        if method in ("notifications/initialized", "initialized"):
            self._send(200, {"jsonrpc": "2.0", "id": rid, "result": {}})
            return

        if method == "tools/list":
            self._send(200, {"jsonrpc": "2.0", "id": rid, "result": {"tools": TOOLS}})
            return

        if method == "tools/call":
            name = params.get("name") or ""
            args = params.get("arguments") or {}
            try:
                text = call_tool(name, args)
            except Exception as e:
                text = "工具执行异常：%s" % e
            self._send(200, {
                "jsonrpc": "2.0",
                "id": rid,
                "result": {"content": [{"type": "text", "text": text}], "isError": False},
            })
            return

        if method == "ping":
            self._send(200, {"jsonrpc": "2.0", "id": rid, "result": {}})
            return

        self._send(200, {
            "jsonrpc": "2.0",
            "id": rid,
            "error": {"code": -32601, "message": "method not found: %s" % method},
        })


def main():
    global DEVICE, PORT
    ap = argparse.ArgumentParser(description="智伴1X 影音 · 小智点歌 MCP 桥")
    ap.add_argument("--device", default=DEVICE, help="设备局域网 IP，如 192.168.1.23")
    ap.add_argument("--port", type=int, default=PORT, help="本地监听端口，默认 8765")
    args = ap.parse_args()
    DEVICE = args.device
    PORT = args.port

    probe = http_json("GET", "/api/music/status")
    if probe.get("ok"):
        print("[ok] 已连上设备 %s：共 %d 首，%s" %
              (DEVICE, probe.get("count", 0), "播放中" if probe.get("playing") else "未播放"))
    else:
        print("[warn] 暂时连不上设备 %s（%s），服务仍会启动" % (DEVICE, probe.get("error", "")))
    print("MCP 桥已监听 http://0.0.0.0:%d/  → 设备 %s:9002" % (PORT, DEVICE))
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
