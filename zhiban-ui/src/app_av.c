/* 影音：独立影音中心入口（音乐 / 视频），当前为基础骨架页面 */
#include "apps.h"
#include "kid_theme.h"

#include <stdio.h>

static void draw_back_btn(const KidTheme *kt) {
    Rect b_back = {18, 12, 108, 46};
    gfx_fill_round_rect(b_back.x, b_back.y, b_back.w, b_back.h, 23, kt->back_btn);
    gfx_draw_text_centered(b_back, "< 返回", 20, rgb565(255, 255, 255));
}

void av_init(void) {}

void av_tick(AppState *st) { (void)st; }

void av_handle_event(AppState *st, const TouchEvent *ev) {
    if (!st || !ev || ev->type != TOUCH_TAP) return;
    if (rect_contains((Rect){18, 12, 108, 46}, ev->x, ev->y)) {
        st->screen = SCREEN_HOME;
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

    /* 主卡片：居中播放图标 + 模块说明 */
    Rect card = {28, 94, 744, 362};
    gfx_fill_round_rect(card.x, card.y + 5, card.w, card.h, 26, kt->card_shadow);
    gfx_fill_round_rect(card.x, card.y, card.w, card.h, 26, rgb565(255, 255, 255));
    gfx_stroke_round_rect(card.x, card.y, card.w, card.h, 26, 2, kt->card_border);

    int cx = card.x + card.w / 2, cy = card.y + 124;
    gfx_fill_circle(cx, cy + 4, 64, kt->card_shadow);
    gfx_fill_circle(cx, cy, 62, kt->accent);
    /* 白色播放三角 */
    for (int dy = -24; dy <= 24; dy++) {
        int ady = dy < 0 ? -dy : dy;
        int len = (24 - ady) * 30 / 24;
        gfx_fill_rect(cx - 16, cy + dy, len + 1, 1, rgb565(255, 255, 255));
    }

    gfx_draw_text_centered((Rect){card.x, card.y + 214, card.w, 46}, "影音中心", 32, kt->title_ink);
    gfx_draw_text_centered((Rect){card.x, card.y + 266, card.w, 30}, "音乐 · 视频 · 离线播放", 17, kt->sub_ink);

    Rect hint = {card.x + 22, card.y + 308, card.w - 44, 44};
    gfx_fill_round_rect(hint.x, hint.y, hint.w, hint.h, 14, kt->key_fn_bg);
    gfx_draw_text_centered(hint, "影音模块已就位，播放功能建设中", 16, kt->accent);
}
