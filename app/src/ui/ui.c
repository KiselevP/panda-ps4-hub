#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ui/ui.h"
#include "ui/font.h"
#include "sys/fw.h"
#include "sys/goldhen.h"
#include "sys/log.h"
#include "sys/wishlist.h"
#include "sys/config.h"
#include "dl.h"
#include "ui/stb_image.h"

Font *g_font;
Font *g_font_big;
Font *g_font_small;

static SDL_Surface *s_fb;   /* ARGB-бэкбуфер */
static SDL_Surface *s_win;  /* экран консоли */
static SDL_Surface *s_glyphs[GLYPH_COUNT];

static const struct { Screen s; const char *name; } NAV[] = {
    { SCREEN_CATALOG,   "Каталог" },
    { SCREEN_SEARCH,    "Поиск" },
    { SCREEN_WISHLIST,  "Хочу поиграть" },
    { SCREEN_DOWNLOADS, "Загрузки" },
    { SCREEN_LIBRARY,   "Установлено" },
    { SCREEN_FILES,     "Файлы" },
    { SCREEN_SETTINGS,  "Настройки" },
};

int ui_nav_count(void)
{
    return (int)(sizeof NAV / sizeof NAV[0]);
}

Screen ui_nav_screen(int idx)
{
    int n = ui_nav_count();
    if (idx < 0 || idx >= n) return SCREEN_CATALOG;
    return NAV[idx].s;
}

int ui_nav_index(Screen s)
{
    int n = ui_nav_count();
    for (int i = 0; i < n; i++) if (NAV[i].s == s) return i;
    return 0;
}

static void put_px(SDL_Surface *s, int x, int y, uint32_t rgb, int a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    if (a > 255) a = 255;
    uint32_t *p = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch) + x;
    *p = SDL_MapRGBA(s->format, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, (uint8_t)a);
}

static void over_px(SDL_Surface *s, int x, int y, uint32_t rgb, float cov)
{
    if (cov <= 0.0f || x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    if (cov > 1.0f) cov = 1.0f;
    const SDL_PixelFormat *f = s->format;
    uint32_t *p = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch) + x;
    uint32_t c = *p;
    int da = (int)((c & f->Amask) >> f->Ashift);
    int dr = (int)((c & f->Rmask) >> f->Rshift);
    int dg = (int)((c & f->Gmask) >> f->Gshift);
    int db = (int)((c & f->Bmask) >> f->Bshift);
    int sr = (rgb >> 16) & 0xff, sg = (rgb >> 8) & 0xff, sb = rgb & 0xff;
    float sa = cov;
    float fd = (float)da / 255.0f;
    float oa = sa + fd * (1.0f - sa);
    if (oa <= 0.001f) { *p = 0; return; }
    int nr = (int)((sr * sa + dr * fd * (1.0f - sa)) / oa + 0.5f);
    int ng = (int)((sg * sa + dg * fd * (1.0f - sa)) / oa + 0.5f);
    int nb = (int)((sb * sa + db * fd * (1.0f - sa)) / oa + 0.5f);
    int na = (int)(oa * 255.0f + 0.5f);
    *p = SDL_MapRGBA(f, (uint8_t)nr, (uint8_t)ng, (uint8_t)nb, (uint8_t)(na > 255 ? 255 : na));
}

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float abx = bx - ax, aby = by - ay;
    float apx = px - ax, apy = py - ay;
    float len2 = abx * abx + aby * aby;
    float t = len2 > 0.0f ? (apx * abx + apy * aby) / len2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float dx = px - (ax + abx * t), dy = py - (ay + aby * t);
    return sqrtf(dx * dx + dy * dy);
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

static SDL_Surface *make_face_glyph(PadGlyph g)
{
    const int sz = 30;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, sz, sz, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!s) return NULL;
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
    const float c = sz * 0.5f;
    const float r_out = 14.0f, r_in = 12.6f;
    uint32_t sym_col = 0x6fa8ff;
    if (g == GLYPH_CIRCLE) sym_col = 0xf06e78;
    else if (g == GLYPH_SQUARE) sym_col = 0xe07ab8;
    else if (g == GLYPH_TRIANGLE) sym_col = 0x4ad49a;

    for (int y = 0; y < sz; y++) {
        for (int x = 0; x < sz; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float d = sqrtf((px - c) * (px - c) + (py - c) * (py - c));
            float cov_bg = clamp01(r_out - d + 0.5f);
            if (cov_bg <= 0.0f) { put_px(s, x, y, 0, 0); continue; }
            float cov_bd = clamp01(r_out - d + 0.5f) * (1.0f - clamp01(r_in - d + 0.5f));
            over_px(s, x, y, 0x202530, cov_bg);
            over_px(s, x, y, 0x424b5f, cov_bd);

            float sd = 99.0f;
            if (g == GLYPH_CROSS) {
                float d1 = seg_dist(px, py, c - 5.5f, c - 5.5f, c + 5.5f, c + 5.5f);
                float d2 = seg_dist(px, py, c + 5.5f, c - 5.5f, c - 5.5f, c + 5.5f);
                sd = d1 < d2 ? d1 : d2;
            } else if (g == GLYPH_CIRCLE) {
                sd = fabsf(d - 6.3f);
            } else if (g == GLYPH_SQUARE) {
                float d1 = seg_dist(px, py, c - 5.5f, c - 5.5f, c + 5.5f, c - 5.5f);
                float d2 = seg_dist(px, py, c + 5.5f, c - 5.5f, c + 5.5f, c + 5.5f);
                float d3 = seg_dist(px, py, c + 5.5f, c + 5.5f, c - 5.5f, c + 5.5f);
                float d4 = seg_dist(px, py, c - 5.5f, c + 5.5f, c - 5.5f, c - 5.5f);
                sd = d1 < d2 ? d1 : d2;
                if (d3 < sd) sd = d3;
                if (d4 < sd) sd = d4;
            } else if (g == GLYPH_TRIANGLE) {
                float tx = c, ty = c - 6.2f;
                float lx = c - 6.2f, ly = c + 4.8f;
                float rx = c + 6.2f, ry = c + 4.8f;
                float d1 = seg_dist(px, py, tx, ty, rx, ry);
                float d2 = seg_dist(px, py, rx, ry, lx, ly);
                float d3 = seg_dist(px, py, lx, ly, tx, ty);
                sd = d1 < d2 ? d1 : d2;
                if (d3 < sd) sd = d3;
            }
            float cov_sym = clamp01(1.35f - sd + 0.5f);
            if (cov_sym > 0.0f) over_px(s, x, y, sym_col, cov_sym);
        }
    }
    return s;
}

static SDL_Surface *make_pill_glyph(const char *label, int min_w)
{
    int tw = font_width(g_font_small, label);
    int w = tw + 18;
    if (w < min_w) w = min_w;
    const int h = 28;
    const float rad = 7.0f;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!s) return NULL;
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
    float hw = w * 0.5f - rad - 0.5f;
    float hh = h * 0.5f - rad - 0.5f;
    float cx = w * 0.5f, cy = h * 0.5f;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float dx = fabsf((x + 0.5f) - cx) - hw;
            float dy = fabsf((y + 0.5f) - cy) - hh;
            float qx = dx > 0.0f ? dx : 0.0f;
            float qy = dy > 0.0f ? dy : 0.0f;
            float m = dx > dy ? dx : dy;
            float sdf = sqrtf(qx * qx + qy * qy) + (m < 0.0f ? m : 0.0f) - rad;
            float cov_bg = clamp01(-sdf + 0.5f);
            if (cov_bg <= 0.0f) { put_px(s, x, y, 0, 0); continue; }
            float cov_bd = clamp01(-sdf + 0.5f) * (1.0f - clamp01(-sdf - 1.3f + 0.5f));
            over_px(s, x, y, 0x202530, cov_bg);
            over_px(s, x, y, 0x4b556b, cov_bd);
        }
    }
    int ty = (h - font_line_height(g_font_small)) / 2 - 1;
    if (ty < 0) ty = 0;
    font_draw(g_font_small, s, (w - tw) / 2, ty, 0xd8dee9, label);
    return s;
}

static void init_pad_glyphs(void)
{
    s_glyphs[GLYPH_CROSS]    = make_face_glyph(GLYPH_CROSS);
    s_glyphs[GLYPH_CIRCLE]   = make_face_glyph(GLYPH_CIRCLE);
    s_glyphs[GLYPH_SQUARE]   = make_face_glyph(GLYPH_SQUARE);
    s_glyphs[GLYPH_TRIANGLE] = make_face_glyph(GLYPH_TRIANGLE);
    s_glyphs[GLYPH_L1]       = make_pill_glyph("L1", 38);
    s_glyphs[GLYPH_R1]       = make_pill_glyph("R1", 38);
    s_glyphs[GLYPH_L2]       = make_pill_glyph("L2", 38);
    s_glyphs[GLYPH_R2]       = make_pill_glyph("R2", 38);
    s_glyphs[GLYPH_OPTIONS]  = make_pill_glyph("OPTIONS", 98);
    s_glyphs[GLYPH_DPAD]     = make_pill_glyph("D-PAD", 74);
    s_glyphs[GLYPH_LR]       = make_pill_glyph("← →", 56);
    s_glyphs[GLYPH_UD]       = make_pill_glyph("↑ ↓", 52);
}

int ui_pad_icon(int x, int y, PadGlyph g)
{
    g = input_resolve_glyph(g, g_cfg.confirm_btn);
    if (g < 0 || g >= GLYPH_COUNT || !s_glyphs[g]) return 0;
    SDL_Surface *ic = s_glyphs[g];
    SDL_Rect dst = { x, y + (30 - ic->h) / 2, ic->w, ic->h };
    SDL_BlitSurface(ic, NULL, s_fb, &dst);
    return ic->w;
}

static uint32_t col(uint32_t rgb, int a)
{
    return SDL_MapRGBA(s_fb->format, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, a);
}

bool ui_init(SDL_Surface *fb)
{
    s_win = fb;
    s_fb = SDL_CreateRGBSurfaceWithFormat(0, fb->w, fb->h, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!s_fb) return false;
    /* под телевизор с дивана: мелкий шрифт не меньше 24 px */
    g_font       = font_open("/app0/assets/font.ttf", 28);
    g_font_big   = font_open("/app0/assets/font_bold.ttf", 44);
    g_font_small = font_open("/app0/assets/font.ttf", 24);
    log_printf("fonts %p %p %p", (void*)g_font, (void*)g_font_big, (void*)g_font_small);
    if (g_font && g_font_big && g_font_small) init_pad_glyphs();
    return g_font && g_font_big && g_font_small;
}

void ui_fill(SDL_Rect r, uint32_t rgb)
{
    SDL_FillRect(s_fb, &r, col(rgb, 255));
}

void ui_fill_a(SDL_Rect r, uint32_t rgb, int a)
{
    if (!s_fb || s_fb->format->BytesPerPixel != 4) { ui_fill(r, rgb); return; }
    const SDL_PixelFormat *f = s_fb->format;
    int sr = (rgb >> 16) & 0xff, sg = (rgb >> 8) & 0xff, sb = rgb & 0xff;
    for (int y = r.y; y < r.y + r.h; y++) {
        if (y < 0 || y >= s_fb->h) continue;
        uint32_t *p = (uint32_t *)((uint8_t *)s_fb->pixels + y * s_fb->pitch);
        for (int x = r.x; x < r.x + r.w; x++) {
            if (x < 0 || x >= s_fb->w) continue;
            uint32_t c = p[x];
            int dr = (int)((c & f->Rmask) >> f->Rshift);
            int dg = (int)((c & f->Gmask) >> f->Gshift);
            int db = (int)((c & f->Bmask) >> f->Bshift);
            int nr = (dr * (255 - a) + sr * a) / 255;
            int ng = (dg * (255 - a) + sg * a) / 255;
            int nb = (db * (255 - a) + sb * a) / 255;
            p[x] = (c & f->Amask) | ((uint32_t)nr << f->Rshift) | ((uint32_t)ng << f->Gshift) | ((uint32_t)nb << f->Bshift);
        }
    }
}

void ui_border(SDL_Rect r, uint32_t rgb)
{
    ui_fill((SDL_Rect){ r.x, r.y, r.w, 1 }, rgb);
    ui_fill((SDL_Rect){ r.x, r.y + r.h - 1, r.w, 1 }, rgb);
    ui_fill((SDL_Rect){ r.x, r.y, 1, r.h }, rgb);
    ui_fill((SDL_Rect){ r.x + r.w - 1, r.y, 1, r.h }, rgb);
}

void ui_text_f(Font *f, int x, int y, uint32_t rgb, const char *text)
{
    font_draw(f, s_fb, x, y, rgb, text);
}

void ui_text(int x, int y, uint32_t rgb, const char *text) { ui_text_f(g_font, x, y, rgb, text); }

void ui_textf(int x, int y, uint32_t rgb, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    ui_text(x, y, rgb, buf);
}

void ui_text_right(int right, int y, uint32_t rgb, const char *text)
{
    ui_text(right - font_width(g_font, text), y, rgb, text);
}

void ui_text_center(int cx, int y, uint32_t rgb, const char *text)
{
    ui_text(cx - font_width(g_font, text) / 2, y, rgb, text);
}

void ui_textf_center(int cx, int y, uint32_t rgb, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    ui_text_center(cx, y, rgb, buf);
}

/* Текст с переносом по словам, не больше max_lines строк. Рисует в кадр (s_fb). */
void ui_text_wrapped(Font *f, int x, int y, int max_w, int max_lines, uint32_t rgb, const char *text)
{
    font_draw_wrapped(f, s_fb, x, y, max_w, max_lines, rgb, text);
}

void ui_clip_text(int x, int y, int max_w, uint32_t rgb, const char *text)
{
    int w = font_width(g_font, text);
    if (w <= max_w) { ui_text(x, y, rgb, text); return; }
    /* обрезка по границам UTF-8 символов */
    char buf[256];
    size_t n = strlen(text);
    if (n > sizeof buf - 4) {
        n = sizeof buf - 4;
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) n--;
    }
    memcpy(buf, text, n);
    buf[n] = 0;
    while (n > 0 && font_width(g_font, buf) > max_w - 20) {
        n--;
        while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80) n--;
        buf[n] = 0;
    }
    memcpy(buf + n, "…", 4);
    ui_text(x, y, rgb, buf);
}

void ui_header(const char *title, const char *sub)
{
    SDL_Rect r = { SIDEBAR_W, 0, g_app.W - SIDEBAR_W, HEADER_H };
    ui_fill(r, COLOR_BG);
    int x = SIDEBAR_W + 40;
    ui_text_f(g_font_big, x, 26, COLOR_TEXT, title);
    if (sub) ui_text(x + font_width(g_font_big, title) + 24, 38, COLOR_DIM, sub);   /* подпись в строку с заголовком */
}

void ui_footer(const char *hint)
{
    SDL_Rect r = { SIDEBAR_W, g_app.H - FOOTER_H, g_app.W - SIDEBAR_W, FOOTER_H };
    ui_fill(r, COLOR_BG);
    if (hint && hint[0]) ui_text(SIDEBAR_W + 40, r.y + 18, 0xb4bccb, hint);   /* подсказки по кнопкам — крупно и светлее */
}

void ui_footer_hints(const UiHint *hints, int count)
{
    SDL_Rect r = { SIDEBAR_W, g_app.H - FOOTER_H, g_app.W - SIDEBAR_W, FOOTER_H };
    ui_fill(r, COLOR_BG);
    ui_fill((SDL_Rect){ r.x, r.y, r.w, 1 }, COLOR_LINE);
    int x = SIDEBAR_W + 40;
    int iy = r.y + (FOOTER_H - 30) / 2 - 2;
    int ty = r.y + (FOOTER_H - font_line_height(g_font_small)) / 2 - 2;
    for (int i = 0; i < count; i++) {
        if (!hints[i].label || !hints[i].label[0]) continue;
        if (hints[i].glyph != GLYPH_NONE) {
            x += ui_pad_icon(x, iy, hints[i].glyph);
            if (hints[i].glyph2 != GLYPH_NONE) {
                x += 4;
                x += ui_pad_icon(x, iy, hints[i].glyph2);
            }
            x += 10;
        }
        ui_text_f(g_font_small, x, ty, 0xc3cbd8, hints[i].label);
        x += font_width(g_font_small, hints[i].label) + 32;
        if (x > g_app.W - 60) break;
    }
}

void ui_sidebar_footer(void)
{
    static const UiHint H[] = {
        { GLYPH_UD,       GLYPH_NONE, "раздел" },
        { GLYPH_CONFIRM,  GLYPH_NONE, "открыть" },
        { GLYPH_TRIANGLE, GLYPH_NONE, "поиск" },
        { GLYPH_BACK,     GLYPH_NONE, "к экрану" },
    };
    ui_footer_hints(H, (int)(sizeof H / sizeof H[0]));
}

void ui_sidebar(void)
{
    ui_fill((SDL_Rect){ 0, 0, SIDEBAR_W, g_app.H }, COLOR_PANEL);
    ui_fill((SDL_Rect){ SIDEBAR_W - 1, 0, 1, g_app.H }, g_app.sidebar_focus ? COLOR_ACCENT : COLOR_LINE);

    ui_text_f(g_font_small, 34, 18, COLOR_DIM, "Panda");   /* Panda Project */
    ui_round((SDL_Rect){ 34, 64, 14, 14 }, 7, COLOR_ACCENT);
    ui_text_f(g_font_big, 58, 44, COLOR_TEXT, "PS4 Hub");

    int active_dl = 0;
    for (int i = 0; i < dl_count(); i++) {
        DlState st = dl_state(dl_get(i));
        if (st != DL_DONE && st != DL_ERROR) active_dl++;
    }
    int wish_n = wishlist_count();
    Screen cur = g_app.screen == SCREEN_ITEM ? g_app.item_from : g_app.screen;
    int y = 136;
    for (size_t i = 0; i < sizeof NAV / sizeof NAV[0]; i++) {
        bool is_cur = cur == NAV[i].s;
        bool is_foc = g_app.sidebar_focus && (int)i == g_app.sidebar_sel;
        SDL_Rect r = { 20, y, SIDEBAR_W - 40, 60 };
        if (is_foc) {
            ui_round_outline(r, 30, 3, COLOR_ACCENT, 0x202d46);
            ui_round((SDL_Rect){ r.x + 18, r.y + 24, 12, 12 }, 6, COLOR_ACCENT);
        } else if (is_cur) {
            ui_round(r, 30, COLOR_PANEL2);
            ui_round((SDL_Rect){ r.x + 18, r.y + 24, 12, 12 }, 6, g_app.sidebar_focus ? COLOR_DIM : COLOR_ACCENT);
        }

        int badge_n = 0;
        uint32_t badge_bg = COLOR_ACCENT;
        if (NAV[i].s == SCREEN_DOWNLOADS && active_dl) { badge_n = active_dl; badge_bg = COLOR_ACCENT; }
        else if (NAV[i].s == SCREEN_WISHLIST && wish_n) { badge_n = wish_n; badge_bg = COLOR_LIKE; }

        int max_text_w = r.w - 60;
        if (badge_n > 0) {
            char n[12];
            snprintf(n, sizeof n, "%d", badge_n);
            /* компактный кружок у правого края, цифра по центру; «Хочу поиграть» влезает целиком */
            int tw = font_width(g_font_small, n), bw = tw + 14 < 30 ? 30 : tw + 14;
            int bx = r.x + r.w - 10 - bw;
            /* по замеру с консоли: середина заглавных букв пункта — r.y + 25, цифра мелкого шрифта рисуется на 7 px ниже y */
            ui_round((SDL_Rect){ bx, r.y + 10, bw, 30 }, 15, badge_bg);
            ui_text_f(g_font_small, bx + (bw - tw) / 2, r.y + 14, 0xffffff, n);
            max_text_w = bx - 8 - (r.x + 44) + 20;   /* ui_clip_text сам отнимает 20 на «…» */
        } else if (is_foc) {
            ui_text_f(g_font_small, r.x + r.w - 26, r.y + 14, COLOR_ACCENT, "›");
        }
        uint32_t tc = is_foc ? 0xffffff : (is_cur ? (g_app.sidebar_focus ? 0xc3cbd8 : COLOR_TEXT) : COLOR_DIM);
        ui_clip_text(r.x + 44, r.y + 12, max_text_w > 40 ? max_text_w : 40, tc, NAV[i].name);
        y += 68;
    }

    SDL_Rect card = { 20, g_app.H - 236, SIDEBAR_W - 40, 206 };
    ui_round(card, 18, COLOR_PANEL2);
    ui_text_f(g_font_small, card.x + 22, card.y + 18, COLOR_DIM, "Свободно");
    if (g_app.free_bytes >= 0) ui_textf(card.x + 22, card.y + 50, COLOR_TEXT, "%.0f ГБ", (double)g_app.free_bytes / 1e9);
    else ui_text(card.x + 22, card.y + 50, COLOR_TEXT, "—");
    char fw[64];
    snprintf(fw, sizeof fw, "Прошивка %s", fw_str());
    ui_text_f(g_font_small, card.x + 22, card.y + 100, COLOR_DIM, fw);
    snprintf(fw, sizeof fw, "Panda Hub %s", APP_VERSION);
    ui_text_f(g_font_small, card.x + 22, card.y + 132, COLOR_DIM, fw);
    const char *gh = gh_version();
    snprintf(fw, sizeof fw, gh[0] ? "GoldHEN %s" : "GoldHEN не найден", gh);
    ui_text_f(g_font_small, card.x + 22, card.y + 164, COLOR_DIM, fw);
}

void ui_status_bar(void)
{
    if (!g_app.status[0]) return;
    if (SDL_GetTicks() > g_app.status_until) { g_app.status[0] = 0; return; }
    uint32_t c = g_app.status_is_error ? COLOR_ERR : COLOR_ACCENT;
    int maxw = g_app.W - SIDEBAR_W - 80, w = font_width(g_font, g_app.status) + 72;
    int extra = w > maxw ? font_line_height(g_font) : 0;   /* длинное — в две строки */
    if (w > maxw) w = maxw;
    SDL_Rect r = { g_app.W - 40 - w, g_app.H - FOOTER_H - 80 - extra, w, 56 + extra };
    ui_round(r, 28, COLOR_PANEL2);
    ui_round((SDL_Rect){ r.x + 22, r.y + 22, 12, 12 }, 6, c);
    ui_text_wrapped(g_font, r.x + 48, r.y + 14, w - 66, 2, COLOR_TEXT, g_app.status);
}

void ui_spinner(int cx, int cy, uint32_t rgb)
{
    /* три точки, которые по очереди загораются */
    int t = (int)(SDL_GetTicks() / 160) % 3;
    for (int i = 0; i < 3; i++)
        ui_round((SDL_Rect){ cx - 30 + i * 24, cy - 6, 12, 12 }, 6, i == t ? rgb : COLOR_LINE);
}

void ui_cover_placeholder(SDL_Rect r, const char *title)
{
    ui_fill(r, COLOR_PANEL2);
    ui_border(r, COLOR_LINE);
    ui_text_f(g_font_big, r.x + 14, r.y + 14, COLOR_LINE, "PS4");
}

/* ---- картинки ---- */

void ui_cache_path(const char *url, char *out, int sz)
{
    int n = snprintf(out, (size_t)sz, HUB_CACHE "/");
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    snprintf(out + n, (size_t)(sz - n), "%s", p);
    for (char *c = out + n; *c; c++) if (*c == '/' || *c == ':') *c = '_';
}

typedef struct ImgEntry {
    char *url;
    SDL_Surface *surf;
    void *pixels;      /* surface создан «From» — пиксели освобождаем сами */
    SDL_Surface *scaled[2];   /* уже масштабированные копии под рамки: сетка и карточка */
    int sw[2], sh[2], sr[2];
    uint32_t used;
    struct ImgEntry *next;
} ImgEntry;

static ImgEntry *s_images;

SDL_Surface *ui_image(const char *url)
{
    if (!url || !*url) return NULL;
    for (ImgEntry *e = s_images; e; e = e->next)
        if (!strcmp(e->url, url)) { e->used = SDL_GetTicks(); return e->surf; }

    char path[600];
    ui_cache_path(url, path, sizeof path);
    int w = 0, h = 0, comp = 0;
    unsigned char *rgba = stbi_load(path, &w, &h, &comp, 4);
    SDL_Surface *s = NULL;
    if (rgba && w > 0 && h > 0) {
        s = SDL_CreateRGBSurfaceWithFormatFrom(rgba, w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888);
    }
    if (!s) {
        stbi_image_free(rgba);
        FILE *f = fopen(path, "rb");
        if (!f) return NULL;          /* ещё качается — попробуем на следующем кадре */
        fclose(f);
        log_printf("img fail %s", path);   /* файл есть, но битый: запоминаем, чтобы не декодировать каждый кадр */
    } else log_printf("img ok %s %dx%d", path, w, h);

    ImgEntry *e = calloc(1, sizeof *e);
    e->url = strdup(url);
    e->surf = s;
    e->pixels = s ? rgba : NULL;
    e->used = SDL_GetTicks();
    e->next = s_images;
    s_images = e;

    int n = 0;
    for (ImgEntry *i = s_images; i; i = i->next) n++;
    if (n > 60) {
        /* выкинуть самый старый */
        ImgEntry **worst = &s_images;
        for (ImgEntry **i = &s_images; *i; i = &(*i)->next)
            if ((*i)->used < (*worst)->used) worst = i;
        ImgEntry *old = *worst;
        *worst = old->next;
        SDL_FreeSurface(old->surf);
        SDL_FreeSurface(old->scaled[0]);
        SDL_FreeSurface(old->scaled[1]);
        stbi_image_free(old->pixels);
        free(old->url);
        free(old);
    }
    return s;
}

static ImgEntry *img_entry(const char *url)
{
    if (!ui_image(url)) return NULL;
    for (ImgEntry *e = s_images; e; e = e->next) if (!strcmp(e->url, url)) return e;
    return NULL;
}

/* Маска скругления: пиксели за дугой в углах закрашиваем фоном. */
static void round_mask(SDL_Surface *s, int r, uint32_t bg)
{
    if (r <= 0) return;
    uint32_t c = SDL_MapRGB(s->format, (bg >> 16) & 0xff, (bg >> 8) & 0xff, bg & 0xff);
    for (int dy = 0; dy < r && dy < s->h; dy++) {
        float fy = r - dy - 0.5f;
        int inset = (int)(r - sqrtf((float)r * r - fy * fy) + 0.5f);
        uint32_t *top = (uint32_t *)((uint8_t *)s->pixels + dy * s->pitch);
        uint32_t *bot = (uint32_t *)((uint8_t *)s->pixels + (s->h - 1 - dy) * s->pitch);
        for (int x = 0; x < inset && x < s->w; x++) {
            top[x] = top[s->w - 1 - x] = c;
            bot[x] = bot[s->w - 1 - x] = c;
        }
    }
}

bool ui_cover(const char *url, SDL_Rect dst, int radius, uint32_t bg)
{
    ImgEntry *e = img_entry(url);
    if (!e || !e->surf) return false;
    int slot = -1;
    for (int i = 0; i < 2; i++) if (e->scaled[i] && e->sw[i] == dst.w && e->sh[i] == dst.h && e->sr[i] == radius) slot = i;
    if (slot < 0) {
        slot = e->scaled[0] ? 1 : 0;
        if (e->scaled[slot]) SDL_FreeSurface(e->scaled[slot]);
        SDL_Surface *src = e->surf;
        float src_ar = (float)src->w / src->h, dst_ar = (float)dst.w / dst.h;
        SDL_Rect clip = { 0, 0, src->w, src->h };
        if (src_ar > dst_ar) { clip.w = (int)(src->h * dst_ar); clip.x = (src->w - clip.w) / 2; }
        else { clip.h = (int)(src->w / dst_ar); clip.y = (src->h - clip.h) / 2; }
        SDL_Surface *sc = SDL_CreateRGBSurfaceWithFormat(0, dst.w, dst.h, 32, s_fb->format->format);
        if (!sc) return false;
        SDL_Rect full = { 0, 0, dst.w, dst.h };
        SDL_BlitScaled(src, &clip, sc, &full);
        round_mask(sc, radius, bg);
        e->scaled[slot] = sc; e->sw[slot] = dst.w; e->sh[slot] = dst.h; e->sr[slot] = radius;
    }
    SDL_BlitSurface(e->scaled[slot], NULL, s_fb, &dst);
    return true;
}

void ui_round(SDL_Rect r, int rad, uint32_t rgb)
{
    if (rad * 2 > r.h) rad = r.h / 2;
    if (rad * 2 > r.w) rad = r.w / 2;
    for (int dy = 0; dy < rad; dy++) {
        float fy = rad - dy - 0.5f;
        int inset = (int)(rad - sqrtf((float)rad * rad - fy * fy) + 0.5f);
        ui_fill((SDL_Rect){ r.x + inset, r.y + dy, r.w - 2 * inset, 1 }, rgb);
        ui_fill((SDL_Rect){ r.x + inset, r.y + r.h - 1 - dy, r.w - 2 * inset, 1 }, rgb);
    }
    ui_fill((SDL_Rect){ r.x, r.y + rad, r.w, r.h - 2 * rad }, rgb);
}

/* рамка-скругление толщиной t (рисуется как кольцо: внешний цвет и внутренний фон) */
void ui_round_outline(SDL_Rect r, int rad, int t, uint32_t rgb, uint32_t inner)
{
    ui_round(r, rad, rgb);
    ui_round((SDL_Rect){ r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t }, rad > t ? rad - t : 0, inner);
}

int ui_chip(int x, int y, const char *text, uint32_t bg, uint32_t fg)
{
    int w = font_width(g_font_small, text) + 28;
    ui_round((SDL_Rect){ x, y, w, 40 }, 20, bg);
    ui_text_f(g_font_small, x + 14, y + 6, fg, text);
    return w;
}

void ui_progress(SDL_Rect r, float frac, uint32_t fg, uint32_t bg)
{
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    ui_round(r, r.h / 2, bg);
    int w = (int)(r.w * frac);
    if (w >= r.h) ui_round((SDL_Rect){ r.x, r.y, w, r.h }, r.h / 2, fg);
    else if (w > 0) ui_round((SDL_Rect){ r.x, r.y, r.h, r.h }, r.h / 2, fg);
}

void ui_blit_scaled(SDL_Surface *src, SDL_Rect dst)
{
    if (!src) return;
    /* cover: обрезаем по центру под пропорции рамки */
    float src_ar = (float)src->w / src->h;
    float dst_ar = (float)dst.w / dst.h;
    SDL_Rect clip = { 0, 0, src->w, src->h };
    if (src_ar > dst_ar) {
        clip.w = (int)(src->h * dst_ar);
        clip.x = (src->w - clip.w) / 2;
    } else {
        clip.h = (int)(src->w / dst_ar);
        clip.y = (src->h - clip.h) / 2;
    }
    SDL_Rect tmp = { 0, 0, dst.w, dst.h };
    SDL_Surface *scaled = SDL_CreateRGBSurfaceWithFormat(0, dst.w, dst.h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!scaled) return;
    SDL_BlitScaled(src, &clip, scaled, &tmp);
    SDL_BlitSurface(scaled, NULL, s_fb, &dst);
    SDL_FreeSurface(scaled);
}

bool ui_save_bmp(const char *path)
{
    return s_fb && SDL_SaveBMP(s_fb, path) == 0;
}

void ui_draw(void)
{
    ui_fill((SDL_Rect){ 0, 0, g_app.W, g_app.H }, COLOR_BG);
    ui_draw_screen();
    if (!screens_fullscreen()) {
        if (g_app.sidebar_focus) ui_sidebar_footer();
        ui_sidebar();
    }
    ui_status_bar();
    SDL_BlitSurface(s_fb, NULL, s_win, NULL);
}
