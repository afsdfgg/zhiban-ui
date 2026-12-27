#ifndef MUSIC_HUB_H
#define MUSIC_HUB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_MAX_ITEMS 60

typedef struct {
    char title[96];
    char artist[64];
    char source[8];
    char key[64];
} HubItem;

typedef struct {
    char hub[160];      /* 桥地址，如 http://192.168.1.5:8766 */
    char src[256];      /* 音源 JS 链接 */
    char name[64];      /* 音源名称（桥返回） */
    char platforms[64]; /* wy,tx,kw,kg,mg */
    int  loaded;        /* 音源是否已在桥内加载成功 */
    int  online;        /* 桥是否可达 */
    char err[96];
} HubStatus;

/* 读取 /mnt/udisk/music_source.conf 配置 */
void hub_load_config(void);

/* 当前状态（只读副本） */
const HubStatus *hub_status(void);

/* 保存桥地址与音源链接，并通知桥加载音源；返回 0 成功 */
int hub_configure(const char *hub_url, const char *src_url);

/* 从桥刷新音源状态，返回 0 表示桥可达 */
int hub_refresh(void);

/* 榜单：board = "hot" / "discover" / "recommend"，返回条数（失败返回 -1，可用缓存） */
int hub_board(const char *board, HubItem *out, int cap);

/* 搜索，返回条数（失败 -1） */
int hub_search(const char *q, HubItem *out, int cap);

/* 生成设备可直接下载的音频地址：<hub>/api/stream?source=xx&key=yy */
int hub_stream_url(const HubItem *it, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
