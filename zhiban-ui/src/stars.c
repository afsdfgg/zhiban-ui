/* 星星币：学习打卡与游戏奖励的通用虚拟币，独立于各 app 持久化 */
#include "apps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STARS_PATH "/mnt/udisk/stars.conf"
#define STARS_DEFAULT 97

static int g_stars = STARS_DEFAULT;
static int g_loaded = 0;

static void stars_load(void) {
    if (g_loaded) return;
    g_loaded = 1;
    FILE *f = fopen(STARS_PATH, "r");
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int v = 0;
        if (sscanf(line, "stars=%d", &v) == 1 && v >= 0) g_stars = v;
    }
    fclose(f);
}

static void stars_save(void) {
    FILE *f = fopen(STARS_PATH, "w");
    if (!f) return;
    fprintf(f, "stars=%d\n", g_stars);
    fclose(f);
}

int stars_get(void) {
    stars_load();
    return g_stars;
}

void stars_add(int delta) {
    if (delta == 0) return;
    stars_load();
    g_stars += delta;
    if (g_stars < 0) g_stars = 0;
    stars_save();
}

void stars_reset(void) {
    stars_load();
    g_stars = STARS_DEFAULT;
    stars_save();
}
