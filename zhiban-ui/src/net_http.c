/* strcasestr：musl 需要 _GNU_SOURCE 才会声明 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "net_http.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static int parse_url(const char *url, char *host, size_t hlen,
                     char *port, size_t plen, char *path, size_t pathlen) {
    if (!url || strncmp(url, "http://", 7) != 0) return -1;
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    const char *colon = strchr(p, ':');
    if (colon && (!slash || colon < slash)) {
        size_t hn = (size_t)(colon - p);
        if (hn >= hlen) hn = hlen - 1;
        memcpy(host, p, hn);
        host[hn] = '\0';
        size_t pn = slash ? (size_t)(slash - (colon + 1)) : strlen(colon + 1);
        if (pn >= plen) pn = plen - 1;
        memcpy(port, colon + 1, pn);
        port[pn] = '\0';
    } else {
        size_t hn = slash ? (size_t)(slash - p) : strlen(p);
        if (hn >= hlen) hn = hlen - 1;
        memcpy(host, p, hn);
        host[hn] = '\0';
        snprintf(port, plen, "80");
    }
    snprintf(path, pathlen, "%s", slash ? slash : "/");
    return 0;
}

static int send_all_retry(int sock, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(sock, p + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int http_request(const char *method, const char *url,
                        const char *auth_bearer, const char *json_body,
                        char *out_buf, size_t out_cap) {
    if (out_buf && out_cap > 0) out_buf[0] = '\0';

    char host[128], port[16], path[384];
    if (parse_url(url, host, sizeof(host), port, sizeof(port), path, sizeof(path)) != 0) {
        return -1;
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        return -2;
    }

    int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        freeaddrinfo(res);
        return -3;
    }

    struct timeval tv = {5, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(sock, res->ai_addr, res->ai_addrlen);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd = {sock, POLLOUT, 0};
        if (poll(&pfd, 1, 4000) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    freeaddrinfo(res);
    if (rc != 0) {
        close(sock);
        return -4;
    }
    fcntl(sock, F_SETFL, flags);

    char req[1280];
    int req_len = 0;
    if (json_body) {
        size_t blen = strlen(json_body);
        if (auth_bearer && auth_bearer[0]) {
            req_len = snprintf(req, sizeof(req),
                "%s %s HTTP/1.0\r\nHost: %s\r\nAuthorization: Bearer %s\r\n"
                "Content-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                method, path, host, auth_bearer, blen);
        } else {
            req_len = snprintf(req, sizeof(req),
                "%s %s HTTP/1.0\r\nHost: %s\r\n"
                "Content-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                method, path, host, blen);
        }
        if (send_all_retry(sock, req, (size_t)req_len) != 0) {
            close(sock);
            return -5;
        }
        if (blen > 0 && send_all_retry(sock, json_body, blen) != 0) {
            close(sock);
            return -5;
        }
    } else {
        req_len = snprintf(req, sizeof(req),
            "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZhibanOS/2.0\r\nConnection: close\r\n\r\n",
            method, path, host);
        if (send_all_retry(sock, req, (size_t)req_len) != 0) {
            close(sock);
            return -5;
        }
    }

    size_t cap = 32768;
    char *raw = (char *)malloc(cap);
    if (!raw) {
        close(sock);
        return -5;
    }
    size_t total = 0;
    while (total < cap - 1) {
        ssize_t n = recv(sock, raw + total, cap - 1 - total, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        total += (size_t)n;
    }
    raw[total] = '\0';
    close(sock);

    int status = -6;
    char *sp = strchr(raw, ' ');
    if (sp) status = atoi(sp + 1);

    char *body = strstr(raw, "\r\n\r\n");
    if (body) {
        body += 4;
        if (out_buf && out_cap > 0) {
            size_t bl = total - (size_t)(body - raw);
            if (bl >= out_cap) bl = out_cap - 1;
            memcpy(out_buf, body, bl);
            out_buf[bl] = '\0';
        }
    }
    free(raw);
    return status;
}

int http_get(const char *url, char *out_buf, size_t out_cap) {
    return http_request("GET", url, NULL, NULL, out_buf, out_cap);
}

int http_post(const char *url, const char *auth_bearer, const char *json_body,
              char *out_buf, size_t out_cap) {
    return http_request("POST", url, auth_bearer, json_body ? json_body : "{}", out_buf, out_cap);
}

int http_post_raw(const char *url, const char *content_type, const void *body,
                  size_t body_len, char *out_buf, size_t out_cap) {
    if (out_buf && out_cap > 0) out_buf[0] = '\0';

    char host[128], port[16], path[384];
    if (parse_url(url, host, sizeof(host), port, sizeof(port), path, sizeof(path)) != 0) {
        return -1;
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        return -2;
    }

    int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        freeaddrinfo(res);
        return -3;
    }

    struct timeval tv = {18, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(sock, res->ai_addr, res->ai_addrlen);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd = {sock, POLLOUT, 0};
        if (poll(&pfd, 1, 4000) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    freeaddrinfo(res);
    if (rc != 0) {
        close(sock);
        return -4;
    }
    fcntl(sock, F_SETFL, flags);

    char hdr[1024];
    const char *ct = (content_type && content_type[0]) ? content_type : "application/octet-stream";
    int hlen = snprintf(hdr, sizeof(hdr),
        "POST %s HTTP/1.0\r\nHost: %s\r\nContent-Type: %s\r\n"
        "Content-Length: %zu\r\nConnection: close\r\n\r\n",
        path, host, ct, body_len);

    size_t hsent = 0;
    while (hsent < (size_t)hlen) {
        ssize_t n = send(sock, hdr + hsent, (size_t)hlen - hsent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(sock);
            return -5;
        }
        hsent += (size_t)n;
    }

    const uint8_t *bp = (const uint8_t *)body;
    size_t bsent = 0;
    while (bsent < body_len) {
        ssize_t n = send(sock, bp + bsent, body_len - bsent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(sock);
            return -5;
        }
        bsent += (size_t)n;
    }

    size_t cap = 32768;
    char *raw = (char *)malloc(cap);
    if (!raw) {
        close(sock);
        return -5;
    }
    size_t total = 0;
    while (total < cap - 1) {
        ssize_t n = recv(sock, raw + total, cap - 1 - total, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        total += (size_t)n;
    }
    raw[total] = '\0';
    close(sock);

    int status = -6;
    char *sp = strchr(raw, ' ');
    if (sp) status = atoi(sp + 1);

    char *rbody = strstr(raw, "\r\n\r\n");
    if (rbody) {
        rbody += 4;
        if (out_buf && out_cap > 0) {
            size_t bl = total - (size_t)(rbody - raw);
            if (bl >= out_cap) bl = out_cap - 1;
            memcpy(out_buf, rbody, bl);
            out_buf[bl] = '\0';
        }
    }
    free(raw);
    return status;
}

/* 流式下载 http:// 直链到文件（用于手机端「推送音乐直链」）。
 * 返回 0 成功；-1 参数/协议错误；-2 DNS；-3 响应异常或头部超限；-4 连接失败；
 * -5 本地写入失败；-6 超过大小上限；-7 服务器返回 chunked（不支持，请改用上传） */
int http_download_file(const char *url, const char *dest_path, size_t max_bytes) {
    if (!url || !dest_path || strncmp(url, "http://", 7) != 0) return -1;

    char host[128], port[16], path[384];
    if (parse_url(url, host, sizeof(host), port, sizeof(port), path, sizeof(path)) != 0) {
        return -1;
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        return -2;
    }

    int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        freeaddrinfo(res);
        return -4;
    }

    struct timeval tv = {20, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(sock, res->ai_addr, res->ai_addrlen);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd = {sock, POLLOUT, 0};
        if (poll(&pfd, 1, 5000) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &el);
            rc = (err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    freeaddrinfo(res);
    if (rc != 0) {
        close(sock);
        return -4;
    }
    fcntl(sock, F_SETFL, flags);

    char req[640];
    int req_len = snprintf(req, sizeof(req),
        "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZhibanOS/2.0\r\n"
        "Accept: audio/*,*/*\r\nConnection: close\r\n\r\n", path, host);
    size_t hsent = 0;
    while (hsent < (size_t)req_len) {
        ssize_t n = send(sock, req + hsent, (size_t)req_len - hsent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(sock);
            return -4;
        }
        hsent += (size_t)n;
    }

    uint8_t buf[8192];
    char head[4096];
    int hlen = 0;
    int header_done = 0;
    int status = 0;
    size_t total = 0;
    FILE *f = NULL;
    int ret = 0;

    for (;;) {
        ssize_t n = recv(sock, buf, sizeof(buf), 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;

        if (!header_done) {
            if (hlen + (int)n >= (int)sizeof(head)) { ret = -3; break; }
            memcpy(head + hlen, buf, (size_t)n);
            hlen += (int)n;
            head[hlen] = '\0';
            char *sep = strstr(head, "\r\n\r\n");
            if (!sep) continue;
            char *sp = strchr(head, ' ');
            status = sp ? atoi(sp + 1) : 0;
            if (status != 200 && status != 206) { ret = -3; break; }
            if (strcasestr(head, "chunked")) { ret = -7; break; }
            char *cl = strcasestr(head, "Content-Length:");
            if (cl) {
                size_t declared = (size_t)strtoul(cl + 15, NULL, 10);
                if (declared > 0 && declared > max_bytes) { ret = -6; break; }
            }
            f = fopen(dest_path, "wb");
            if (!f) { ret = -5; break; }
            size_t hdr_len = (size_t)(sep - head) + 4;
            size_t body = (size_t)hlen - hdr_len;
            if (body > 0) {
                if (total + body > max_bytes) { ret = -6; break; }
                if (fwrite(head + hdr_len, 1, body, f) != body) { ret = -5; break; }
                total += body;
            }
            header_done = 1;
        } else {
            if (total + (size_t)n > max_bytes) { ret = -6; break; }
            if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) { ret = -5; break; }
            total += (size_t)n;
        }
    }
    close(sock);
    if (f) {
        if (ret == 0 && fflush(f) != 0) ret = -5;
        if (fclose(f) != 0 && ret == 0) ret = -5;
    }
    if (ret == 0 && (!header_done || total == 0)) ret = -3;
    if (ret != 0) unlink(dest_path);
    return ret;
}
