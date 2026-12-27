#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""影音 · 小智点歌 MCP 桥（可选组件，跑在 NAS / 电脑 / 任意能访问设备的主机上）

为什么需要它：小智（xiaozhi.me 智能体）只能调用「MCP 接入点」暴露的工具，
而设备本身在家庭局域网里，云端无法直连。这个脚本把设备 :9002 的音乐接口
包装成标准 MCP 工具，你把它的公网地址填进小智控制台的 MCP 接入点即可。

用法：
    python3 mcp_music_bridge.py --device 192.168.1.23 --port 8765
    # 局域网自测：
    curl -s http://127.0.0.1:8765/ -d '{"jsonrpc":"2.0","id":1,"method":"tools/list"}'
    curl -s http://127.0.0.1:8765/ -d '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"search_music","arguments":{"query":"起风了"}}}'

对外暴露的工具：
    search_music(query, play, limit)   在音乐源里搜索（默认直接播第一首）——小智点歌首选
    play_board(board, index)           播放榜单第 N 首（热门 / 发现 / 推荐）
    list_board(board, limit)           看看榜单里有什么
    play_source(source, key, title)    按平台 + key 精确播放（搜索结果里拿到的 key）
    play_music(query)                  只在设备本地歌单里找（音乐源没配时兜底）
    list_music(limit)                  查看设备本地歌单
    music_control(action)              play / pause / toggle / next / prev / stop

链路说明：搜索与榜单都由设备端转发给「音乐源桥」（电脑/NAS 上的 music_hub.mjs），
所以这里不需要知道桥地址；设备知道自己配置的桥。设备拿到 source+key 后经桥取链、
下载到 /mnt/udisk/music 再本地播放。

设备端接口（zhiban-ui 内置，端口 9002）：
    GET  /api/music/status          当前播放状态
    GET  /api/music/list            本地歌单
    GET  /api/music/source          音乐源配置与状态
    GET  /api/music/board?board=    榜单（hot / discover / recommend）
    GET  /api/music/search?q=       搜索音乐源
    POST /api/music/playkey         {"source":"wy","key":"...","title":"...","artist":"..."}
    POST /api/music/playboard       {"board":"hot","idx":0}
    POST /api/music/play            {"q":"歌名"} 或 {"idx":0}
    POST /api/music/control         {"action":"pause"}
    POST /api/music/push            {"url":"http://.../a.mp3"}
手机扫码页： http://<设备IP>:9002/music
"""

import argparse
import json
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DEVICE = "192.168.1.1"
DEVICE_PORT = 9002
PORT = 8765
TIMEOUT = 12

BOARDS = ["hot", "discover", "recommend"]
BOARD_NAMES = {"hot": "热门", "discover": "发现", "recommend": "推荐"}

TOOLS = [
    {
        "name": "search_music",
        "description": (
            "在设备的音乐源（在线曲库，含网易云/QQ/酷我等平台）里搜索歌曲并播放。"
            "用户说「放一首X」「找一下X」「来首歌」时优先用这个。"
            "默认直接播放搜到的第一首；把 play 设为 false 可以只返回候选列表。"
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "query": {"type": "string", "description": "歌名或歌手，例如 起风了 / 周杰伦"},
                "play": {"type": "boolean", "description": "是否直接播放第一首，默认 true", "default": True},
                "limit": {"type": "integer", "description": "最多返回几首候选，默认 8", "default": 8},
            },
            "required": ["query"],
        },
    },
    {
        "name": "play_board",
        "description": "播放设备音乐源榜单里的第 N 首。榜单：hot=热门（热歌榜）、discover=发现（新歌榜）、recommend=推荐（飙升榜）。",
        "inputSchema": {
            "type": "object",
            "properties": {
                "board": {"type": "string", "enum": BOARDS, "description": "榜单，默认 hot"},
                "index": {"type": "integer", "description": "第几首，从 1 开始，默认 1", "default": 1},
            },
        },
    },
    {
        "name": "list_board",
        "description": "查看设备音乐源榜单内容（热门 / 发现 / 推荐），用来回答「现在流行什么歌」。",
        "inputSchema": {
            "type": "object",
            "properties": {
                "board": {"type": "string", "enum": BOARDS, "description": "榜单，默认 hot"},
                "limit": {"type": "integer", "description": "最多返回几首，默认 10", "default": 10},
            },
        },
    },
    {
        "name": "play_source",
        "description": "按平台 + key 精确播放音乐源里的一首歌（key 来自 search_music / list_board 的返回）。",
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string", "description": "平台代码，如 wy / tx / kw / kg / mg，默认 wy"},
                "key": {"type": "string", "description": "歌曲 key（数字或字符串 id）"},
                "title": {"type": "string", "description": "歌名，用于屏幕显示，可不填"},
                "artist": {"type": "string", "description": "歌手，可不填"},
            },
            "required": ["key"],
        },
    },
    {
        "name": "play_music",
        "description": "只在设备本地歌单里按歌名找并播放（音乐源没配或搜索不到时的兜底）。",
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
        "description": "查看设备上已下载/推送的本地歌曲列表。",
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
    url = "http://%s:%d%s" % (DEVICE, DEVICE_PORT, path)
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


def truthy(v, default=True):
    if v is None:
        return default
    if isinstance(v, bool):
        return v
    return str(v).strip().lower() not in ("false", "0", "no", "off", "")


def song_line(i, it):
    title = it.get("title") or ""
    artist = it.get("artist") or ""
    return "%d. %s%s" % (i, title, (" - " + artist) if artist else "")


def play_item(it):
    """把搜索结果里的某一首交给设备播放"""
    r = http_json("POST", "/api/music/playkey", {
        "source": it.get("source") or "wy",
        "key": it.get("key") or "",
        "title": it.get("title") or "",
        "artist": it.get("artist") or "",
    })
    if r.get("ok"):
        return True, "正在播放《%s》%s" % (it.get("title") or "", (" - " + it.get("artist")) if it.get("artist") else "")
    return False, str(r.get("error") or r.get("msg") or "点播失败")


def search_hub(q, tries=30, delay=0.4):
    """设备端搜索是异步的：第一次返回 pending，随后轮询同一 q 直到出结果（避免卡住设备 UI）"""
    path = "/api/music/search?q=" + urllib.parse.quote(q)
    last = {"ok": False, "error": "搜索超时", "items": []}
    for _ in range(tries):
        r = http_json("GET", path)
        if not r.get("pending"):
            return r
        last = r
        time.sleep(delay)
    last["error"] = "搜索超时（桥离线或音源响应太慢）"
    return last


def board_items(board, limit=10):
    board = board if board in BOARDS else "hot"
    r = http_json("GET", "/api/music/board?board=%s" % board)
    items = r.get("items") or []
    return board, r, items[:limit]


def call_tool(name, args):
    if name == "search_music":
        q = (args.get("query") or "").strip()
        if not q:
            return "请告诉我歌名或歌手"
        r = search_hub(q)
        items = r.get("items") or []
        if not r.get("ok") and not items:
            # 音乐源没配好时，退回本地歌单
            local = http_json("POST", "/api/music/play", {"q": q})
            if local.get("ok"):
                return "音乐源不可用（%s），已在本地歌单播放《%s》" % (
                    r.get("error") or "未配置", local.get("title", q))
            return "音乐源搜不到（%s），本地歌单也没有《%s》。可以让家长在手机页配置音乐源" % (
                r.get("error") or "未配置", q)
        if not items:
            local = http_json("POST", "/api/music/play", {"q": q})
            if local.get("ok"):
                return "音乐源里没有《%s》，已播放本地歌单里的《%s》" % (q, local.get("title", q))
            return "音乐源和本地歌单都没找到《%s》" % q

        limit = int(args.get("limit") or 8)
        if truthy(args.get("play"), True):
            ok, msg = play_item(items[0])
            return msg if ok else "找到了《%s》，但%s" % (items[0].get("title", q), msg.replace("点播失败", "点播失败：", 1))

        lines = ["音乐源里找到 %d 首：" % len(items)]
        for i, it in enumerate(items[:limit], 1):
            lines.append(song_line(i, it))
        lines.append("想听哪首就说歌名，或直接说「放第一首」。")
        return "\n".join(lines)

    if name == "play_board":
        board = args.get("board") or "hot"
        board = board if board in BOARDS else "hot"
        try:
            index = int(args.get("index") or 1)
        except Exception:
            index = 1
        if index < 1:
            index = 1
        _, r, items = board_items(board, limit=60)
        if not items:
            return "榜单「%s」暂时没有内容，检查音乐源是否配置并在线" % BOARD_NAMES[board]
        if index > len(items):
            index = len(items)
        it = items[index - 1]
        res = http_json("POST", "/api/music/playboard", {"board": board, "idx": index - 1})
        if res.get("ok"):
            return "正在播放%s榜第 %d 首《%s》%s" % (
                BOARD_NAMES[board], index, it.get("title", ""),
                (" - " + it.get("artist")) if it.get("artist") else "")
        return "播放失败：%s" % (res.get("error") or res.get("msg") or "")

    if name == "list_board":
        board, r, items = board_items(args.get("board") or "hot", int(args.get("limit") or 10))
        if not items:
            return "榜单「%s」暂时没有内容（音乐源未配置或桥离线）" % BOARD_NAMES[board]
        lines = ["%s榜（%s）共 %d 首：" % (BOARD_NAMES[board], board, r.get("count") or len(items))]
        for i, it in enumerate(items, 1):
            lines.append(song_line(i, it))
        return "\n".join(lines)

    if name == "play_source":
        key = (args.get("key") or "").strip()
        if not key:
            return "请给出要播放的歌曲 key"
        ok, msg = play_item({
            "source": args.get("source") or "wy",
            "key": key,
            "title": args.get("title") or "",
            "artist": args.get("artist") or "",
        })
        return msg

    if name == "play_music":
        q = (args.get("query") or "").strip()
        if not q:
            return "请告诉我歌名"
        r = http_json("POST", "/api/music/play", {"q": q})
        if r.get("ok"):
            return "正在播放《%s》" % r.get("title", q)
        if r.get("error"):
            return "播放失败：" + str(r.get("error"))
        return "本地歌单里没找到《%s》，试试让我在音乐源里搜一下" % q

    if name == "list_music":
        r = http_json("GET", "/api/music/list")
        items = r.get("items") or []
        limit = int(args.get("limit") or 20)
        if not items:
            return "设备上还没有下载好的歌曲"
        lines = ["本地共 %d 首：" % len(items)]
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
            src = http_json("GET", "/api/music/source")
            self._send(200, {
                "ok": True,
                "device": DEVICE,
                "tools": [t["name"] for t in TOOLS],
                "music_source": {
                    "hub": src.get("hub", ""),
                    "online": src.get("online", 0),
                    "loaded": src.get("loaded", 0),
                    "platforms": src.get("platforms", ""),
                },
            })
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
                    "serverInfo": {"name": "zhiban-music-bridge", "version": "2.0.0"},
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
    global DEVICE, DEVICE_PORT, PORT
    ap = argparse.ArgumentParser(description="智伴1X 影音 · 小智点歌 MCP 桥")
    ap.add_argument("--device", default=DEVICE, help="设备局域网 IP，如 192.168.1.23")
    ap.add_argument("--device-port", type=int, default=DEVICE_PORT, help="设备 Web 端口，默认 9002")
    ap.add_argument("--port", type=int, default=PORT, help="本地监听端口，默认 8765")
    args = ap.parse_args()
    DEVICE = args.device
    DEVICE_PORT = args.device_port
    PORT = args.port

    probe = http_json("GET", "/api/music/status")
    if probe.get("ok"):
        print("[ok] 已连上设备 %s：本地 %d 首，%s" %
              (DEVICE, probe.get("count", 0), "播放中" if probe.get("playing") else "未播放"))
    else:
        print("[warn] 暂时连不上设备 %s（%s），服务仍会启动" % (DEVICE, probe.get("error", "")))

    src = http_json("GET", "/api/music/source")
    if src.get("online"):
        print("[ok] 音乐源：%s（%s）" % (src.get("name") or "已连接", src.get("platforms") or "无平台"))
    else:
        print("[warn] 音乐源未就绪：%s（先在手机页填桥地址 + 音源链接）" % (src.get("error") or "桥离线"))

    print("MCP 桥已监听 http://0.0.0.0:%d/  → 设备 %s:%d" % (PORT, DEVICE, DEVICE_PORT))
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
