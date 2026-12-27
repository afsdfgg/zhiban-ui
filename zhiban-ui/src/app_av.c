/* 影音：音乐播放器（扫码推歌 / 小智点歌）与 TF 储存卡浏览双入口 */
#include "apps.h"
#include "kid_theme.h"

#include <stdio.h>
#include <string.h>

static const Rect AV_BACK = {18, 12, 108, 46};

static Rect card_music(void)   { return (Rect){28, 100, 360, 332}; }
static Rect card_storage(void) { return (Rect){412, 100, 360, 332}; }

/* 是否真的有用户歌曲（扫描不到时 zen 会用内置示例占位） */
static int has_real_music(void) {
    char title[96], path[320];
    int n = zen_song_count();
    for (int i = 0; i < n && i < 8; i++) {
        if (zen_song_at(i, title, sizeof(title), path, sizeof(path)) &&
            !strstr(path, "use_limit_exhausted")) {
            return 1;
        }
    }
    return 0;
}

static void draw_back_btn(const KidTheme *kt) {
    gfx_fill_round_rect(AV_BACK.x, AV_BACK.y, AV_BACK.w, AV_BACK.h, 23, kt->back_btn);
    gfx_draw_text_centered(AV_BACK, "< 返回", 20, rgb565(255, 255, 255));
}

/* 音乐图标：圆底 + 播放三角 + 右侧音符 */
static void draw_music_icon(int cx, int cy, uint16_t accent) {
    gfx_fill_circle(cx, cy + 4, 62, rgb565(228, 234, 244));
    gfx_fill_circle(cx, cy, 60, accent);
    for (int dy = -22; dy <= 22; dy++) {
        int ady = dy < 0 ? -dy : dy;
        int len = (22 - ady) * 26 / 22;
        gfx_fill_rect(cx - 14, cy + dy, len + 1, 1, rgb565(255, 255, 255));
    }
}

/* 储存卡图标：卡片轮廓 + 金属触点 */
static void draw_storage_icon(int cx, int cy, uint16_t accent, uint16_t ink) {
    gfx_fill_circle(cx, cy + 4, 62, rgb565(228, 234, 244));
    gfx_fill_circle(cx, cy, 60, accent);
    int w = 62, h = 78;
    int x = cx - w / 2, y = cy - h / 2 + 2;
    gfx_fill_round_rect(x, y, w, h, 8, rgb565(255, 255, 255));
    /* 触点条纹 */
    for (int i = 0; i < 3; i++) {
        gfx_fill_rect(x + 10, y + 11 + i * 11, 42, 5, rgb565(214, 222, 236));
    }
    /* 卡名 */
    gfx_draw_text_centered((Rect){x, y + 44, w, 18}, "TF", 12, ink);
    /* 下方梯形缺口 */
    gfx_fill_rect(x + 18, y + h - 13, 26, 13, accent);
}

static void draw_card(const KidTheme *kt, Rect r, int is_music, int playing) {
    gfx_fill_round_rect(r.x, r.y + 6, r.w, r.h, 26, kt->card_shadow);
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, 26, rgb565(255, 255, 255));
    gfx_stroke_round_rect(r.x, r.y, r.w, r.h, 26, 2, kt->card_border);

    int cx = r.x + r.w / 2;
    if (is_music) draw_music_icon(cx, r.y + 86, kt->accent);
    else draw_storage_icon(cx, r.y + 86, rgb565(94, 178, 158), kt->title_ink);

    gfx_draw_text_centered((Rect){r.x, r.y + 160, r.w, 44}, is_music ? "音乐" : "储存卡", 32, kt->title_ink);
    gfx_draw_text_centered((Rect){r.x, r.y + 204, r.w, 28},
                           is_music ? "播放器 · 扫码推歌" : "TF 卡 · 浏览文件", 16, kt->sub_ink);

    /* 状态胶囊 */
    char status[96];
    if (is_music) {
        char title[96] = "";
        int n = zen_song_count();
        int real = has_real_music();
        int has = real ? zen_now_title(title, sizeof(title)) : 0;
        if (playing && has) snprintf(status, sizeof(status), "播放中：%s", title);
        else if (has) snprintf(status, sizeof(status), "%d 首 · %s", n, title);
        else if (real) snprintf(status, sizeof(status), "共 %d 首 · 点此播放", n);
        else snprintf(status, sizeof(status), "还没有歌曲 · 进歌单扫码推歌");
    } else {
        snprintf(status, sizeof(status), "查看 TF 卡内的音乐与文件");
    }
    Rect pill = {r.x + 18, r.y + 250, r.w - 36, 44};
    gfx_fill_round_rect(pill.x, pill.y, pill.w, pill.h, 14, kt->key_fn_bg);
    gfx_set_clip(pill.x + 8, pill.y, pill.w - 16, pill.h);
    gfx_draw_text_centered(pill, status, 15, kt->accent);
    gfx_reset_clip();

    Rect hint = {r.x + 18, r.y + 300, r.w - 36, 24};
    gfx_draw_text_centered(hint, "点击进入", 14, kt->sub_ink);
}

void av_init(void) {}

void av_tick(AppState *st) { (void)st; }

void av_handle_event(AppState *st, const TouchEvent *ev) {
    if (!st || !ev || ev->type != TOUCH_TAP) return;
    if (rect_contains(AV_BACK, ev->x, ev->y)) {
        st->screen = SCREEN_HOME;
        st->back_screen = SCREEN_HOME;
        st->need_redraw = 1;
        return;
    }
    if (rect_contains(card_music(), ev->x, ev->y)) {
        /* 有歌直接进播放页，还没有歌先给歌单（可扫码推歌） */
        zen_open(has_real_music() ? 0 : 1);
        st->back_screen = SCREEN_AV;
        st->screen = SCREEN_AUDIO_ZEN;
        st->need_redraw = 1;
        return;
    }
    if (rect_contains(card_storage(), ev->x, ev->y)) {
        files_open_tf(st);
        st->back_screen = SCREEN_AV;
        st->screen = SCREEN_FILES;
        st->need_redraw = 1;
    }
}

void av_render(AppState *st) {
    const KidTheme *kt = kid_theme_get(st->kid_theme);
    gfx_fill_rect(0, 0, 800, 480, kt->page_bg);
    gfx_fill_rect(0, 0, 800, 70, rgb565(255, 255, 255));
    gfx_fill_rect(0, 69, 800, 2, kt->topbar_line);
    draw_back_btn(kt);
    gfx_draw_text_centered((Rect){180, 12, 440, 46}, "影音", 28, kt->title_ink);

    draw_card(kt, card_music(), 1, zen_is_playing());
    draw_card(kt, card_storage(), 0, 0);
}
