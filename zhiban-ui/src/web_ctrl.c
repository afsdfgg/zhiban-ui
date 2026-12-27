#include "apps.h"
#include "music_hub.h"
#include "net_http.h"
#include "voice_hud.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define WEB_CTRL_PORT   9002
#define MAX_CONF_BYTES  (512 * 1024)
#define MAX_UPLOAD_SIZE (12 * 1024 * 1024)

static int g_srv_fd = -1;

static void send_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        p += n;
        len -= (size_t)n;
    }
}

static void send_resp(int fd, int status, const char *ctype, const void *body, size_t len) {
    const char *msg = (status == 200) ? "OK" : (status == 204 ? "No Content" :
                      (status == 400 ? "Bad Request" : (status == 404 ? "Not Found" : "Error")));
    char hdr[512];
    int n = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET,POST,PUT,DELETE,OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Cache-Control: no-cache\r\n"
        "Connection: close\r\n\r\n",
        status, msg, ctype, len);
    send_all(fd, hdr, (size_t)n);
    if (body && len > 0) send_all(fd, body, len);
}

static void send_json(int fd, int status, const char *json) {
    send_resp(fd, status, "application/json; charset=utf-8", json, strlen(json));
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            int a = hex_val(src[i + 1]), b = hex_val(src[i + 2]);
            if (a >= 0 && b >= 0) {
                dst[j++] = (char)((a << 4) | b);
                i += 2;
                continue;
            }
        }
        dst[j++] = (src[i] == '+') ? ' ' : src[i];
    }
    dst[j] = '\0';
}
static int query_param(const char *qs, const char *key, char *out, size_t cap) {
    if (!qs || !key || !out || cap == 0) return 0;
    out[0] = '\0';
    size_t klen = strlen(key);
    const char *p = qs;
    while (*p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            const char *amp = strchr(v, '&');
            size_t len = amp ? (size_t)(amp - v) : strlen(v);
            char enc[1024];
            if (len >= sizeof(enc)) len = sizeof(enc) - 1;
            memcpy(enc, v, len);
            enc[len] = '\0';
            url_decode(enc, out, cap);
            return 1;
        }
        const char *amp = strchr(p, '&');
        if (!amp) break;
        p = amp + 1;
    }
    return 0;
}

static int json_get_str(const char *src, const char *key, char *out, size_t cap) {
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(src, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return 0;
    p++;
    size_t j = 0;
    while (*p && *p != '"' && j + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[j++] = '\n';
            else if (*p == 'r') out[j++] = '\r';
            else if (*p == 't') out[j++] = '\t';
            else out[j++] = *p;
            p++;
        } else {
            out[j++] = *p++;
        }
    }
    out[j] = '\0';
    return 1;
}

static int json_get_int(const char *src, const char *key, int *out) {
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(src, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == 't' || *p == 'T') { *out = 1; return 1; }
    if (*p == 'f' || *p == 'F') { *out = 0; return 1; }
    if (*p == '-' || (*p >= '0' && *p <= '9')) {
        *out = atoi(p);
        return 1;
    }
    return 0;
}

static void json_escape(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 2 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') { dst[j++] = '\\'; dst[j++] = (char)c; }
        else if (c == '\n') { dst[j++] = '\\'; dst[j++] = 'n'; }
        else if (c == '\r') { dst[j++] = '\\'; dst[j++] = 'r'; }
        else if (c < 0x20) { dst[j++] = ' '; }
        else { dst[j++] = (char)c; }
    }
    dst[j] = '\0';
}
static const char *map_config_key(const char *key) {
    if (strcmp(key, "fm") == 0)             return "/mnt/udisk/fm_stations.txt";
    if (strcmp(key, "todos") == 0)          return "/mnt/udisk/todos.txt";
    if (strcmp(key, "alarms") == 0)         return "/mnt/udisk/alarm.conf";
    if (strcmp(key, "smarthome") == 0)      return "/mnt/udisk/smarthome.conf";
    if (strcmp(key, "fc_en") == 0)          return "/mnt/udisk/flashcards_en.txt";
    if (strcmp(key, "fc_poem") == 0)        return "/mnt/udisk/flashcards_poem.txt";
    if (strcmp(key, "k12_en") == 0)         return "/mnt/udisk/k12_english.txt";
    if (strcmp(key, "k12_cl") == 0)         return "/mnt/udisk/k12_classical_full.txt";
    if (strcmp(key, "storybooks") == 0)     return "/mnt/udisk/storybooks.txt";
    if (strcmp(key, "studio") == 0)         return "/mnt/udisk/studio.conf";
    return NULL;
}

static void reload_config_key(const char *key, AppState *st) {
    if (strcmp(key, "fm") == 0) fm_reload();
    else if (strcmp(key, "todos") == 0) todo_reload();
    else if (strcmp(key, "alarms") == 0) clock_alarm_reload();
    else if (strcmp(key, "smarthome") == 0) smarthome_reload();
    else if (strcmp(key, "fc_en") == 0 || strcmp(key, "fc_poem") == 0) flashcard_reload();
    else if (strcmp(key, "k12_en") == 0) english_study_reload();
    else if (strcmp(key, "k12_cl") == 0) classical_study_reload();
    else if (strcmp(key, "storybooks") == 0) storybook_reload();
    if (st) st->need_redraw = 1;
}

static int ensure_tf_mounted(void) {
#ifndef ZB_PREVIEW
    FILE *mf = fopen("/proc/mounts", "r");
    int mounted = 0;
    if (mf) {
        char line[256];
        while (fgets(line, sizeof(line), mf)) {
            if (strstr(line, " /mnt/card ")) { mounted = 1; break; }
        }
        fclose(mf);
    }
    if (!mounted && (access("/dev/mmcblk0p1", F_OK) == 0 || access("/dev/mmcblk0", F_OK) == 0 || access("/dev/mmcblk1p1", F_OK) == 0)) {
        system("mkdir -p /mnt/card 2>/dev/null; "
               "for dev in /dev/mmcblk0p1 /dev/mmcblk0 /dev/mmcblk1p1; do "
               "  [ -b \"$dev\" ] && (mount -t vfat -o iocharset=utf8 \"$dev\" /mnt/card 2>/dev/null || mount \"$dev\" /mnt/card 2>/dev/null) && break; "
               "done");
        mf = fopen("/proc/mounts", "r");
        if (mf) {
            char line[256];
            while (fgets(line, sizeof(line), mf)) {
                if (strstr(line, " /mnt/card ")) { mounted = 1; break; }
            }
            fclose(mf);
        }
    }
    return mounted;
#else
    return 0;
#endif
}

static void handle_status(int cfd, AppState *st) {
    char fm_name[64] = "", fm_stat[128] = "";
    char fm_name_e[128], fm_stat_e[256];
    int fm_play = 0;
    fm_get_status(fm_name, sizeof(fm_name), fm_stat, sizeof(fm_stat), &fm_play);
    json_escape(fm_name, fm_name_e, sizeof(fm_name_e));
    json_escape(fm_stat, fm_stat_e, sizeof(fm_stat_e));

    unsigned long free_mb = 0, total_mb = 0;
    struct statvfs sv;
    if (statvfs("/mnt/udisk", &sv) == 0) {
        free_mb = (unsigned long)((sv.f_bavail * (unsigned long long)sv.f_frsize) / (1024ULL * 1024ULL));
        total_mb = (unsigned long)((sv.f_blocks * (unsigned long long)sv.f_frsize) / (1024ULL * 1024ULL));
    }
    int tf_mounted = ensure_tf_mounted();
    unsigned long tf_free_mb = 0, tf_total_mb = 0;
    if (tf_mounted && statvfs("/mnt/card", &sv) == 0) {
        tf_free_mb = (unsigned long)((sv.f_bavail * (unsigned long long)sv.f_frsize) / (1024ULL * 1024ULL));
        tf_total_mb = (unsigned long)((sv.f_blocks * (unsigned long long)sv.f_frsize) / (1024ULL * 1024ULL));
    }

    int th = 0, tm = 0, tp = 0, te = 0, ah = 0, am = 0, ap = 0, ae = 0;
    study_log_get(&th, &tm, &tp, &te, &ah, &am, &ap, &ae);
    /* 跨天自动清零今日游戏局数，保证手机端显示准确 */
    {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        int today = (tmv.tm_year + 1900) * 10000 + (tmv.tm_mon + 1) * 100 + tmv.tm_mday;
        if (st->game_today_date != today) {
            st->game_today_date = today;
            st->game_today_plays = 0;
            st->game_today_reward_mask = 0;
            app_save_config(st);
        }
    }
    int g_left = (st->game_daily_limit > 0) ? (st->game_daily_limit - st->game_today_plays) : -1;
    if (st->game_daily_limit > 0 && g_left < 0) g_left = 0;

    char out[1536];
    snprintf(out, sizeof(out),
        "{\"ok\":true,\"ip\":\"%s\",\"battery_pct\":%d,\"charging\":%d,"
        "\"brightness\":%d,\"volume\":%d,\"theme\":%d,\"rot\":%d,"
        "\"kid_theme\":%d,"
        "\"game_daily_limit\":%d,\"game_today_plays\":%d,\"game_left\":%d,"
        "\"stars\":%d,"
        "\"study_today\":{\"hanzi\":%d,\"math\":%d,\"poem\":%d,\"english\":%d},"
        "\"study_total\":{\"hanzi\":%d,\"math\":%d,\"poem\":%d,\"english\":%d},"
        "\"autostart\":%d,\"sleep_min\":%d,\"is_sleeping\":%d,"
        "\"fm_playing\":%d,\"fm_name\":\"%s\",\"fm_status\":\"%s\","
        "\"unread_notifs\":%d,\"udisk_free_mb\":%lu,\"udisk_total_mb\":%lu,"
        "\"tf_mounted\":%d,\"tf_free_mb\":%lu,\"tf_total_mb\":%lu}",
        st->ip_addr, st->battery_pct, st->battery_charging,
        st->brightness, settings_get_vol(), st->wallpaper_theme, st->rot,
        st->kid_theme,
        st->game_daily_limit, st->game_today_plays, g_left,
        stars_get(),
        th, tm, tp, te, ah, am, ap, ae,
        settings_get_autostart(), st->sleep_timeout_min, st->is_sleeping,
        fm_play, fm_name_e, fm_stat_e, notify_unread_count(), free_mb, total_mb,
        tf_mounted, tf_free_mb, tf_total_mb);
    send_json(cfd, 200, out);
}

static void handle_kid_cfg(int cfd, const char *body, AppState *st) {
    int v = 0;
    if (json_get_int(body, "kid_theme", &v)) {
        st->kid_theme = v ? 1 : 0;
        ui_theme_apply_kid(st->kid_theme);
        gfx_build_wallpaper(st->wallpaper_theme);
    }
    if (json_get_int(body, "game_daily_limit", &v) && v >= 0 && v <= 99) {
        st->game_daily_limit = v;
    }
    if (json_get_int(body, "reset_plays", &v) && v) {
        st->game_today_plays = 0;
    }
    app_save_config(st);
    st->need_redraw = 1;
    send_json(cfd, 200, "{\"ok\":true}");
}

static int handle_action(int cfd, const char *body, AppState *st) {
    char act[32] = "";
    if (!json_get_str(body, "action", act, sizeof(act))) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"missing action\"}");
        return 0;
    }
    if (strcmp(act, "sleep") == 0) {
        send_json(cfd, 200, "{\"ok\":true,\"action\":\"sleep\"}");
        return 1;
    }
    if (strcmp(act, "wake") == 0) {
        app_wake_from_sleep(st);
        send_json(cfd, 200, "{\"ok\":true,\"action\":\"wake\"}");
        return 0;
    }
    send_json(cfd, 400, "{\"ok\":false,\"error\":\"unknown action\"}");
    return 0;
}

static int handle_control(int cfd, const char *body, AppState *st) {
    int v = 0, deferred = 0;
    if (json_get_int(body, "brightness", &v)) app_set_brightness(st, v);
    if (json_get_int(body, "volume", &v)) settings_set_vol(v);
    if (json_get_int(body, "theme", &v) && v >= 0 && v <= 3) {
        /* 仅更新壁纸编号，严禁调用旧 ui_theme_init() 覆盖儿童主题色板 */
        st->wallpaper_theme = v;
        gfx_build_wallpaper(v);
        app_save_config(st);
    }
    if (json_get_int(body, "rot", &v) && (v == 1 || v == 3)) {
        st->rot = v;
        fb_set_rotation(v);
        touch_set_rotation(v);
        app_save_config(st);
    }
    if (json_get_int(body, "sleep_min", &v) && v >= 0 && v <= 60) {
        st->sleep_timeout_min = v;
        app_save_config(st);
    }
    if (json_get_int(body, "autostart", &v)) settings_set_autostart(v ? 1 : 0);

    char act[32] = "";
    if (json_get_str(body, "action", act, sizeof(act))) {
        if (strcmp(act, "sleep") == 0) deferred = 1;
        else if (strcmp(act, "wake") == 0) app_wake_from_sleep(st);
        else if (strcmp(act, "reboot") == 0) deferred = 2;
        else if (strcmp(act, "shutdown") == 0) deferred = 3;
        else if (strcmp(act, "standby") == 0) deferred = 4;
        else if (strcmp(act, "wakeup") == 0) {
            app_wake_from_sleep(st);
            fm_pause_if_playing();
            zen_pause_if_playing();
            voice_hud_trigger_wakeup(st->now_ms);
        } else if (strcmp(act, "abort") == 0) {
            voice_hud_trigger_abort();
        } else if (strncmp(act, "fm_", 3) == 0) {
            fm_remote_ctl(act + 3);
        }
    }
    st->need_redraw = 1;
    send_json(cfd, 200, "{\"ok\":true}");
    return deferred;
}
static void handle_config_get(int cfd, const char *qs) {
    char key[32] = "";
    query_param(qs, "key", key, sizeof(key));
    const char *path = map_config_key(key);
    if (!path) { send_json(cfd, 400, "{\"ok\":false,\"error\":\"invalid key\"}"); return; }

    FILE *f = fopen(path, "rb");
    if (!f) { send_resp(cfd, 200, "text/plain; charset=utf-8", "", 0); return; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0) sz = 0;
    if (sz > MAX_CONF_BYTES) sz = MAX_CONF_BYTES;
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); send_json(cfd, 500, "{\"ok\":false}"); return; }
    size_t n = (sz > 0) ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    send_resp(cfd, 200, "text/plain; charset=utf-8", buf, n);
    free(buf);
}

static void handle_config_post(int cfd, const char *qs, const char *body, size_t blen, AppState *st) {
    char key[32] = "";
    query_param(qs, "key", key, sizeof(key));
    const char *path = map_config_key(key);
    if (!path) { send_json(cfd, 400, "{\"ok\":false,\"error\":\"invalid key\"}"); return; }
    if (blen > MAX_CONF_BYTES) { send_json(cfd, 400, "{\"ok\":false,\"error\":\"too large\"}"); return; }

    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { send_json(cfd, 500, "{\"ok\":false,\"error\":\"write failed\"}"); return; }
    if (blen > 0) fwrite(body, 1, blen, f);
    fclose(f);
    rename(tmp, path);
    sync();
    reload_config_key(key, st);
    send_json(cfd, 200, "{\"ok\":true}");
}

static int path_is_safe_user_dir(const char *p) {
    if (!p || strstr(p, "..")) return 0;
    return (strncmp(p, "/mnt/udisk", 10) == 0 || strncmp(p, "/mnt/card", 9) == 0);
}

static void handle_files_list(int cfd, const char *qs) {
    char dir[192] = "/mnt/udisk";
    if (!query_param(qs, "dir", dir, sizeof(dir)) || !dir[0]) snprintf(dir, sizeof(dir), "/mnt/udisk");
    if (!path_is_safe_user_dir(dir)) { send_json(cfd, 400, "{\"ok\":false,\"error\":\"forbidden\"}"); return; }
    if (strncmp(dir, "/mnt/card", 9) == 0) {
        ensure_tf_mounted();
    }

    DIR *d = opendir(dir);
    if (!d) { send_json(cfd, 200, "{\"ok\":true,\"items\":[]}"); return; }

    size_t cap = 65536, used = 0;
    char *out = (char *)malloc(cap);
    if (!out) { closedir(d); send_json(cfd, 500, "{\"ok\":false}"); return; }
    char dir_e[256];
    json_escape(dir, dir_e, sizeof(dir_e));
    int hn = snprintf(out, cap, "{\"ok\":true,\"dir\":\"%s\",\"items\":[", dir_e);
    if (hn < 0 || (size_t)hn >= cap - 16) {
        closedir(d); free(out); send_json(cfd, 500, "{\"ok\":false}"); return;
    }
    used = (size_t)hn;

    int first = 1;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char full[384];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        char ne[384], pe[512];
        json_escape(ent->d_name, ne, sizeof(ne));
        json_escape(full, pe, sizeof(pe));
        size_t avail = (used < cap) ? (cap - used) : 0;
        if (avail < 32) break;
        int n = snprintf(out + used, avail,
            "%s{\"name\":\"%s\",\"path\":\"%s\",\"is_dir\":%d,\"size\":%llu}",
            first ? "" : ",", ne, pe, S_ISDIR(st.st_mode) ? 1 : 0, (unsigned long long)st.st_size);
        if (n < 0 || (size_t)n >= avail - 4) {
            out[used] = '\0';
            break;
        }
        used += (size_t)n;
        first = 0;
    }
    closedir(d);
    if (used + 3 <= cap) {
        out[used++] = ']';
        out[used++] = '}';
        out[used] = '\0';
    }
    send_resp(cfd, 200, "application/json; charset=utf-8", out, used);
    free(out);
}
static void handle_file_delete(int cfd, const char *body, AppState *st) {
    char path[256] = "";
    if (!json_get_str(body, "path", path, sizeof(path)) || !path_is_safe_user_dir(path)) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"invalid path\"}");
        return;
    }
    if (unlink(path) != 0) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"delete failed\"}");
        return;
    }
    sync();
    ebook_reload(); photos_reload(); zen_reload(); video_reload(); storybook_reload();
    if (st) st->need_redraw = 1;
    send_json(cfd, 200, "{\"ok\":true}");
}

static void sanitize_fname(const char *in, char *out, size_t cap) {
    const char *base = strrchr(in, '/');
    if (base) in = base + 1;
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < cap; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x20 || strchr("\\/:*?\"<>|", c)) continue;
        out[j++] = (char)c;
    }
    out[j] = '\0';
    if (j == 0) snprintf(out, cap, "upload.bin");
}

static void handle_upload(int cfd, const char *qs, const char *initial, size_t init_len,
                          size_t content_len, AppState *st) {
    char kind[24] = "ebook", raw_name[256] = "upload.bin", fname[256] = "", target[16] = "udisk";
    query_param(qs, "kind", kind, sizeof(kind));
    query_param(qs, "name", raw_name, sizeof(raw_name));
    query_param(qs, "target", target, sizeof(target));
    sanitize_fname(raw_name, fname, sizeof(fname));

    int use_tf = (strcmp(target, "tf") == 0);
    if (use_tf && !ensure_tf_mounted()) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"TF卡未挂载，请先插入TF卡\"}");
        return;
    }

    if (content_len == 0 || content_len > MAX_UPLOAD_SIZE) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"invalid size\"}");
        return;
    }

    const char *fs_root = use_tf ? "/mnt/card" : "/mnt/udisk";
    struct statvfs sv;
    if (statvfs(fs_root, &sv) == 0) {
        unsigned long long free_bytes = (unsigned long long)sv.f_bavail * (unsigned long long)sv.f_frsize;
        if (free_bytes < (unsigned long long)content_len + 262144ULL) {
            send_json(cfd, 400, "{\"ok\":false,\"error\":\"存储空间不足，请切换TF卡或删除旧儿歌\"}");
            return;
        }
    }

    const char *dir = use_tf ? "/mnt/card/Books" : "/mnt/udisk/books";
    if (strcmp(kind, "photo") == 0) dir = use_tf ? "/mnt/card/Photos" : "/mnt/udisk/photos";
    else if (strcmp(kind, "music") == 0) dir = use_tf ? "/mnt/card/Music" : "/mnt/udisk/music";
    else if (strcmp(kind, "video") == 0) dir = use_tf ? "/mnt/card/Videos" : "/mnt/udisk/videos";
    else if (strcmp(kind, "storyimg") == 0) { mkdir("/mnt/udisk/storybooks", 0755); dir = "/mnt/udisk/storybooks/img"; }

    mkdir(dir, 0755);
    char dst[512], tmp[544];
    snprintf(dst, sizeof(dst), "%s/%s", dir, fname);
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    FILE *f = fopen(tmp, "wb");
    if (!f) { send_json(cfd, 500, "{\"ok\":false,\"error\":\"open failed\"}"); return; }

    size_t written = 0;
    int write_err = 0;
    if (init_len > 0) {
        size_t w = (init_len > content_len) ? content_len : init_len;
        if (fwrite(initial, 1, w, f) != w) {
            write_err = 1;
        } else {
            written += w;
        }
    }
    struct timeval tv = {12, 0};
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    uint8_t buf[8192];
    while (!write_err && written < content_len) {
        size_t want = content_len - written;
        if (want > sizeof(buf)) want = sizeof(buf);
        ssize_t n = recv(cfd, buf, want, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) {
            write_err = 1;
            break;
        }
        written += (size_t)n;
    }
    if (!write_err && fflush(f) != 0) write_err = 1;
    if (fclose(f) != 0) write_err = 1;

    if (write_err) {
        unlink(tmp);
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"存储空间不足，请切换TF卡或删除旧儿歌\"}");
        return;
    }
    if (written < content_len) {
        unlink(tmp);
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"incomplete upload\"}");
        return;
    }
    if (rename(tmp, dst) != 0) {
        unlink(tmp);
        send_json(cfd, 500, "{\"ok\":false,\"error\":\"save failed\"}");
        return;
    }
    sync();
    if (strcmp(kind, "photo") == 0) photos_reload();
    else if (strcmp(kind, "music") == 0) zen_reload();
    else if (strcmp(kind, "video") == 0) video_reload();
    else if (strcmp(kind, "storyimg") == 0) storybook_reload();
    else ebook_reload();
    if (st) st->need_redraw = 1;

    char de[640], resp[768];
    json_escape(dst, de, sizeof(de));
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"path\":\"%s\",\"size\":%zu}", de, written);
    send_json(cfd, 200, resp);
}
/* ================== 影音 · 音乐源（热门/发现/推荐） ================== */
static void handle_music_source(int cfd) {
    const HubStatus *hs = hub_status();
    char name[320], src[640], hub[320], plat[320], err[320];
    json_escape(hs->name, name, sizeof(name));
    json_escape(hs->src, src, sizeof(src));
    json_escape(hs->hub, hub, sizeof(hub));
    json_escape(hs->platforms, plat, sizeof(plat));
    json_escape(hs->err, err, sizeof(err));
    char resp[2048];
    snprintf(resp, sizeof(resp),
             "{\"ok\":true,\"hub\":\"%s\",\"src\":\"%s\",\"name\":\"%s\",\"platforms\":\"%s\","
             "\"online\":%d,\"loaded\":%d,\"error\":\"%s\"}",
             hub, src, name, plat, hs->online ? 1 : 0, hs->loaded ? 1 : 0, err);
    send_json(cfd, 200, resp);
}

static void handle_music_source_set(int cfd, const char *body, AppState *st) {
    char hub[160] = "", src[256] = "";
    json_get_str(body, "hub", hub, sizeof(hub));
    json_get_str(body, "src", src, sizeof(src));
    if (!hub[0] && !src[0]) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"至少填桥地址或音源链接\"}");
        return;
    }
    if (hub[0] && strncmp(hub, "http://", 7) != 0) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"桥地址需以 http:// 开头\"}");
        return;
    }
    int rc = hub_configure(hub, src);
    if (st) st->need_redraw = 1;
    const HubStatus *hs = hub_status();
    char err[320];
    json_escape(hs->err, err, sizeof(err));
    char resp[768];
    snprintf(resp, sizeof(resp),
             "{\"ok\":%s,\"online\":%d,\"loaded\":%d,\"platforms\":\"%s\",\"error\":\"%s\"}",
             rc == 0 ? "true" : "false", hs->online ? 1 : 0, hs->loaded ? 1 : 0,
             hs->platforms, err);
    send_json(cfd, rc == 0 ? 200 : 400, resp);
}

static void handle_music_board(int cfd, const char *query) {
    char board[16] = "hot";
    const char *bq = strstr(query ? query : "", "board=");
    if (bq) {
        bq += 6;
        size_t i = 0;
        while (bq[i] && bq[i] != '&' && i + 1 < sizeof(board)) { board[i] = bq[i]; i++; }
        board[i] = '\0';
    }
    HubItem items[HUB_MAX_ITEMS];
    int n = hub_board(board, items, HUB_MAX_ITEMS);
    size_t cap = 2048 + (size_t)(n > 0 ? n : 0) * 900;
    char *buf = (char *)malloc(cap);
    if (!buf) { send_json(cfd, 500, "{\"ok\":false}"); return; }
    size_t used = 0;
    used += (size_t)snprintf(buf + used, cap - used, "{\"ok\":%s,\"board\":\"%s\",\"count\":%d,\"items\":[",
                             n >= 0 ? "true" : "false", board, n > 0 ? n : 0);
    for (int i = 0; i < n; i++) {
        char t[640], a[320];
        json_escape(items[i].title, t, sizeof(t));
        json_escape(items[i].artist, a, sizeof(a));
        used += (size_t)snprintf(buf + used, cap - used,
                                 "%s{\"i\":%d,\"title\":\"%s\",\"artist\":\"%s\",\"key\":\"%s\"}",
                                 i ? "," : "", i, t, a, items[i].key);
    }
    snprintf(buf + used, cap - used, "]}");
    send_json(cfd, 200, buf);
    free(buf);
}

static void handle_music_playboard(int cfd, const char *body, AppState *st) {
    char board[16] = "hot";
    int idx = -1;
    json_get_str(body, "board", board, sizeof(board));
    json_get_int(body, "idx", &idx);
    int tab = (strcmp(board, "recommend") == 0) ? 2 : 0;
    int ok = zen_play_board_item(tab, idx);
    if (ok && st) {
        st->back_screen = SCREEN_AV;
        st->screen = SCREEN_AUDIO_ZEN;
        st->need_redraw = 1;
    }
    send_json(cfd, ok ? 200 : 400, ok ? "{\"ok\":true,\"msg\":\"缓冲并播放中\"}"
                                      : "{\"ok\":false,\"error\":\"索引无效或正在缓冲\"}");
}

/* 搜索要访问桥（网络请求），放到后台线程，避免卡住 UI —— web 请求是在主循环里同步处理的。
   协议：第一次请求立即回 {"pending":1} 并开始搜；客户端稍后再请求同一个 q 就能拿到结果。 */
static pthread_mutex_t g_srch_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_srch_q[160] = "";
static HubItem g_srch_items[HUB_MAX_ITEMS];
static int g_srch_count = -1;   /* -1=还没结果 0=完成但为空 >0=条数 */
static int g_srch_busy = 0;

static void *srch_thread(void *arg) {
    (void)arg;
    char q[160];
    pthread_mutex_lock(&g_srch_lock);
    snprintf(q, sizeof(q), "%s", g_srch_q);
    pthread_mutex_unlock(&g_srch_lock);

    HubItem tmp[HUB_MAX_ITEMS];
    int n = hub_search(q, tmp, HUB_MAX_ITEMS);

    pthread_mutex_lock(&g_srch_lock);
    if (n > 0) memcpy(g_srch_items, tmp, sizeof(HubItem) * (size_t)n);
    g_srch_count = (n > 0) ? n : 0;
    g_srch_busy = 0;
    pthread_mutex_unlock(&g_srch_lock);
    return NULL;
}

static void send_search_result(int cfd, const char *q, int pending) {
    size_t cap = 2048 + (size_t)HUB_MAX_ITEMS * 900;
    char *buf = (char *)malloc(cap);
    if (!buf) { send_json(cfd, 500, "{\"ok\":false}"); return; }
    char qe[480];
    json_escape(q, qe, sizeof(qe));

    pthread_mutex_lock(&g_srch_lock);
    int n = g_srch_count;
    size_t used = 0;
    if (pending) {
        used += (size_t)snprintf(buf, cap, "{\"ok\":true,\"pending\":1,\"q\":\"%s\",\"count\":0,\"items\":[", qe);
        snprintf(buf + used, cap - used, "]}");
    } else {
        used += (size_t)snprintf(buf + used, cap - used,
                                 "{\"ok\":true,\"pending\":0,\"q\":\"%s\",\"count\":%d,\"items\":[",
                                 qe, n > 0 ? n : 0);
        for (int i = 0; i < n; i++) {
            char t[640], a[320];
            json_escape(g_srch_items[i].title, t, sizeof(t));
            json_escape(g_srch_items[i].artist, a, sizeof(a));
            used += (size_t)snprintf(buf + used, cap - used,
                                     "%s{\"i\":%d,\"title\":\"%s\",\"artist\":\"%s\",\"source\":\"%s\",\"key\":\"%s\"}",
                                     i ? "," : "", i, t, a, g_srch_items[i].source, g_srch_items[i].key);
        }
        snprintf(buf + used, cap - used, "]}");
    }
    pthread_mutex_unlock(&g_srch_lock);

    send_json(cfd, 200, buf);
    free(buf);
}

/* 搜索音乐源（小智 / 手机页共用；设备把请求转发给桥，桥再问音源/网易） */
static void handle_music_search(int cfd, const char *query) {
    char q[160] = "", enc[320] = "";
    const char *qq = strstr(query ? query : "", "q=");
    if (qq) {
        qq += 2;
        size_t i = 0;
        while (qq[i] && qq[i] != '&' && i + 1 < sizeof(enc)) { enc[i] = qq[i]; i++; }
        enc[i] = '\0';
        url_decode(enc, q, sizeof(q));
    }
    if (!q[0]) { send_json(cfd, 400, "{\"ok\":false,\"error\":\"缺少 q\"}"); return; }

    int start = 0, same = 0;
    pthread_mutex_lock(&g_srch_lock);
    same = (strcmp(g_srch_q, q) == 0);
    int busy = g_srch_busy;
    int done = same && !busy && g_srch_count >= 0;
    if (!same || (!busy && g_srch_count < 0)) {
        snprintf(g_srch_q, sizeof(g_srch_q), "%s", q);
        g_srch_count = -1;
        g_srch_busy = 1;
        start = 1;
    }
    pthread_mutex_unlock(&g_srch_lock);

    if (start) {
        pthread_t th;
        if (pthread_create(&th, NULL, srch_thread, NULL) == 0) pthread_detach(th);
        else {
            pthread_mutex_lock(&g_srch_lock);
            g_srch_busy = 0;
            g_srch_count = 0;
            pthread_mutex_unlock(&g_srch_lock);
        }
        send_search_result(cfd, q, 1);
        return;
    }
    if (done) { send_search_result(cfd, q, 0); return; }
    send_search_result(cfd, q, 1);
}

/* 按 平台+key 直接点播（小智/手机页搜索出结果后播放，不必先落到榜单列表） */
static void handle_music_playkey(int cfd, const char *body, AppState *st) {
    char src[16] = "wy", key[64] = "", title[96] = "", artist[64] = "";
    json_get_str(body, "source", src, sizeof(src));
    if (!json_get_str(body, "key", key, sizeof(key)) || !key[0]) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"缺少 key\"}");
        return;
    }
    json_get_str(body, "title", title, sizeof(title));
    json_get_str(body, "artist", artist, sizeof(artist));
    int ok = zen_play_hub_key(src, key, title, artist);
    if (ok && st) {
        st->back_screen = SCREEN_AV;
        st->screen = SCREEN_AUDIO_ZEN;
        st->need_redraw = 1;
    }
    char t[320], a[320], resp[768];
    json_escape(title, t, sizeof(t));
    json_escape(artist, a, sizeof(a));
    snprintf(resp, sizeof(resp),
             "{\"ok\":%s,\"title\":\"%s\",\"artist\":\"%s\",\"msg\":\"%s\"}",
             ok ? "true" : "false", t, a,
             ok ? "缓冲并播放中" : "点播失败：先配置音乐源桥，或桥正在缓冲");
    send_json(cfd, ok ? 200 : 400, resp);
}

static void music_target_dir(char *out, size_t cap) {
    mkdir("/mnt/udisk/music", 0755);
    if (access("/mnt/udisk/music", W_OK) == 0) {
        snprintf(out, cap, "/mnt/udisk/music");
        return;
    }
    ensure_tf_mounted();
    mkdir("/mnt/card/Music", 0755);
    snprintf(out, cap, "/mnt/card/Music");
}

static void handle_music_status(int cfd, AppState *st) {
    (void)st;
    char title[96] = "", te[320], resp[512];
    zen_now_title(title, sizeof(title));
    json_escape(title, te, sizeof(te));
    snprintf(resp, sizeof(resp),
             "{\"ok\":true,\"playing\":%d,\"count\":%d,\"title\":\"%s\"}",
             zen_is_playing() ? 1 : 0, zen_song_count(), te);
    send_json(cfd, 200, resp);
}

static void handle_music_list(int cfd, AppState *st) {
    (void)st;
    int n = zen_song_count();
    int cap_n = n > 300 ? 300 : n;
    size_t cap = 4096 + (size_t)cap_n * 960;
    char *buf = (char *)malloc(cap);
    if (!buf) { send_json(cfd, 500, "{\"ok\":false}"); return; }
    size_t used = 0;
    used += (size_t)snprintf(buf + used, cap - used, "{\"ok\":true,\"count\":%d,\"items\":[", n);
    int listed = 0;
    for (int i = 0; i < n && listed < cap_n && used + 960 < cap; i++) {
        char title[96];
        if (!zen_song_at(i, title, sizeof(title), NULL, 0)) continue;
        char te[640];
        json_escape(title, te, sizeof(te));
        used += (size_t)snprintf(buf + used, cap - used,
                                "%s{\"i\":%d,\"title\":\"%s\"}", listed ? "," : "", i, te);
        listed++;
    }
    snprintf(buf + used, cap - used, "]}");
    send_json(cfd, 200, buf);
    free(buf);
}

static void handle_music_play(int cfd, const char *body, AppState *st) {
    char q[128] = "";
    int idx = -1;
    json_get_str(body, "q", q, sizeof(q));
    json_get_int(body, "idx", &idx);

    char title[96] = "";
    char path[320] = "";
    int ok = 0;
    if (idx >= 0) {
        if (zen_song_at(idx, title, sizeof(title), path, sizeof(path))) {
            zen_play_file(path);
            ok = 1;
        }
    } else if (q[0]) {
        ok = (zen_play_query(q, title, sizeof(title)) == 1);
    }

    if (ok && st) {
        st->back_screen = SCREEN_AV;
        st->screen = SCREEN_AUDIO_ZEN;
        st->need_redraw = 1;
    }
    char te[640], resp[768];
    json_escape(title, te, sizeof(te));
    snprintf(resp, sizeof(resp), "{\"ok\":%s,\"title\":\"%s\"}", ok ? "true" : "false", te);
    send_json(cfd, ok ? 200 : 404, resp);
}

static void handle_music_control(int cfd, const char *body, AppState *st) {
    char action[16] = "";
    json_get_str(body, "action", action, sizeof(action));
    int ok = zen_control(action);
    if (ok && st) st->need_redraw = 1;
    if (ok) send_json(cfd, 200, "{\"ok\":true}");
    else send_json(cfd, 400, "{\"ok\":false,\"error\":\"unknown action\"}");
}

static void handle_music_push(int cfd, const char *body, AppState *st) {
    char url[512] = "";
    if (!json_get_str(body, "url", url, sizeof(url)) || !url[0]) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"缺少 url\"}");
        return;
    }
    if (strncmp(url, "http://", 7) != 0) {
        send_json(cfd, 400,
                  "{\"ok\":false,\"error\":\"仅支持可匿名访问的 http:// 直链，https 或网盘链接请先下载再上传\"}");
        return;
    }

    char dir[64];
    music_target_dir(dir, sizeof(dir));

    const char *base = strrchr(url, '/');
    base = base ? base + 1 : url;
    char raw[256];
    snprintf(raw, sizeof(raw), "%s", base);
    char *cut = strpbrk(raw, "?#");
    if (cut) *cut = '\0';
    if (!raw[0]) snprintf(raw, sizeof(raw), "push_%lu.mp3", (unsigned long)time(NULL));

    size_t rl = strlen(raw);
    if (rl < 4 || strcasecmp(raw + rl - 4, ".mp3") != 0) {
        char fixed[256];
        snprintf(fixed, sizeof(fixed), "%s.mp3", raw);
        snprintf(raw, sizeof(raw), "%s", fixed);
    }
    char fname[256];
    sanitize_fname(raw, fname, sizeof(fname));

    char dst[512], tmp[544];
    snprintf(dst, sizeof(dst), "%s/%s", dir, fname);
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);

    int rc = http_download_file(url, tmp, 32u * 1024u * 1024u);
    if (rc != 0) {
        unlink(tmp);
        char msg[224];
        snprintf(msg, sizeof(msg),
                 "{\"ok\":false,\"error\":\"下载失败(%d)：直链需可匿名访问的 http:// mp3\"}", rc);
        send_json(cfd, 400, msg);
        return;
    }
    if (rename(tmp, dst) != 0) {
        unlink(tmp);
        send_json(cfd, 500, "{\"ok\":false,\"error\":\"save failed\"}");
        return;
    }
    sync();
    zen_reload();
    if (st) st->need_redraw = 1;

    char de[640], resp[768];
    json_escape(dst, de, sizeof(de));
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"path\":\"%s\"}", de);
    send_json(cfd, 200, resp);
}

static void handle_music_page(int cfd) {
    static const char *page =
        "<!doctype html><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
        "<title>影音 · 音乐源</title>"
        "<style>body{font-family:-apple-system,sans-serif;margin:0;padding:14px;background:#f4f8fc;color:#17324d}"
        "h2{margin:4px 0 14px;font-size:20px}.card{background:#fff;border-radius:14px;padding:14px;margin-bottom:12px;"
        "box-shadow:0 2px 8px rgba(0,0,0,.06)}b{font-size:15px}"
        "input[type=text]{width:100%;box-sizing:border-box;padding:10px;border:1px solid #d7e2ee;border-radius:10px;"
        "font-size:14px;margin:8px 0}button{border:0;border-radius:10px;padding:10px 14px;margin:6px 6px 0 0;"
        "background:#2f6fed;color:#fff;font-size:14px}button.gray{background:#e3ebf6;color:#17324d}"
        ".row{display:flex;align-items:center;justify-content:space-between;padding:8px 2px;"
        "border-bottom:1px solid #f0f4f9;font-size:14px}.row:last-child{border:0}"
        ".tip{color:#7b8ea3;font-size:12px;line-height:1.6;margin-top:6px}#st{font-size:14px;color:#2f6fed}"
        ".tabs button{padding:8px 12px}.on{background:#2f6fed;color:#fff}</style>"
        "<h2>影音 · 音乐源</h2>"
        "<div class=card><b>① 桥地址（电脑/NAS 上跑 music_hub.mjs）</b>"
        "<input id=hub type=text placeholder=\"http://192.168.1.5:8766\">"
        "<b>② 音乐源脚本链接（LX 音源）</b>"
        "<input id=src type=text placeholder=\"https://lx-ms.pages.dev/src/allinone/latest.js\">"
        "<button onclick=\"save()\">保存并加载</button>"
        "<div class=tip id=st>读取中…</div></div>"
        "<div class=card><b>③ 搜索音乐源（小智语音点歌走的也是这条路）</b>"
        "<input id=q type=text placeholder=\"歌名或歌手，例如 起风了\">"
        "<button onclick=\"srch(0)\">搜索</button><button class=gray onclick=\"srch(1)\">搜第一首直接播</button>"
        "<div id=slist class=tip></div></div>"
        "<div class=card><b>④ 榜单预览（设备「热门 / 推荐」用的就是这里）</b>"
        "<div class=tabs><button class=\"gray on\" id=t_hot onclick=\"tab('hot')\">热门</button>"
        "<button class=gray id=t_discover onclick=\"tab('discover')\">发现</button>"
        "<button class=gray id=t_recommend onclick=\"tab('recommend')\">推荐</button></div>"
        "<div id=list class=tip>加载中…</div></div>"
        "<div class=card><b>⑤ 播放控制</b><br>"
        "<button onclick=\"ctl('toggle')\">播放/暂停</button>"
        "<button class=gray onclick=\"ctl('prev')\">上一首</button>"
        "<button class=gray onclick=\"ctl('next')\">下一首</button>"
        "<div class=tip>点歌后设备会缓冲下载再播放；小智也能语音点歌。</div></div>"
        "<div class=card><b>⑥ 上传本地 MP3（没有音乐源时的兜底）</b><br>"
        "<input id=f type=file accept=\"audio/*\" style=\"margin-top:10px\"><br>"
        "<button class=gray onclick=\"up()\">上传到设备</button></div>"
        "<script>"
        "var cur='hot';var listEl=document.getElementById('list');"
        "async function st(){try{var d=await (await fetch('/api/music/source')).json();"
        "document.getElementById('hub').value=d.hub||'';"
        "document.getElementById('src').value=d.src||'';"
        "document.getElementById('st').textContent=(d.online?'桥在线':'桥离线')+' · '+(d.loaded?'音源已加载':'音源未加载')"
        "+' · '+(d.platforms||'无平台')+(d.error?' · '+d.error:'');}catch(e){}}"
        "async function save(){var hub=document.getElementById('hub').value.trim();"
        "var src=document.getElementById('src').value.trim();"
        "if(!hub&&!src){alert('请填桥地址或音源链接');return}"
        "var r=await fetch('/api/music/source',{method:'POST',body:JSON.stringify({hub:hub,src:src})});"
        "var d=await r.json();alert(d.ok?'已保存，音源已加载：'+(d.platforms||''):'失败：'+(d.error||''));st();load();}"
        "function tab(b){cur=b;['hot','discover','recommend'].forEach(function(k){"
        "var e=document.getElementById('t_'+k);e.className=(k==b?'on':'gray')});load();}"
        "function load(){fetch('/api/music/board?board='+cur).then(function(r){return r.json()}).then(function(d){"
        "listEl.innerHTML='';if(!d.items||!d.items.length){listEl.textContent='暂无内容：先在上面保存桥地址并刷新';return}"
        "d.items.forEach(function(it){var row=document.createElement('div');row.className='row';"
        "var s=document.createElement('span');s.textContent=(it.i+1)+'. '+it.title+(it.artist?' - '+it.artist:'');"
        "var b=document.createElement('button');b.className='gray';b.textContent='播放';"
        "b.onclick=function(){pb(it.i)};row.appendChild(s);row.appendChild(b);listEl.appendChild(row)})})"
        ".catch(function(){listEl.textContent='读取失败，检查桥是否在线'})}"
        "async function pb(i){try{await fetch('/api/music/playboard',{method:'POST',"
        "body:JSON.stringify({board:cur,idx:i})});}catch(e){}}"
        "async function pk(it){try{await fetch('/api/music/playkey',{method:'POST',"
        "body:JSON.stringify({source:it.source||'wy',key:it.key,title:it.title,artist:it.artist})});}catch(e){}}"
        "async function srch(play){var q=document.getElementById('q').value.trim();"
        "if(!q){alert('请输入歌名或歌手');return}var el=document.getElementById('slist');el.textContent='搜索中…';"
        "var d=null;for(var k=0;k<30;k++){try{d=await (await fetch('/api/music/search?q='+encodeURIComponent(q))).json()}"
        "catch(e){el.textContent='搜索失败，检查桥是否在线';return}"
        "if(d&&d.pending){await new Promise(function(r){setTimeout(r,400)});continue}break}"
        "if(!d||d.pending){el.textContent='搜索超时：桥离线或音源响应太慢';return}"
        "if(!d.items||!d.items.length){el.textContent='没找到「'+q+'」，换个关键词试试';return}"
        "if(play){await pk(d.items[0]);el.textContent='正在缓冲播放：'+d.items[0].title+(d.items[0].artist?' - '+d.items[0].artist:'');return}"
        "el.innerHTML='';d.items.forEach(function(it){var row=document.createElement('div');row.className='row';"
        "var s=document.createElement('span');s.textContent=(it.i+1)+'. '+it.title+(it.artist?' - '+it.artist:'');"
        "var b=document.createElement('button');b.className='gray';b.textContent='播放';"
        "b.onclick=function(){pk(it)};row.appendChild(s);row.appendChild(b);el.appendChild(row)})}"
        "async function ctl(a){try{await fetch('/api/music/control',{method:'POST',body:JSON.stringify({action:a})});}"
        "catch(e){}}"
        "async function up(){var f=document.getElementById('f').files[0];if(!f){alert('请选择 mp3 文件');return}"
        "var r=await fetch('/api/upload?kind=music&target=udisk&name='+encodeURIComponent(f.name),"
        "{method:'POST',body:f});var d=await r.json();alert(d.ok?'上传成功：'+d.path:'失败：'+(d.error||''));}"
        "st();load();setInterval(st,10000);"
        "</script>";
    send_resp(cfd, 200, "text/html; charset=utf-8", page, strlen(page));
}

static void handle_notify(int cfd, const char *body, AppState *st) {
    char title[48] = "手机推送";
    char msg[160] = "";
    const char *b = body;
    while (*b == ' ' || *b == '\r' || *b == '\n') b++;
    if (*b == '{') {
        json_get_str(b, "title", title, sizeof(title));
        if (!json_get_str(b, "body", msg, sizeof(msg))) {
            json_get_str(b, "msg", msg, sizeof(msg));
        }
    } else if (*b) {
        snprintf(msg, sizeof(msg), "%s", b);
    }
    if (msg[0] || strcmp(title, "手机推送") != 0) {
        notify_add_external(title, msg, st);
    }
    send_json(cfd, 200, "{\"ok\":true}");
}

static int serve_disk_file(int cfd, const char *path, const char *ctype) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return 0; }
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    send_resp(cfd, 200, ctype, buf, n);
    free(buf);
    return 1;
}

static void serve_webapp(int cfd, const char *path) {
    if (strcmp(path, "/manifest.json") == 0) {
        if (serve_disk_file(cfd, "/var/upgrade/webapp/manifest.json", "application/manifest+json; charset=utf-8")) return;
        if (serve_disk_file(cfd, "/mnt/udisk/webapp/manifest.json", "application/manifest+json; charset=utf-8")) return;
        const char *mf = "{\"name\":\"智伴宝宝工作台\",\"short_name\":\"智伴宝宝\",\"start_url\":\"/\","
                         "\"display\":\"standalone\",\"background_color\":\"#eef8fd\","
                         "\"theme_color\":\"#1e9ce6\"}";
        send_resp(cfd, 200, "application/manifest+json; charset=utf-8", mf, strlen(mf));
        return;
    }
    if (serve_disk_file(cfd, "/var/upgrade/webapp/index.html", "text/html; charset=utf-8")) return;
    if (serve_disk_file(cfd, "/mnt/udisk/webapp/index.html", "text/html; charset=utf-8")) return;
    const char *fb =
        "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>智伴宝宝学习工作台</title>"
        "<style>body{font-family:sans-serif;background:#f4f9fc;color:#1d3557;margin:0;padding:16px}"
        ".card{background:#fff;border-radius:16px;padding:16px;margin-bottom:14px;box-shadow:0 2px 8px rgba(0,0,0,.06)}"
        "button{border:0;border-radius:10px;padding:10px 14px;margin:4px;background:#1e9ce6;color:#fff;font-size:15px}"
        ".pink{background:#f0528b}.warn{background:#e65c52}.ok{background:#0e9e7e}</style>"
        "<h2>智伴宝宝学习工作台</h2>"
        "<div class=card id=info>加载中...</div>"
        "<div class=card><b>主题皮肤</b><br>"
        "<button onclick=\"cfg({kid_theme:0})\">男宝蓝天版</button>"
        "<button class=pink onclick=\"cfg({kid_theme:1})\">女宝粉甜版</button></div>"
        "<div class=card><b>防沉迷（每日游戏上限）</b><br>"
        "<button onclick=\"cfg({game_daily_limit:3})\">3局</button>"
        "<button onclick=\"cfg({game_daily_limit:5})\">5局</button>"
        "<button onclick=\"cfg({game_daily_limit:10})\">10局</button>"
        "<button onclick=\"cfg({game_daily_limit:0})\">不限</button>"
        "<button class=ok onclick=\"cfg({reset_plays:1})\">重置今日局数</button></div>"
        "<div class=card><b>电源</b><br>"
        "<button onclick=\"fetch('/api/control',{method:'POST',body:JSON.stringify({action:'sleep'})})\">立即休眠</button>"
        "<button onclick=\"fetch('/api/control',{method:'POST',body:JSON.stringify({action:'wake'})})\">唤醒屏幕</button></div>"
        "<script>async function load(){let r=await fetch('/api/status');let d=await r.json();"
        "info.innerHTML=`<b>星星币</b>：${d.stars} 颗<br>"
        "<b>今日学习</b>：识字 ${d.study_today.hanzi} · 数学 ${d.study_today.math} · 古诗 ${d.study_today.poem} · 英语 ${d.study_today.english}<br>"
        "<b>累计学习</b>：识字 ${d.study_total.hanzi} · 数学 ${d.study_total.math} · 古诗 ${d.study_total.poem} · 英语 ${d.study_total.english}<br>"
        "<b>游戏防沉迷</b>：今日已玩 ${d.game_today_plays} 局，上限 ${d.game_daily_limit||'不限'}`}"
        "async function cfg(o){await fetch('/api/kid_cfg',{method:'POST',body:JSON.stringify(o)});load()}load()</script>";
    send_resp(cfd, 200, "text/html; charset=utf-8", fb, strlen(fb));
}
static int handle_client(int cfd, AppState *st) {
    struct timeval tv = {2, 0};
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    char hdr[4096];
    int hlen = 0;
    char *body_start = NULL;
    while (hlen < (int)sizeof(hdr) - 1) {
        ssize_t n = recv(cfd, hdr + hlen, (size_t)(sizeof(hdr) - 1 - hlen), 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        hlen += (int)n;
        hdr[hlen] = '\0';
        body_start = strstr(hdr, "\r\n\r\n");
        if (body_start) { body_start += 4; break; }
    }
    if (!body_start) return 0;

    char method[12] = "", target[1024] = "";
    if (sscanf(hdr, "%11s %1023s", method, target) != 2) return 0;
    if (strcmp(method, "OPTIONS") == 0) { send_resp(cfd, 204, "text/plain", "", 0); return 0; }

    char *qs = strchr(target, '?');
    if (qs) *qs++ = '\0';

    size_t content_len = 0;
    const char *cl_p = hdr;
    while (*cl_p && cl_p < body_start) {
        if ((cl_p == hdr || cl_p[-1] == '\n') && strncasecmp(cl_p, "Content-Length:", 15) == 0) {
            content_len = (size_t)strtoul(cl_p + 15, NULL, 10);
            break;
        }
        cl_p++;
    }
    size_t init_len = (size_t)(hlen - (int)(body_start - hdr));

    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/upload") == 0) {
        handle_upload(cfd, qs ? qs : "", body_start, init_len, content_len, st);
        return 0;
    }

    char *body = NULL;
    size_t blen = init_len;
    if (content_len > 0 && content_len <= MAX_CONF_BYTES) {
        body = (char *)malloc(content_len + 1);
        if (!body) { send_json(cfd, 500, "{\"ok\":false}"); return 0; }
        size_t copy = (init_len > content_len) ? content_len : init_len;
        if (copy > 0) memcpy(body, body_start, copy);
        blen = copy;
        while (blen < content_len) {
            ssize_t n = recv(cfd, body + blen, content_len - blen, 0);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            blen += (size_t)n;
        }
        body[blen] = '\0';
    } else {
        body = (char *)malloc(init_len + 1);
        if (!body) return 0;
        if (init_len > 0) memcpy(body, body_start, init_len);
        body[init_len] = '\0';
    }

    int deferred = 0;
    if (strcmp(method, "GET") == 0) {
        if (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0 ||
            strcmp(target, "/manifest.json") == 0) serve_webapp(cfd, target);
        else if (strcmp(target, "/music") == 0) handle_music_page(cfd);
        else if (strcmp(target, "/api/status") == 0) handle_status(cfd, st);
        else if (strcmp(target, "/api/music/status") == 0) handle_music_status(cfd, st);
        else if (strcmp(target, "/api/music/list") == 0) handle_music_list(cfd, st);
        else if (strcmp(target, "/api/music/source") == 0) handle_music_source(cfd);
        else if (strcmp(target, "/api/music/board") == 0) handle_music_board(cfd, qs ? qs : "");
        else if (strcmp(target, "/api/music/search") == 0) handle_music_search(cfd, qs ? qs : "");
        else if (strcmp(target, "/api/config") == 0) handle_config_get(cfd, qs ? qs : "");
        else if (strcmp(target, "/api/files") == 0) handle_files_list(cfd, qs ? qs : "");
        else send_json(cfd, 404, "{\"ok\":false,\"error\":\"not found\"}");
    } else if (strcmp(method, "POST") == 0) {
        if (strcmp(target, "/notify") == 0 || strcmp(target, "/api/notify") == 0) handle_notify(cfd, body, st);
        else if (strcmp(target, "/api/music/play") == 0) handle_music_play(cfd, body, st);
        else if (strcmp(target, "/api/music/control") == 0) handle_music_control(cfd, body, st);
        else if (strcmp(target, "/api/music/push") == 0) handle_music_push(cfd, body, st);
        else if (strcmp(target, "/api/music/source") == 0) handle_music_source_set(cfd, body, st);
        else if (strcmp(target, "/api/music/playboard") == 0) handle_music_playboard(cfd, body, st);
        else if (strcmp(target, "/api/music/playkey") == 0) handle_music_playkey(cfd, body, st);
        else if (strcmp(target, "/api/control") == 0) deferred = handle_control(cfd, body, st);
        else if (strcmp(target, "/api/action") == 0) deferred = handle_action(cfd, body, st);
        else if (strcmp(target, "/api/config") == 0) handle_config_post(cfd, qs ? qs : "", body, blen, st);
        else if (strcmp(target, "/api/kid_cfg") == 0) handle_kid_cfg(cfd, body, st);
        else if (strcmp(target, "/api/files/delete") == 0) handle_file_delete(cfd, body, st);
        else send_json(cfd, 404, "{\"ok\":false,\"error\":\"not found\"}");
    } else {
        send_json(cfd, 405, "{\"ok\":false}");
    }
    free(body);
    return deferred;
}

void web_ctrl_init(void) {
#ifdef ZB_PREVIEW
    return;
#endif
    if (g_srv_fd >= 0) return;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(WEB_CTRL_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 && listen(fd, 8) == 0) {
        g_srv_fd = fd;
        fprintf(stderr, "WebCtrl: listening on :%d\n", WEB_CTRL_PORT);
    } else {
        close(fd);
    }
}

void web_ctrl_shutdown(void) {
    if (g_srv_fd >= 0) { close(g_srv_fd); g_srv_fd = -1; }
}

void web_ctrl_tick(AppState *st) {
    if (g_srv_fd < 0) return;
    for (int i = 0; i < 4; i++) {
        int cfd = accept(g_srv_fd, NULL, NULL);
        if (cfd < 0) break;
        int deferred = handle_client(cfd, st);
        close(cfd);
        if (deferred == 1) { app_enter_sleep(st); break; }
        else if (deferred == 2) { app_system_reboot(st); break; }
        else if (deferred == 3) { app_system_poweroff(st); break; }
        else if (deferred == 4) { app_enter_standby(st); break; }
    }
}

/* ================== 小智 / 外部脚本 → UI 命令通道 ==================
 * 写 /tmp/zb_ui_cmd.json（建议先写 .tmp 再 rename），main 循环每 300ms 消费一次并删除：
 *   {"cmd":"music_play","q":"小星星"}       按歌名模糊点播（会话中会等对话结束再播）
 *   {"cmd":"music_control","q":"pause"}     play/pause/toggle/next/prev/stop
 *   {"cmd":"music_tab","tab":1}             打开音乐并定位到 tab（0=播放 1=歌单 2=白噪音）
 *   {"cmd":"screen","to":"music|files|home"} 切屏
 */
#define ZB_CMD_FILE "/tmp/zb_ui_cmd.json"

void zb_cmd_tick(AppState *st) {
    static uint64_t last_poll = 0;
    static char pend_q[128] = "";
    if (!st) return;
    if (last_poll && st->now_ms > last_poll && st->now_ms - last_poll < 300) return;
    last_poll = st->now_ms;

    /* 语音会话进行中先不抢音频，等这轮对话说完再开始播放 */
    if (pend_q[0] && !voice_hud_is_session_busy()) {
        char title[96];
        if (zen_play_query(pend_q, title, sizeof(title)) == 1) {
            st->back_screen = SCREEN_AV;
            st->screen = SCREEN_AUDIO_ZEN;
            st->need_redraw = 1;
        }
        pend_q[0] = '\0';
    }

    FILE *f = fopen(ZB_CMD_FILE, "r");
    if (!f) return;
    char buf[512];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    unlink(ZB_CMD_FILE); /* 先删，避免同一条命令被重复执行 */

    char cmd[32] = "", q[128] = "", to[32] = "";
    int tab = -1;
    json_get_str(buf, "cmd", cmd, sizeof(cmd));
    json_get_str(buf, "q", q, sizeof(q));
    json_get_str(buf, "to", to, sizeof(to));
    json_get_int(buf, "tab", &tab);

    if (strcmp(cmd, "music_play") == 0 && q[0]) {
        if (voice_hud_is_session_busy()) {
            snprintf(pend_q, sizeof(pend_q), "%s", q);
        } else {
            char title[96];
            if (zen_play_query(q, title, sizeof(title)) == 1) {
                st->back_screen = SCREEN_AV;
                st->screen = SCREEN_AUDIO_ZEN;
                st->need_redraw = 1;
            }
        }
    } else if (strcmp(cmd, "music_tab") == 0) {
        zen_open(tab >= 0 ? tab : 1);
        st->back_screen = SCREEN_AV;
        st->screen = SCREEN_AUDIO_ZEN;
        st->need_redraw = 1;
    } else if (strcmp(cmd, "music_control") == 0) {
        if (zen_control(q)) st->need_redraw = 1;
    } else if (strcmp(cmd, "screen") == 0) {
        if (strcmp(to, "music") == 0) {
            zen_open(1);
            st->back_screen = SCREEN_AV;
            st->screen = SCREEN_AUDIO_ZEN;
        } else if (strcmp(to, "files") == 0 || strcmp(to, "card") == 0) {
            files_open_tf(st);
            st->back_screen = SCREEN_AV;
            st->screen = SCREEN_FILES;
        } else if (strcmp(to, "home") == 0) {
            st->screen = SCREEN_HOME;
            st->back_screen = SCREEN_HOME;
        }
        st->need_redraw = 1;
    }
}
