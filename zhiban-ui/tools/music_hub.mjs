#!/usr/bin/env node
/**
 * ZhibanOS 音乐源桥（music hub）
 * ---------------------------------
 * 作用：让小智音箱（C 程序，无法运行 JS）也能用「LX 音源」听歌。
 *
 *  设备  ──HTTP──▶  本桥  ──▶  ① LX 音源脚本（node vm 里跑，取真实播放链接）
 *                            ──▶  ② 网易云公开榜单接口（热门/发现/推荐列表）
 *                            ──▶  ③ 音频下载并转发给设备（设备只认 http://）
 *
 * 用法（电脑或 NAS 上跑，需 Node 18+）：
 *   node tools/music_hub.mjs --port 8766
 *   node tools/music_hub.mjs --port 8766 --source https://lx-ms.pages.dev/src/allinone/latest.js
 *
 * 设备端：影音 → 音乐 → 右上「音乐源」，填 桥地址 + 音源链接即可。
 *
 * 接口：
 *   GET  /health                          健康检查
 *   GET  /api/status                      桥 + 音源状态
 *   GET  /api/source                      当前音源信息
 *   POST /api/source  {"url":"..."}        设置/热更新音源（也可 "code" 直接给脚本内容）
 *   GET  /api/list?board=hot|discover|recommend   榜单列表
 *   GET  /api/search?q=关键词                     搜索
 *   GET  /api/stream?source=wy&key=<id>           取音频并转发（设备下载用）
 *   GET  /api/resolve?source=wy&key=<id>          只返回直链 JSON
 */
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120 Safari/537.36';

/* ---------------- 参数 ---------------- */
function arg(name, def) {
  const i = process.argv.indexOf('--' + name);
  return i > 0 && process.argv[i + 1] ? process.argv[i + 1] : def;
}
const PORT = Number(arg('port', process.env.ZB_HUB_PORT || 8766));
const SOURCE_FILE = arg('source-file', path.join(HERE, 'music_source.js'));
const INIT_SOURCE = arg('source', '');

/* ---------------- LX 音源宿主（vm） ---------------- */
const lxState = {
  inited: null,          // { sources: {wy:{name,actions,qualitys}} }
  handlers: {},          // EVENT_NAMES.request -> fn
  loadedAt: 0,
  sourceUrl: '',
  error: '',
};

function makeLxSandbox() {
  const lx = {
    EVENT_NAMES: {
      request: 'request',
      inited: 'inited',
      updateAlert: 'updateAlert',
    },
    on(name, fn) { lxState.handlers[name] = fn; },
    send(name, data) { if (name === 'inited') lxState.inited = data || null; },
    request(url, options, callback) {
      const opts = options || {};
      const p = (async () => {
        const ctl = new AbortController();
        const t = setTimeout(() => ctl.abort(), opts.timeout || 8000);
        try {
          const res = await fetch(url, {
            method: opts.method || 'GET',
            headers: Object.assign({ 'User-Agent': UA }, opts.headers || {}),
            body: opts.body,
            signal: ctl.signal,
            redirect: 'follow',
          });
          const text = await res.text();
          let body = text;
          try { body = JSON.parse(text); } catch { /* keep text */ }
          if (opts.format === 'buffer') {
            const buf = Buffer.from(text, 'binary');
            if (callback) callback(null, buf, res);
            return buf;
          }
          if (callback) callback(null, body, res);
          return body;
        } catch (e) {
          if (callback) callback(e, null, null);
          throw e;
        } finally {
          clearTimeout(t);
        }
      })();
      p.catch(() => {});
      return p;
    },
    utils: {
      buffer: {
        from: (v, enc) => Buffer.from(v, enc || 'utf8'),
        bufToString: (b, enc) => Buffer.from(b).toString(enc || 'utf8'),
      },
    },
    currentScriptInfo: {},
  };

  const sandbox = {
    console: {
      log: (...a) => console.log('[source]', ...a),
      warn: (...a) => console.warn('[source]', ...a),
      error: (...a) => console.error('[source]', ...a),
    },
    lx,
    fetch,
    Buffer,
    URL,
    URLSearchParams,
    TextEncoder,
    TextDecoder,
    atob: (s) => Buffer.from(s, 'base64').toString('binary'),
    btoa: (s) => Buffer.from(s, 'binary').toString('base64'),
    setTimeout,
    clearTimeout,
    setInterval,
    clearInterval,
    Promise,
    Date,
    Math,
    JSON,
    crypto: globalThis.crypto,
  };
  sandbox.globalThis = sandbox;
  sandbox.window = sandbox;
  return sandbox;
}

function loadSourceCode(code, label) {
  lxState.inited = null;
  lxState.handlers = {};
  lxState.error = '';
  try {
    const ctx = vm.createContext(makeLxSandbox());
    vm.runInContext(code, ctx, { timeout: 15000, filename: label || 'source.js' });
    lxState.loadedAt = Date.now();
    if (!lxState.inited) lxState.error = '音源未回传 inited（可能不是 LX 音源脚本）';
    return true;
  } catch (e) {
    lxState.error = String(e && e.message ? e.message : e);
    return false;
  }
}

async function downloadSource(url) {
  if (!/^https?:\/\//i.test(url)) throw new Error('音源链接必须是 http(s)://');
  const res = await fetch(url, { headers: { 'User-Agent': UA, Accept: '*/*' }, redirect: 'follow' });
  if (!res.ok) throw new Error('下载音源失败 HTTP ' + res.status);
  const len = Number(res.headers.get('content-length') || 0);
  if (len > 4 * 1024 * 1024) throw new Error('音源脚本过大');
  const code = await res.text();
  fs.writeFileSync(SOURCE_FILE, code, 'utf8');
  lxState.sourceUrl = url;
  return code;
}

async function resolveBySource(source, key, quality = '128k') {
  const h = lxState.handlers['request'];
  if (!h) return null;
  try {
    const musicInfo = { songmid: key, songId: Number(key) || key, id: key, hash: key, copyrightId: key };
    const r = h({ source, action: 'musicUrl', info: { type: quality, musicInfo } });
    const url = await Promise.race([
      Promise.resolve(r),
      new Promise((_, rej) => setTimeout(() => rej(new Error('音源超时')), 9000)),
    ]);
    return typeof url === 'string' && /^https?:\/\//i.test(url) ? url : null;
  } catch {
    return null;
  }
}

/* ---------------- 榜单（网易云公开接口） ---------------- */
const BOARDS = {
  hot:       { id: '3778678',  name: '热歌榜' },
  discover:  { id: '3779629',  name: '新歌榜' },
  recommend: { id: '19723756', name: '飙升榜' },
};

async function neteaseJson(url) {
  const res = await fetch(url, {
    headers: { 'User-Agent': UA, Referer: 'https://music.163.com/', Cookie: 'appver=2.0.2' },
    redirect: 'follow',
  });
  const text = await res.text();
  return JSON.parse(text);
}

async function fetchBoard(board) {
  const b = BOARDS[board] || BOARDS.hot;
  const j = await neteaseJson(`https://music.163.com/api/playlist/detail?id=${b.id}`);
  const list = (j && j.result && (j.result.tracks || (j.playlist && j.playlist.tracks))) || [];
  const items = list.slice(0, 60).map((t, i) => ({
    i,
    title: String(t.name || ''),
    artist: (t.artists || t.ar || []).map((a) => a.name).filter(Boolean).join('/'),
    album: t.album ? t.album.name : '',
    source: 'wy',
    key: String(t.id || ''),
  }));
  return { ok: true, board, name: b.name, count: items.length, items };
}

async function searchNetease(q) {
  const j = await neteaseJson(`https://music.163.com/api/search/get?s=${encodeURIComponent(q)}&type=1&limit=30&offset=0`);
  const list = (j && j.result && (j.result.songs || j.result.song)) || [];
  const items = list.map((t, i) => ({
    i,
    title: String(t.name || ''),
    artist: (t.artists || t.ar || []).map((a) => a.name).filter(Boolean).join('/'),
    album: t.album ? t.album.name : '',
    source: 'wy',
    key: String(t.id || ''),
  }));
  return { ok: true, q, count: items.length, items };
}

/* ---------------- 取链：音源优先，网易外链兜底 ---------------- */
async function resolveUrl(source, key) {
  let url = null;
  if (lxState.inited) url = await resolveBySource(source || 'wy', key);
  if (!url) {
    if ((source || 'wy') === 'wy') url = `https://music.163.com/song/media/outer/url?id=${encodeURIComponent(key)}.mp3`;
    else url = `https://music.163.com/song/media/outer/url?id=${encodeURIComponent(key)}.mp3`;
  }
  return url;
}

/* ---------------- HTTP ---------------- */
function json(res, code, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(code, {
    'Content-Type': 'application/json; charset=utf-8',
    'Access-Control-Allow-Origin': '*',
    'Content-Length': Buffer.byteLength(body),
  });
  res.end(body);
}

function readBody(req) {
  return new Promise((resolve) => {
    let buf = '';
    req.on('data', (c) => { buf += c; if (buf.length > 1e6) req.destroy(); });
    req.on('end', () => {
      let obj = {};
      try { obj = JSON.parse(buf || '{}'); } catch { obj = {}; }
      resolve(obj);
    });
  });
}

const server = http.createServer(async (req, res) => {
  const u = new URL(req.url, 'http://127.0.0.1');
  try {
    if (u.pathname === '/health') return json(res, 200, { ok: true, service: 'zhiban-music-hub' });

    if (u.pathname === '/api/status') {
      const srcs = (lxState.inited && lxState.inited.sources) || {};
      return json(res, 200, {
        ok: true,
        source: lxState.sourceUrl,
        loaded: !!lxState.inited,
        error: lxState.error,
        platforms: Object.keys(srcs),
        meta: (lxState.inited && lxState.inited.meta) || null,
        boards: BOARDS,
      });
    }

    if (u.pathname === '/api/source' && req.method === 'GET') {
      const srcs = (lxState.inited && lxState.inited.sources) || {};
      return json(res, 200, {
        ok: !!lxState.inited,
        url: lxState.sourceUrl,
        loaded: !!lxState.inited,
        error: lxState.error,
        platforms: Object.keys(srcs),
      });
    }

    if (u.pathname === '/api/source' && req.method === 'POST') {
      const body = await readBody(req);
      try {
        let code = body.code || '';
        if (!code) {
          if (!body.url) return json(res, 400, { ok: false, error: '缺少 url' });
          code = await downloadSource(String(body.url));
        }
        const ok = loadSourceCode(code, 'music_source.js');
        const srcs = (lxState.inited && lxState.inited.sources) || {};
        return json(res, ok ? 200 : 400, {
          ok, loaded: !!lxState.inited, error: lxState.error,
          url: lxState.sourceUrl, platforms: Object.keys(srcs),
        });
      } catch (e) {
        return json(res, 400, { ok: false, error: String(e.message || e) });
      }
    }

    if (u.pathname === '/api/list') {
      const board = u.searchParams.get('board') || 'hot';
      const data = await fetchBoard(board);
      return json(res, 200, data);
    }

    if (u.pathname === '/api/search') {
      const q = u.searchParams.get('q') || '';
      if (!q) return json(res, 400, { ok: false, error: '缺少 q' });
      const data = await searchNetease(q);
      return json(res, 200, data);
    }

    if (u.pathname === '/api/resolve') {
      const source = u.searchParams.get('source') || 'wy';
      const key = u.searchParams.get('key') || '';
      if (!key) return json(res, 400, { ok: false, error: '缺少 key' });
      const url = await resolveUrl(source, key);
      return json(res, 200, { ok: !!url, url: url || '', source, key, via: lxState.inited ? 'source-first' : 'netease-outer' });
    }

    if (u.pathname === '/api/stream') {
      const source = u.searchParams.get('source') || 'wy';
      const key = u.searchParams.get('key') || '';
      if (!key) return json(res, 400, { ok: false, error: '缺少 key' });
      const url = await resolveUrl(source, key);
      if (!url) return json(res, 502, { ok: false, error: '取链失败' });
      const upstream = await fetch(url, { headers: { 'User-Agent': UA, Referer: 'https://music.163.com/' }, redirect: 'follow' });
      if (!upstream.ok) return json(res, 502, { ok: false, error: '音频下载失败 HTTP ' + upstream.status });
      const len = upstream.headers.get('content-length');
      const ctype = upstream.headers.get('content-type') || 'audio/mpeg';
      res.writeHead(200, Object.assign(
        { 'Content-Type': ctype, 'Cache-Control': 'no-store' },
        len ? { 'Content-Length': len } : {},
      ));
      const buf = Buffer.from(await upstream.arrayBuffer());
      return res.end(buf);
    }

    return json(res, 404, { ok: false, error: 'not found' });
  } catch (e) {
    return json(res, 500, { ok: false, error: String((e && e.message) || e) });
  }
});

/* ---------------- 启动 ---------------- */
async function boot() {
  const src = INIT_SOURCE || (fs.existsSync(SOURCE_FILE) ? '' : '');
  if (INIT_SOURCE) {
    try {
      const code = await downloadSource(INIT_SOURCE);
      const ok = loadSourceCode(code, 'music_source.js');
      console.log('[hub] 音源加载', ok ? '成功' : '失败: ' + lxState.error, INIT_SOURCE);
    } catch (e) {
      console.error('[hub] 音源下载失败:', e.message);
    }
  } else if (fs.existsSync(SOURCE_FILE)) {
    const ok = loadSourceCode(fs.readFileSync(SOURCE_FILE, 'utf8'), 'music_source.js');
    console.log('[hub] 已载入本地音源缓存', ok ? '成功' : '失败: ' + lxState.error);
  }
  void src;
  server.listen(PORT, '0.0.0.0', () => {
    console.log(`[hub] 音乐源桥已启动  http://0.0.0.0:${PORT}`);
    console.log(`[hub] 榜单: hot=${BOARDS.hot.name} discover=${BOARDS.discover.name} recommend=${BOARDS.recommend.name}`);
    console.log('[hub] 设备端填写：影音 → 音乐 → 音乐源 → 桥地址 http://<本机局域网IP>:' + PORT);
  });
}
boot();
