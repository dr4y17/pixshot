#include "app.h"
#include "gfx.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define LW 128
#define LH 64
static uint8_t fb[LH][LW];
static float persist[LH][LW];
static uint8_t th[46][82]; static int thw, thh;

enum { SC_BOOT, SC_IDLE, SC_COUNT, SC_SHOT, SC_REC, SC_ENC, SC_ERR };

static void lp(int x, int y, int v) { if (x >= 0 && y >= 0 && x < LW && y < LH) fb[y][x] = (uint8_t)v; }
static void lfill(int x, int y, int w, int h, int v) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) lp(x + i, y + j, v); }
static void lrect(int x, int y, int w, int h) { lfill(x, y, w, 1, 1); lfill(x, y + h - 1, w, 1, 1); lfill(x, y, 1, h, 1); lfill(x + w - 1, y, 1, h, 1); }
static void lhdots(int x, int y, int w, int ph) { for (int i = 0; i < w; i++) if (((i + ph) % 4) < 2) lp(x + i, y, 1); }
static int lcd_v;
static void lfillc(int x, int y, int w, int h, uint32_t c) { (void)c; lfill(x, y, w, h, lcd_v); }
static int ltext(int x, int y, const wchar_t *s, int sc, int v) {
    lcd_v = v;
    for (; *s; s++) x += font_char(x, y, *s, sc, 0, 1, lfillc);
    return x;
}
static int ltw(const wchar_t *s, int sc) { return g_textw(s, sc); }
static void ltextc(int cx, int y, const wchar_t *s, int sc) { ltext(cx - ltw(s, sc) / 2, y, s, sc, 1); }
static double sat(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

void lcd_set_thumb(const uint32_t *px, int w, int h, int stride) {
    int bw = 80, bh = 44;
    double s = fmin((double)bw / w, (double)bh / h);
    thw = (int)(w * s); thh = (int)(h * s);
    if (thw < 4) thw = 4; if (thh < 4) thh = 4;
    if (thw > 80) thw = 80; if (thh > 44) thh = 44;
    for (int y = 0; y < thh; y++) for (int x = 0; x < thw; x++) {
        int x0 = x * w / thw, x1 = (x + 1) * w / thw, y0 = y * h / thh, y1 = (y + 1) * h / thh;
        if (x1 <= x0) x1 = x0 + 1; if (y1 <= y0) y1 = y0 + 1;
        int sx = (x1 - x0 + 3) / 4, sy = (y1 - y0 + 3) / 4;
        long sum = 0, n = 0;
        for (int j = y0; j < y1; j += sy) for (int i = x0; i < x1; i += sx) {
            uint32_t c = px[(size_t)j * stride + i];
            sum += ((c >> 16) & 255) * 3 + ((c >> 8) & 255) * 6 + (c & 255); n++;
        }
        th[y][x] = (uint8_t)(sum / (n * 10));
    }
}

static void camera(int x, int y, double t, int mood, int legs) {
    int w = 30, h = 20;
    lfill(x + 3, y - 4, 9, 4, 0); lrect(x + 3, y - 4, 9, 5);
    lfill(x, y, w, h, 0); lrect(x, y, w, h);
    lfill(x + 23, y + 3, 4, 2, 1);
    int cx = x + 15, cy = y + 10;
    for (int a = 0; a < 40; a++) { double an = a * 6.2832 / 40; lp(cx + (int)lround(cos(an) * 7), cy + (int)lround(sin(an) * 7), 1); }
    int blink = fmod(t, 3.7) > 3.55;
    if (mood == 1) { for (int k = -3; k <= 3; k++) lp(cx + k, cy - 1 + abs(k) / 2 * -1 + 1, 1); lp(cx - 4, cy + 1, 1); lp(cx + 4, cy + 1, 1); }
    else if (mood == 2) { for (int k = -2; k <= 2; k++) { lp(cx + k, cy + k, 1); lp(cx + k, cy - k, 1); } }
    else if (mood == 3) { lfill(cx - 3, cy, 7, 1, 1); }
    else if (blink) lfill(cx - 4, cy, 9, 1, 1);
    else {
        double ang = t * 0.9;
        int px = (int)lround(cos(ang) * 2.4 * (mood == 4 ? 0 : 1)), py = (int)lround(sin(ang * 1.3) * 1.6 * (mood == 4 ? 0 : 1));
        int r = mood == 4 ? 4 : 3;
        for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) if (i * i + j * j <= r * r) lp(cx + px + i, cy + py + j, 1);
        lp(cx + px - 1, cy + py - 1, 0);
    }
    if (legs) {
        int a = (int)(t * 6) & 1, l2 = legs == 2;
        lfill(x + 8, y + h, 1, 3 - (l2 && a), 1); lfill(x + 7, y + h + 3 - (l2 && a), 2, 1, 1);
        lfill(x + 21, y + h, 1, 3 - (l2 && !a), 1); lfill(x + 21, y + h + 3 - (l2 && !a), 2, 1, 1);
    }
}

static void topbar(double t, int rec) {
    ltext(2, 1, APP_NAME, 1, 1);
    lfill(0, 9, LW, 1, 1);
    if (rec) { if (((int)(t * 2.5)) & 1) { lfill(LW - 25, 2, 5, 5, 1); lp(LW - 25, 2, 0); lp(LW - 21, 2, 0); lp(LW - 25, 6, 0); lp(LW - 21, 6, 0); } ltext(LW - 18, 1, L"REC", 1, 1); }
    else { wchar_t n[8]; swprintf(n, 8, L"%d", A.nhist); ltext(LW - 2 - ltw(n, 1), 1, n, 1, 1); lrect(LW - 14 - ltw(n, 1), 2, 9, 6); lfill(LW - 11 - ltw(n, 1), 1, 3, 1, 1); }
}
static void marquee(int y, const wchar_t *s, double t) {
    int w = ltw(s, 1);
    if (w <= LW - 4) { ltextc(LW / 2, y, s, 1); return; }
    int off = (int)(t * 24) % (w + 40);
    ltext(2 - off, y, s, 1, 1);
    ltext(2 - off + w + 40, y, s, 1, 1);
}

static int scene(double t, double since) {
    if (since < 1.2) return SC_BOOT;
    if (A.rec == REC_ON) return SC_REC;
    if (A.rec == REC_ENC) return SC_ENC;
    if (A.cdEnd > t) return SC_COUNT;
    if (A.statusKind == ST_ERR && t - A.statusT < 4) return SC_ERR;
    if (A.lastOk && t - A.lastT < 6) return SC_SHOT;
    return SC_IDLE;
}

void lcd_render(double t, double since, double dt) {
    memset(fb, 0, sizeof fb);
    int sc = scene(t, since);
    wchar_t buf[96];
    switch (sc) {
    case SC_BOOT: {
        double p = since / 1.2;
        int rows = (int)(sat(p * 1.6) * LH);
        for (int y = 0; y < rows; y++) if ((y & 1) == 0) lhdots(0, y, LW, y);
        if (p > 0.45) {
            int n = (int)((p - 0.45) / 0.55 * 12);
            wchar_t s[16]; wcsncpy(s, APP_NAME, 15); s[n < 15 ? n : 15] = 0;
            lfill(20, 22, 88, 20, 0); lrect(20, 22, 88, 20);
            ltextc(LW / 2, 29, s, 1);
        }
        break;
    }
    case SC_IDLE: {
        topbar(t, 0);
        int bob = (int)lround(sin(t * 2.4) * 1.5);
        camera(6, 19 + bob, t, 0, 1);
        ltext(44, 17, T(S_LCD_READY), 1, 1);
        ltext(44, 29, hotkey_name(A.hotkey, CAP_REGION), 1, 1);
        if (((int)(t * 1.6)) & 1) lfill(44 + ltw(hotkey_name(A.hotkey, CAP_REGION), 1) + 2, 29, 4, 7, 1);
        lfill(0, 46, LW, 1, 1);
        swprintf(buf, 96, L"%ls: %ls   %ls: %ls   %ls: %ls", T(S_REGION), hotkey_name(A.hotkey, CAP_REGION), T(S_FULL), hotkey_name(A.hotkey, CAP_FULL), T(S_GIF), hotkey_name(A.hotkey, CAP_GIF));
        marquee(51, buf, t);
        break;
    }
    case SC_COUNT: {
        topbar(t, 0);
        int n = (int)ceil(A.cdEnd - t);
        double fr = fmod(A.cdEnd - t, 1.0);
        camera(6, 21, t, 4, 0);
        swprintf(buf, 96, L"%d", n);
        int s = fr > 0.75 ? 5 : 4;
        ltext(76 - ltw(buf, s) / 2, 32 - s * 7 / 2, buf, s, 1);
        for (int a = 0; a < 24; a++) if (a < (int)(fr * 24)) { double an = a * 6.2832 / 24 - 1.57; lp(78 + (int)lround(cos(an) * 22), 32 + (int)lround(sin(an) * 20), 1); }
        break;
    }
    case SC_SHOT: {
        double since2 = t - A.lastT;
        if (since2 < 0.12) { lfill(0, 0, LW, LH, 1); break; }
        ltext(2, 1, T(A.lastAct == 1 ? S_LCD_COPIED : S_LCD_SAVED), 1, 1);
        lfill(0, 9, LW, 1, 1);
        int ox = 2 + (80 - thw) / 2, oy = 12 + (46 - thh) / 2;
        static const int bay[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        double rv = sat((since2 - 0.12) / 0.5);
        for (int y = 0; y < thh; y++) for (int x = 0; x < thw; x++) {
            if (y > thh * rv) break;
            int v = th[y][x] * 17 / 256;
            lp(ox + x, oy + y, v > bay[y & 3][x & 3] ? 1 : 0);
        }
        lrect(ox - 1, oy - 1, thw + 2, thh + 2);
        int rx = 88;
        lfill(rx, 22, 40, 1, 1);
        swprintf(buf, 96, L"%d", A.lastW); ltext(rx, 26, buf, 1, 1);
        swprintf(buf, 96, L"X%d", A.lastH); ltext(rx, 35, buf, 1, 1);
        if (((int)(t * 3)) & 1) { lp(rx + 34, 47, 1); lp(rx + 35, 48, 1); lp(rx + 36, 47, 1); lp(rx + 37, 46, 1); lp(rx + 38, 45, 1); }
        else { lfill(rx + 33, 44, 7, 1, 1); lfill(rx + 33, 50, 7, 1, 1); }
        break;
    }
    case SC_REC: {
        topbar(t, 1);
        camera(6, 19, t, 4, 0);
        double el = t - A.recT0;
        swprintf(buf, 96, L"%d:%02d", (int)el / 60, (int)el % 60);
        ltext(44, 16, buf, 2, 1);
        swprintf(buf, 96, L"%d FR", A.recFrames);
        ltext(44, 34, buf, 1, 1);
        lfill(0, 46, LW, 1, 1);
        swprintf(buf, 96, L"%d X %d   %ls: %ls", A.recW, A.recH, T(S_REC_STOP), hotkey_name(A.hotkey, CAP_GIF));
        marquee(51, buf, t);
        break;
    }
    case SC_ENC: {
        topbar(t, 0);
        camera(6, 19, t, 3, 2);
        ltext(44, 14, T(S_LCD_ENC), 1, 1);
        double p = A.encTotal ? (double)A.encDone / A.encTotal : 0;
        lrect(44, 28, 78, 9); lfill(46, 30, (int)(74 * sat(p)), 5, 1);
        swprintf(buf, 96, L"%d%%", (int)(p * 100));
        ltext(44, 40, buf, 1, 1);
        break;
    }
    case SC_ERR: {
        topbar(t, 0);
        int sh = ((int)(t * 20) & 1);
        camera(8 + sh, 19, t, 2, 1);
        ltext(46, 18, T(S_LCD_ERR), 1, 1);
        lfill(0, 47, LW, 1, 1);
        marquee(52, A.status, t);
        break;
    }
    }
    float up = (float)(dt * 30), dn = (float)(dt * 22);
    if (up > 1) up = 1;
    if (dn > 1) dn = 1;
    for (int y = 0; y < LH; y++) for (int x = 0; x < LW; x++) {
        float v = persist[y][x], tg = fb[y][x] ? 1.f : 0.f;
        v += (tg - v) * (tg > v ? up : dn);
        persist[y][x] = v;
    }
}

void lcd_blit(int x0, int y0, int sc, uint32_t bg, uint32_t fg) {
    for (int y = 0; y < LH; y++) for (int x = 0; x < LW; x++) {
        int a = (int)(persist[y][x] * 256);
        uint32_t c = mixc(bg, fg, a);
        g_fill(x0 + x * sc, y0 + y * sc, sc, sc, c);
        if (sc > 1 && a < 128) g_px(x0 + x * sc + sc - 1, y0 + y * sc + sc - 1, mixc(bg, 0x000000, 20));
    }
}

void make_thumb(const uint32_t *px, int w, int h, int stride, uint32_t *out) {
    for (int i = 0; i < TH_W * TH_H; i++) out[i] = 0x140A03;
    if (w <= 0 || h <= 0) return;
    double s = fmin((double)TH_W / w, (double)TH_H / h);
    int tw = (int)lround(w * s), tt = (int)lround(h * s);
    if (tw < 1) tw = 1; if (tt < 1) tt = 1;
    int ox = (TH_W - tw) / 2, oy = (TH_H - tt) / 2;
    for (int y = 0; y < tt; y++) for (int x = 0; x < tw; x++) {
        int x0 = x * w / tw, x1 = (x + 1) * w / tw, y0 = y * h / tt, y1 = (y + 1) * h / tt;
        if (x1 <= x0) x1 = x0 + 1; if (y1 <= y0) y1 = y0 + 1;
        int sx = (x1 - x0 + 5) / 6, sy = (y1 - y0 + 5) / 6;
        uint32_t r = 0, g = 0, b = 0, n = 0;
        for (int j = y0; j < y1; j += sy) for (int i = x0; i < x1; i += sx) { uint32_t c = px[(size_t)j * stride + i]; r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; n++; }
        out[(oy + y) * TH_W + ox + x] = (r / n) << 16 | (g / n) << 8 | (b / n);
    }
}
