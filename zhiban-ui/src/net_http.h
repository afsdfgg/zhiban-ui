#ifndef NET_HTTP_H
#define NET_HTTP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns HTTP status code (e.g. 200) on success, or negative on socket/DNS error */
int http_get(const char *url, char *out_buf, size_t out_cap);
int http_post(const char *url, const char *auth_bearer, const char *json_body,
              char *out_buf, size_t out_cap);
int http_post_raw(const char *url, const char *content_type, const void *body,
                  size_t body_len, char *out_buf, size_t out_cap);
/* 流式下载（仅 http://）到本地文件，成功返回 0，失败返回负值；max_bytes 为上限 */
int http_download_file(const char *url, const char *dest_path, size_t max_bytes);

#ifdef __cplusplus
}
#endif

#endif
