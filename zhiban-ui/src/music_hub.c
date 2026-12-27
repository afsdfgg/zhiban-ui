/* 音乐源（LX 音源）桥接：设备端只做 HTTP 取列表 + 下载播放，JS 交给电脑/NAS 上的桥 */
#include "music_hub.h"
#include "net_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONF_PATH "/mnt/udisk/music_source.conf"

static HubStatus g_hs;

/* ---------------- 极简 JSON 取值 ---------------- */
static const char *skip_ws(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

/* 在 p 起始的对象中找 "key" 的字符串值；找不到返回 NULL，值写入 out */
static const char *json_str_field(const char *p, const char *key, char *out, size_t cap) {
    if (!p || !key) return NULL;
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    size_t plen = strlen(pat);
    const char *q = p;
    while ((q = strstr(q, pat)) != NULL) {
        const char *c = skip_ws(q + plen);
        if (*c == ':') {
            c = skip_ws(c + 1);
            if (*c == '"') {
                c++;
                size_t j = 0;
                while (*c && *c != '"' && j + 1 < cap) {
                    if (*c == '\\' && c[1]) {
                        c++;
                        if (*c == 'n' || *c == 't') { c++; continue; }
                        if (*c == 'u' && c[1] && c[2] && c[3] && c[4]) { c += 5; continue; }
                    }
                    out[j++] = *c++;
                }
                out[j] = '\0';
                return q;
            }
            if (*c == 't' || *c == 'f') {
                int v = (*c == 't');
                snprintf(out, cap, "%d", v);
                return q;
            }
            if ((*c >= '0' && *c <= '9') || *c == '-') {
                size_t j = 0;
                while ((*c >= '0' && *c <= '9') || *c == '-' || *c == '.' || *c == 'e' || *c == 'E') {
                    if (j + 1 < cap) out[j++] = *c;
                    c++;
                }
                out[j] = '\0';
                return q;
            }
        }
        q += plen;
    }
    return NULL;
}

/* ---------------- 配置 ---------------- */
static void conf_write(void) {
    FILE *f = fopen(CONF_PATH, "w");
    if (!f) return;
    fprintf(f, "HUB=%s\nSRC=%s\nNAME=%s\nPLAT=%s\n", g_hs.hub, g_hs.src, g_hs.name, g_hs.platforms);
    fclose(f);
}

void hub_load_config(void) {
    memset(&g_hs, 0, sizeof(g_hs));
    snprintf(g_hs.name, sizeof(g_hs.name), "未配置音乐源");
    FILE *f = fopen(CONF_PATH, "r");
    if (!f) return;
    char line[320];
    while (fgets(line, sizeof(line), f)) {
        char *v = strchr(line, '=');
        if (!v) continue;
        *v++ = '\0';
        size_t n = strlen(v);
        while (n > 0 && (v[n - 1] == '\n' || v[n - 1] == '\r')) v[--n] = '\0';
        if (strcmp(line, "HUB") == 0) snprintf(g_hs.hub, sizeof(g_hs.hub), "%s", v);
        else if (strcmp(line, "SRC") == 0) snprintf(g_hs.src, sizeof(g_hs.src), "%s", v);
        else if (strcmp(line, "NAME") == 0) snprintf(g_hs.name, sizeof(g_hs.name), "%s", v);
        else if (strcmp(line, "PLAT") == 0) snprintf(g_hs.platforms, sizeof(g_hs.platforms), "%s", v);
    }
    fclose(f);
    if (g_hs.hub[0]) g_hs.loaded = 1;
}

const HubStatus *hub_status(void) { return &g_hs; }

#ifdef ZB_PREVIEW
/* 桌面预览：伪造一个已连接的桥，便于检查列表页样式 */
void hub_preview_seed(void) {
    memset(&g_hs, 0, sizeof(g_hs));
    snprintf(g_hs.hub, sizeof(g_hs.hub), "http://192.168.31.5:8766");
    snprintf(g_hs.src, sizeof(g_hs.src), "https://lx-ms.pages.dev/src/allinone/latest.js");
    snprintf(g_hs.name, sizeof(g_hs.name), "仓库音源整合 v1.0.0");
    snprintf(g_hs.platforms, sizeof(g_hs.platforms), "wy,tx,kw,kg,mg");
    g_hs.loaded = 1;
    g_hs.online = 1;
}
#endif

/* ---------------- HTTP ---------------- */
static char *buf_alloc(void) { return (char *)malloc(96 * 1024); }

static int url_encode(const char *s, char *out, size_t cap) {
    static const char *hex = "0123456789ABCDEF";
    size_t j = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
            (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            if (j + 1 < cap) out[j++] = (char)*p;
        } else {
            if (j + 3 < cap) {
                out[j++] = '%';
                out[j++] = hex[*p >> 4];
                out[j++] = hex[*p & 15];
            }
        }
    }
    out[j] = '\0';
    return (int)j;
}

/* 解析字符串数组值，如 "platforms":["wy","tx"] → "wy,tx" */
static int json_str_array(const char *p, const char *key, char *out, size_t cap) {
    if (!p || !key || !out || cap == 0) return 0;
    out[0] = '\0';
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *q = strstr(p, pat);
    if (!q) return 0;
    const char *c = skip_ws(q + strlen(pat));
    if (*c != ':') return 0;
    c = skip_ws(c + 1);
    if (*c != '[') return 0;
    c++;
    size_t used = 0;
    while (*c && *c != ']') {
        c = skip_ws(c);
        if (*c == '"') {
            c++;
            const char *e = strchr(c, '"');
            if (!e) break;
            size_t len = (size_t)(e - c);
            if (len > 0 && len < 12 && used + len + 2 < cap) {
                if (used) { out[used++] = ','; }
                memcpy(out + used, c, len);
                used += len;
                out[used] = '\0';
            }
            c = e + 1;
        } else if (!*c) {
            break;
        } else {
            c++;
        }
    }
    return (int)used;
}

/* 从 items 数组解析歌曲列表 */
static int parse_items(const char *json, HubItem *out, int cap) {
    if (!json || !out || cap <= 0) return -1;
    int n = 0;
    const char *p = json;
    while (n < cap) {
        char title[96] = "", artist[64] = "", source[8] = "", key[64] = "";
        const char *hit = json_str_field(p, "title", title, sizeof(title));
        if (!hit) break;
        json_str_field(hit, "artist", artist, sizeof(artist));
        json_str_field(hit, "source", source, sizeof(source));
        json_str_field(hit, "key", key, sizeof(key));
        if (title[0] && key[0]) {
            snprintf(out[n].title, sizeof(out[n].title), "%s", title);
            snprintf(out[n].artist, sizeof(out[n].artist), "%s", artist);
            snprintf(out[n].source, sizeof(out[n].source), "%s", source[0] ? source : "wy");
            snprintf(out[n].key, sizeof(out[n].key), "%s", key);
            n++;
        }
        /* 跳到本项结束位置之后，避免重复匹配同一项 */
        p = hit + 8;
        const char *close = strchr(hit, '}');
        if (close) p = close + 1;
    }
    return n;
}

static int fetch_json(const char *url, char **json_out) {
    char *buf = buf_alloc();
    if (!buf) return -1;
    buf[0] = '\0';
    int code = http_get(url, buf, 96 * 1024);
    if (code != 200 || !buf[0]) { free(buf); return -1; }
    *json_out = buf;
    return 0;
}

int hub_board(const char *board, HubItem *out, int cap) {
    if (!board) board = "hot";
    char url[320];
    char cache_path[128];
    snprintf(url, sizeof(url), "%s/api/list?board=%s", g_hs.hub, board);
    snprintf(cache_path, sizeof(cache_path), "/mnt/udisk/board_%s.json", board);

    char *json = NULL;
    if (g_hs.hub[0] && fetch_json(url, &json) == 0) {
        g_hs.online = 1;
        int n = parse_items(json, out, cap);
        if (n > 0) {
            FILE *f = fopen(cache_path, "w");
            if (f) { fwrite(json, 1, strlen(json), f); fclose(f); }
            free(json);
            return n;
        }
        free(json);
    } else {
        g_hs.online = 0;
    }

    /* 桥不可用时读本地缓存 */
    FILE *f = fopen(cache_path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 96 * 1024) { fclose(f); return -1; }
    char *cbuf = (char *)malloc((size_t)sz + 1);
    if (!cbuf) { fclose(f); return -1; }
    size_t rd = fread(cbuf, 1, (size_t)sz, f);
    cbuf[rd] = '\0';
    fclose(f);
    int n = parse_items(cbuf, out, cap);
    free(cbuf);
    return n;
}

int hub_search(const char *q, HubItem *out, int cap) {
    if (!q || !q[0] || !g_hs.hub[0]) return -1;
    char enc[256];
    url_encode(q, enc, sizeof(enc));
    char url[420];
    snprintf(url, sizeof(url), "%s/api/search?q=%s", g_hs.hub, enc);
    char *json = NULL;
    if (fetch_json(url, &json) != 0) { g_hs.online = 0; return -1; }
    g_hs.online = 1;
    int n = parse_items(json, out, cap);
    free(json);
    return n;
}

int hub_stream_url(const HubItem *it, char *out, size_t cap) {
    if (!it || !out || cap == 0 || !g_hs.hub[0]) return -1;
    snprintf(out, cap, "%s/api/stream?source=%s&key=%s", g_hs.hub,
             it->source[0] ? it->source : "wy", it->key);
    return 0;
}

static void parse_source_status(const char *json) {
    char ok[16] = "", url[256] = "", err[96] = "";
    json_str_field(json, "ok", ok, sizeof(ok));
    json_str_field(json, "url", url, sizeof(url));
    json_str_field(json, "error", err, sizeof(err));
    g_hs.loaded = (strcmp(ok, "1") == 0 || strcmp(ok, "true") == 0);
    if (url[0]) snprintf(g_hs.src, sizeof(g_hs.src), "%s", url);
    char plat[64] = "";
    if (json_str_array(json, "platforms", plat, sizeof(plat)) > 0) {
        snprintf(g_hs.platforms, sizeof(g_hs.platforms), "%s", plat);
    }
    snprintf(g_hs.err, sizeof(g_hs.err), "%s", err);
}

int hub_refresh(void) {
    g_hs.online = 0;
    if (!g_hs.hub[0]) return -1;
    char url[200];
    snprintf(url, sizeof(url), "%s/api/source", g_hs.hub);
    char *json = NULL;
    if (fetch_json(url, &json) != 0) return -1;
    g_hs.online = 1;
    parse_source_status(json);
    free(json);
    return 0;
}

int hub_configure(const char *hub_url, const char *src_url) {
    if (hub_url && hub_url[0]) {
        snprintf(g_hs.hub, sizeof(g_hs.hub), "%s", hub_url);
        size_t n = strlen(g_hs.hub);
        while (n > 0 && g_hs.hub[n - 1] == '/') g_hs.hub[--n] = '\0';
    }
    if (src_url && src_url[0]) snprintf(g_hs.src, sizeof(g_hs.src), "%s", src_url);

    int rc = -1;
    if (g_hs.hub[0] && g_hs.src[0]) {
        char url[240];
        snprintf(url, sizeof(url), "%s/api/source", g_hs.hub);
        char body[1024];
        snprintf(body, sizeof(body), "{\"url\":\"%s\"}", g_hs.src);
        char *resp = buf_alloc();
        if (resp) {
            resp[0] = '\0';
            int code = http_post(url, NULL, body, resp, 96 * 1024);
            if (code == 200 && resp[0]) {
                g_hs.online = 1;
                parse_source_status(resp);
                rc = 0;
            } else {
                snprintf(g_hs.err, sizeof(g_hs.err), "桥返回 %d", code);
            }
            free(resp);
        }
    }
    if (g_hs.name[0] == 0 || strcmp(g_hs.name, "未配置音乐源") == 0) {
        if (g_hs.src[0]) {
            const char *slash = strrchr(g_hs.src, '/');
            snprintf(g_hs.name, sizeof(g_hs.name), "%s", slash ? slash + 1 : g_hs.src);
        }
    }
    conf_write();
    return rc;
}
