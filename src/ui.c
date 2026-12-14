#include "app.h"
#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

App A;

void lcd_render(double t, double since, double dt);
void lcd_blit(int x0, int y0, int sc, uint32_t bg, uint32_t fg);

#define C_BG     0x000000
#define C_PANEL  0x0B0603
#define C_GRID   0x1D0F05
#define C_OR     0xFF8A1E
#define C_ORL    0xFFB060
#define C_ORD    0xA0561A
#define C_ORDD   0x4A2608
#define C_BAR    0x3A1C05
#define C_GRN    0x4BE65A
#define C_GRNL   0x8CFF96
#define C_GRND   0x0E3A14
#define C_RED    0xFF4B3A
#define C_REDD   0x3A0B07
#define C_YEL    0xFFD23A
#define C_LCDBG  0xFF8A1E
#define C_LCDFG  0x1E0E02
#define C_BOX    0x0D0703

enum {
    ID_NONE, ID_MIN, ID_CLOSE, ID_TAB0, ID_TAB1, ID_TAB2, ID_SHOOT, ID_LINK_DIR, ID_LINK_GIF, ID_LOGS, ID_LOG_OPEN, ID_LOGAREA,
    ID_MODE0, ID_MODE1, ID_MODE2, ID_DELAY0, ID_DELAY1, ID_DELAY2, ID_DELAY3,
    ID_OPT_SOUND, ID_OPT_COPY, ID_OPT_SAVE, ID_OPT_CURSOR, ID_OPT_TRAY, ID_OPT_AUTO, ID_HOTKEY, ID_HK_ADD,
    ID_LANG_RU, ID_LANG_EN, ID_LANG_ZH, ID_DIR_CHANGE, ID_DIR_OPEN,
    ID_H_OPEN, ID_H_COPY, ID_H_DIR, ID_HGRID,
    ID_TH0, ID_MAX = ID_TH0 + 6
};

typedef struct { int x, y, w, h, id; } Hit;
static Hit hits[160]; static int nhits;
static float hv[ID_MAX];
static int hoverId, pressId, mx = -1, my = -1;

static int tab, histScroll, histSel = -1, logScroll, logsOpen;
static double bootT0 = -1, now, shakeT = -10, logsA, recA;

typedef struct { float x, y, vx, vy, life; uint32_t c; int s; } Part;
static Part parts[160]; static int nparts;

static double clampd(double v, double a, double b) { return v < a ? a : v > b ? b : v; }
static double eoc(double t) { t = clampd(t, 0, 1); t = 1 - t; return 1 - t * t * t; }
static double approach(double v, double tg, double rate, double dt) { double k = 1 - exp(-rate * dt); return v + (tg - v) * k; }

static void hit(int x, int y, int w, int h, int id) {
    if (nhits < 160) { hits[nhits].x = x + G.ox; hits[nhits].y = y + G.oy; hits[nhits].w = w; hits[nhits].h = h; hits[nhits].id = id; nhits++; }
}
int ui_hit(int x, int y) {
    for (int i = nhits - 1; i >= 0; i--)
        if (x >= hits[i].x && y >= hits[i].y && x < hits[i].x + hits[i].w && y < hits[i].y + hits[i].h) return hits[i].id;
    return 0;
}
static float H(int id) { return id >= 0 && id < ID_MAX ? hv[id] : 0; }

static void fmt_size(wchar_t *o, int n, uint64_t b) {
    double v = (double)b;
    if (b >= (1ull << 40)) swprintf(o, n, L"%.2f TB", v / (1ull << 40));
    else if (b >= (1ull << 30)) swprintf(o, n, L"%.1f GB", v / (1ull << 30));
    else if (b >= (1ull << 20)) swprintf(o, n, L"%.1f MB", v / (1ull << 20));
    else if (b >= 1024) swprintf(o, n, L"%.0f KB", v / 1024);
    else swprintf(o, n, L"%llu B", (unsigned long long)b);
}
static void ellipsize(wchar_t *o, const wchar_t *s, int maxc) {
    int n = (int)wcslen(s);
    if (n <= maxc) { wcscpy(o, s); return; }
    int a = (maxc - 1) * 2 / 3, b = maxc - 1 - a;
    wmemcpy(o, s, a); o[a] = 0x2026; wmemcpy(o + a + 1, s + n - b, b); o[maxc] = 0;
}

static void underline_text(int x, int y, const wchar_t *s, int sc, uint32_t c) {
    g_text(x, y, s, sc, c);
    g_hdash(x, y + 8 * sc + 1, g_textw(s, sc), sc > 1 ? 2 : 1, 1000, 0, 0, c);
}

static uint32_t *bgcache; static int bgw, bgh;
static void build_bg(int w, int h) {
    free(bgcache); bgcache = malloc(sizeof(uint32_t) * w * h); bgw = w; bgh = h;
    double cx = w * 0.55, cy = h * 0.45;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        double d = sqrt((x - cx) * (x - cx) / (w * w * 0.36) + (y - cy) * (y - cy) / (h * h * 0.5));
        int glow = (int)(clampd(1 - d, 0, 1) * 34);
        uint32_t c = mixc(C_PANEL, 0x2A1406, glow * 4);
        if ((x % 22) == 11 || (y % 22) == 11) c = mixc(c, C_GRID + 0x080400, 150 + glow);
        bgcache[y * w + x] = c;
    }
}
static void draw_bg(int x, int y, int w, int h) {
    if (!bgcache || bgw != w || bgh != h) build_bg(w, h);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) g_px(x + i, y + j, bgcache[j * w + i]);
}

static void checkbox(int x, int y, int on, const wchar_t *txt, int id) {
    float hvv = H(id);
    uint32_t c = mixc(C_OR, C_ORL, (int)(hvv * 256));
    g_rect(x, y, 16, 16, 2, c);
    if (on) g_fill(x + 4, y + 4, 8, 8, C_GRN);
    g_text(x + 26, y + 1, txt, 2, on ? c : mixc(C_ORD, C_OR, (int)(hvv * 256)));
    hit(x - 4, y - 4, 26 + g_textw(txt, 2) + 8, 24, id);
}
static void segment(int x, int y, const wchar_t **items, int n, int sel, int id0) {
    for (int i = 0; i < n; i++) {
        int w = g_textw(items[i], 2) + 16;
        int on = i == sel; float hvv = H(id0 + i);
        if (on) g_fill(x, y - 4, w, 22, C_OR);
        else g_rect(x, y - 4, w, 22, 2, mixc(C_ORDD, C_ORD, (int)(hvv * 256)));
        g_text(x + 8, y, items[i], 2, on ? C_BG : mixc(C_ORD, C_OR, (int)(hvv * 256)));
        hit(x, y - 4, w, 22, id0 + i);
        x += w + 6;
    }
}
static void link(int x, int y, const wchar_t *s, int sc, uint32_t c, uint32_t ch, int id) {
    underline_text(x, y, s, sc, mixc(c, ch, (int)(H(id) * 256)));
    hit(x - 4, y - 4, g_textw(s, sc) + 8, 8 * sc + 8, id);
}


static void burst(int x, int y, int n) {
    static const uint32_t cols[] = {C_OR, C_ORL, C_GRN, C_GRNL, 0xFFFFFF, C_YEL};
    for (int i = 0; i < n && nparts < 160; i++) {
        Part *p = &parts[nparts++];
        double a = (rand() % 1000) / 1000.0 * 6.2832, s = 120 + rand() % 360;
        p->x = (float)x; p->y = (float)y; p->vx = (float)(cos(a) * s); p->vy = (float)(sin(a) * s - 220);
        p->life = 1.4f + (rand() % 100) / 100.0f; p->c = cols[rand() % 6]; p->s = 2 + (rand() % 3) * 2;
    }
}



static const int DELAYS[4] = {0, 3, 5, 10};

static void thumb(int x, int y, const Shot *s, int sel, float hvv) {
    if (s->thumbOk) for (int j = 0; j < TH_H; j++) for (int i = 0; i < TH_W; i++) g_px(x + i, y + j, s->thumb[j * TH_W + i]);
    else { g_fill(x, y, TH_W, TH_H, 0x1A0D04); g_icon(x + TH_W / 2 - 9, y + TH_H / 2 - 7, s->kind == K_GIF ? &IC_REC : &IC_FILE, 2, C_ORD); }
    if (s->kind == K_GIF) { g_fill(x + TH_W - 26, y + 3, 23, 11, C_RED); g_text(x + TH_W - 24, y + 5, L"GIF", 1, C_BG); }
    uint32_t c = sel ? C_GRN : mixc(C_ORD, C_ORL, (int)(hvv * 256));
    g_rect(x - 2, y - 2, TH_W + 4, TH_H + 4, 2, c);
}

static void cap_tab(int x0, int by, int bw, int bh, double t) {
    static const int lbl[3] = {S_REGION, S_FULL, S_GIF};
    const Icon *ic[3] = {&IC_CROP, &IC_SCREEN, &IC_REC};
    for (int i = 0; i < 3; i++) {
        int x = x0 + 14, y = by + 14 + i * 50, w = bw - 28, h = 42, id = ID_MODE0 + i;
        float hvv = H(id);
        int press = pressId == id && hoverId == id;
        int rec = i == 2 && A.rec == REC_ON;
        uint32_t fg = rec ? C_RED : i == 2 ? mixc(C_OR, C_RED, 90) : C_OR;
        y += press;
        g_fillch(x, y, w, h, 4, mixc(C_BOX, rec ? C_REDD : C_ORDD, (int)(hvv * 200) + (rec ? 120 : 0)));
        g_framech(x, y, w, h, 2, 4, mixc(fg, 0xFFFFFF, (int)(hvv * 60)));
        int iw = ic[i]->w * 2;
        uint32_t icc = rec && ((int)(t * 3) & 1) ? C_REDD : fg;
        g_icon(x + 12 + (22 - iw) / 2, y + (h - ic[i]->h * 2) / 2, ic[i], 2, icc);
        const wchar_t *s = rec ? T(S_STOP_REC) : T(lbl[i]);
        g_text(x + 44, y + 14, s, 2, fg);
        g_textr(x + w - 10, y + 17, hotkey_name(A.hotkey, i), 1, A.hotkeyOk ? C_ORD : C_RED);
        hit(x, y - press, w, h, id);
    }
    int y = by + bh - 34;
    g_hdash(x0 + 14, y - 8, bw - 28, 2, 2, 4, 0, C_ORDD);
    g_text(x0 + 18, y + 6, T(S_DELAY), 1, C_ORD);
    int sx = x0 + 18 + g_textw(T(S_DELAY), 1) + 12;
    for (int i = 0; i < 4; i++) {
        wchar_t s[16]; if (DELAYS[i]) swprintf(s, 16, L"%d%ls", DELAYS[i], T(S_SEC)); else wcscpy(s, T(S_OFF));
        int w = g_textw(s, 2) + 14, on = A.delay == DELAYS[i], id = ID_DELAY0 + i;
        float hvv = H(id);
        if (on) g_fill(sx, y, w, 22, C_OR); else g_rect(sx, y, w, 22, 2, mixc(C_ORDD, C_ORD, (int)(hvv * 256)));
        g_text(sx + 7, y + 4, s, 2, on ? C_BG : mixc(C_ORD, C_OR, (int)(hvv * 256)));
        hit(sx, y, w, 22, id);
        sx += w + 5;
    }
}

static void hist_tab(int x0, int by, int bw, int bh, double t) {
    if (!A.nhist) {
        g_icon(x0 + bw / 2 - 22, by + 60 + (int)lround(sin(t * 2) * 3), &IC_CAM, 4, C_ORDD);
        g_textc(x0 + bw / 2, by + 120, T(S_HIST_EMPTY), 2, C_ORD);
        return;
    }
    int rows = (A.nhist + 2) / 3;
    if (histScroll > rows - 2) histScroll = rows - 2;
    if (histScroll < 0) histScroll = 0;
    hit(x0 + 4, by + 4, bw - 8, 160, ID_HGRID);
    for (int k = 0; k < 6; k++) {
        int i = histScroll * 3 + k;
        if (i >= A.nhist) break;
        int cx = x0 + 17 + (k % 3) * (TH_W + 7), cy = by + 14 + (k / 3) * (TH_H + 18);
        thumb(cx, cy, &A.hist[i], i == histSel, H(ID_TH0 + k));
        wchar_t s[32]; swprintf(s, 32, L"%dX%d", A.hist[i].w, A.hist[i].h);
        g_textc(cx + TH_W / 2, cy + TH_H + 5, s, 1, i == histSel ? C_GRN : C_ORD);
        hit(cx - 2, cy - 2, TH_W + 4, TH_H + 14, ID_TH0 + k);
    }
    if (rows > 2) {
        int lh = 150, th = lh * 2 / rows, ty = by + 12 + (lh - th) * histScroll / (rows - 2);
        g_fill(x0 + bw - 6, by + 12, 2, lh, C_ORDD); g_fill(x0 + bw - 6, ty, 2, th, C_OR);
    }
    int fy = by + bh - 38;
    g_hdash(x0 + 14, fy, bw - 28, 2, 2, 4, 0, C_ORDD);
    if (histSel >= 0 && histSel < A.nhist) {
        Shot *s = &A.hist[histSel];
        wchar_t e[40], sz[24]; ellipsize(e, s->name, 26);
        g_text(x0 + 16, fy + 8, e, 1, C_ORL);
        fmt_size(sz, 24, s->bytes);
        g_textr(x0 + bw - 14, fy + 8, sz, 1, C_ORD);
        int lx = x0 + 16;
        const wchar_t *l1 = T(S_OPT_OPEN), *l2 = T(S_ACT_COPY), *l3 = T(S_OPEN_FOLDER);
        link(lx, fy + 22, l1, 1, C_GRN, C_GRNL, ID_H_OPEN); lx += g_textw(l1, 1) + 16;
        if (s->kind == K_PNG) { link(lx, fy + 22, l2, 1, C_OR, C_ORL, ID_H_COPY); lx += g_textw(l2, 1) + 16; }
        link(lx, fy + 22, l3, 1, C_OR, C_ORL, ID_H_DIR);
    } else {
        wchar_t s[64]; swprintf(s, 64, L"%d", A.nhist);
        g_text(x0 + 16, fy + 14, s, 1, C_ORD);
        link(x0 + bw - 16 - g_textw(T(S_OPEN_FOLDER), 1), fy + 14, T(S_OPEN_FOLDER), 1, C_OR, C_ORL, ID_H_DIR);
    }
}

static void opt_tab(int x0, int by, int bw, int bh) {
    int y = by + 12;
    wchar_t e[40];
    g_textr(x0 + 92, y, T(S_OPT_DIR), 2, C_ORD); ellipsize(e, A.saveDir, 17); g_text(x0 + 104, y, e, 2, C_OR); y += 20;
    link(x0 + 104, y, T(S_OPT_CHANGE), 1, C_GRN, C_GRNL, ID_DIR_CHANGE);
    link(x0 + 104 + g_textw(T(S_OPT_CHANGE), 1) + 18, y, T(S_OPT_OPEN), 1, C_OR, C_ORL, ID_DIR_OPEN);
    y += 20;
    g_textr(x0 + 92, y + 4, T(S_OPT_HOTKEY), 2, C_ORD);
    {
        int rec = A.hkRec;
        const wchar_t *hk = rec ? T(S_HK_PRESS) : hotkey_name(A.hotkey, CAP_REGION);
        int maxw = bw - 104 - 14, sc = g_textw(hk, 2) + 58 <= maxw ? 2 : 1;
        int w = g_textw(hk, sc) + 58, id = ID_HOTKEY; float hvv = H(id), hp = H(ID_HK_ADD);
        uint32_t bc = rec ? (((int)(now * 3)) & 1 ? C_YEL : C_ORD) : A.hotkeyOk ? C_OR : C_RED;
        int bx = x0 + 104;
        g_fill(bx, y, w, 22, mixc(C_BOX, C_ORDD, (int)((rec ? 0 : hvv) * 220)));
        g_rect(bx, y, w, 22, 2, bc);
        g_text(bx + 8, y + (sc == 2 ? 4 : 8), hk, sc, rec ? C_YEL : A.hotkeyOk ? C_OR : C_RED);
        int px = bx + w - 42;
        g_fill(px, y + 2, 20, 18, mixc(rec ? 0x2A2206 : C_BOX, C_ORDD, (int)(hp * 256)));
        g_vdash(px, y + 4, 14, 1, 1000, 0, 0, C_ORDD);
        g_icon(px + 6, y + 7, &IC_PLUS, 1, rec ? C_YEL : mixc(C_ORD, C_GRNL, (int)(hp * 256)));
        g_vdash(px + 20, y + 4, 14, 1, 1000, 0, 0, C_ORDD);
        g_icon(bx + w - 14, y + 7, &IC_ARROWR, 1, mixc(C_ORD, C_ORL, (int)(hvv * 256)));
        hit(bx, y, w - 42, 22, id);
        hit(bx + w - 22, y, 22, 22, id);
        hit(px, y, 20, 22, ID_HK_ADD);
    }
    y += 28;
    g_textr(x0 + 92, y + 1, T(S_OPT_AFTER), 2, C_ORD);
    checkbox(x0 + 104, y, A.copyAfter, T(S_OPT_COPY), ID_OPT_COPY);
    checkbox(x0 + 104 + 26 + g_textw(T(S_OPT_COPY), 2) + 14, y, A.saveAfter, T(S_OPT_SAVE), ID_OPT_SAVE);
    y += 24;
    g_hdash(x0 + 14, y, bw - 28, 2, 2, 4, 0, C_ORDD); y += 8;
    checkbox(x0 + 18, y, A.toTray, T(S_OPT_TRAY), ID_OPT_TRAY); y += 23;
    checkbox(x0 + 18, y, A.autostart, T(S_OPT_AUTO), ID_OPT_AUTO); y += 23;
    checkbox(x0 + 18, y, A.sound, T(S_OPT_SOUND), ID_OPT_SOUND);
    checkbox(x0 + 18 + 26 + g_textw(T(S_OPT_SOUND), 2) + 22, y, A.cursor, T(S_OPT_CURSOR), ID_OPT_CURSOR); y += 27;
    g_text(x0 + 18, y, T(S_OPT_LANG), 2, C_ORD);
    const wchar_t *lg[3] = {L"RU", L"EN", L"中文"};
    segment(x0 + 140, y, lg, 3, A.lang, ID_LANG_RU);
    (void)bh;
}

static void left_panel(int x0, int y0, double t) {
    const Icon *ics[3] = {&IC_CAM, &IC_CLOCK, &IC_GEAR};
    for (int i = 0; i < 3; i++) {
        int tx = x0 + i * 46, on = tab == i, id = ID_TAB0 + i;
        float hvv = H(id);
        int ix = tx + 23 - ics[i]->w, iy = y0 + 18 - ics[i]->h;
        if (on) { g_fill(tx, y0, 46, 36, C_OR); g_icon(ix, iy, ics[i], 2, C_BG); }
        else {
            g_rect(tx, y0, 46, 36, 2, C_OR);
            if (hvv > 0) { int a = G.a; G.a = (int)(a * hvv); g_fill(tx + 2, y0 + 2, 42, 32, C_ORDD); G.a = a; }
            g_icon(ix, iy, ics[i], 2, C_OR);
        }
        hit(tx, y0, 46, 36, id);
    }
    static const int tl[3] = {S_TAB_CAP, S_TAB_HIST, S_TAB_OPT};
    g_text(x0 + 148, y0 + 22, T(tl[tab]), 1, C_ORD);
    if (tab == 1 && A.nhist) {
        wchar_t s[16]; swprintf(s, 16, L"%d", A.nhist);
        int lx = x0 + 148 + g_textw(T(tl[tab]), 1) + 8;
        g_fill(lx, y0 + 19, g_textw(s, 1) + 8, 11, C_OR);
        g_text(lx + 4, y0 + 21, s, 1, C_BG);
    }
    int by = y0 + 34, bw = 330, bh = 218;
    g_rect(x0, by, bw, bh, 2, C_OR);
    if (tab == 0) cap_tab(x0, by, bw, bh, t);
    else if (tab == 1) hist_tab(x0, by, bw, bh, t);
    else opt_tab(x0, by, bw, bh);
}

static void device(int cx, int y, double t, uint32_t col) {
    int bw = 322, bh = 176;
    int x = cx - bw / 2;
    g_fill(x + 34, y - 8, 56, 10, C_PANEL);
    g_rect(x + 34, y - 8, 56, 10, 2, col);
    int fl = t - A.lastT < 0.25 && A.lastOk;
    g_fill(x + 230, y - 10, 40, 12, fl ? 0xFFFFFF : C_PANEL);
    g_rect(x + 230, y - 10, 40, 12, 2, col);
    if (!fl) for (int k = 0; k < 4; k++) g_fill(x + 236 + k * 8, y - 6, 4, 4, mixc(C_PANEL, col, 90));
    g_fillch(x, y, bw, bh, 22, mixc(C_PANEL, 0x1A0D04, 200));
    g_framech(x, y, bw, bh, 3, 22, col);
    g_framech(x + 6, y + 6, bw - 12, bh - 12, 1, 18, mixc(C_PANEL, col, 70));
    int lx = x + 18, ly = y + 14;
    g_fillch(lx, ly, 266, 138, 4, 0x150A02);
    g_framech(lx, ly, 266, 138, 2, 4, col);
    lcd_blit(lx + 5, ly + 5, 2, C_LCDBG, C_LCDFG);
    uint32_t led = C_ORDD;
    if (A.rec == REC_ON) led = ((int)(t * 3)) & 1 ? C_RED : C_REDD;
    else if (A.rec == REC_ENC) led = ((int)(t * 14) + (rand() & 3)) & 1 ? C_ORL : C_ORDD;
    else if (A.cdEnd > t) led = ((int)(t * 6)) & 1 ? C_YEL : C_ORDD;
    else if (A.lastOk && t - A.lastT < 6) led = C_GRN;
    else if (A.hotkeyOk) led = mixc(C_GRND, C_GRN, (int)(120 + 60 * sin(t * 2)));
    g_fill(x + 293, y + 26, 12, 12, led);
    g_rect(x + 291, y + 24, 16, 16, 2, col);
    for (int k = 0; k < 4; k++) g_fill(x + 293, y + 60 + k * 8, 12, 3, mixc(C_PANEL, col, 120));
    g_framech(x + 290, y + 104, 18, 34, 2, 5, col);
    g_textb(lx + 133 - g_textw(APP_NAME, 2) / 2 - 3, y + bh - 20, APP_NAME, 2, col);
}

static void ready_status(void);
void ui_init(void) { font_init(); tab = 0; ready_status(); }

static void big_button(int bx, int by, int bw, int bh, double t) {
    int rec = A.rec == REC_ON, enc = A.rec == REC_ENC;
    wchar_t sbuf[64];
    const wchar_t *s = T(S_SHOOT);
    if (rec) { double el = now - A.recT0; swprintf(sbuf, 64, L"%ls %d:%02d", T(S_REC_STOP), (int)el / 60, (int)el % 60); s = sbuf; }
    int sc = g_textw(s, 3) + (int)wcslen(s) * 2 + 40 > bw - 20 ? 2 : 3;
    int tw = g_textw(s, sc) + (int)wcslen(s) * 2, iw = rec ? 26 : 32;
    float hvv = H(ID_SHOOT);
    int press = pressId == ID_SHOOT && hoverId == ID_SHOOT;
    double pulse = 0.5 + 0.5 * sin(t * 3.2);
    uint32_t fc = rec ? C_RED : C_OR, fl = rec ? 0xFF8A7A : C_ORL;
    uint32_t fill = rec ? mixc(C_REDD, 0x6A1A10, (int)(pulse * 120 + hvv * 100)) : mixc(0x1A0D04, C_ORDD, (int)(hvv * 200 + pulse * 40));
    if (enc) { fill = 0x120903; fc = C_ORD; fl = C_ORD; }
    int yy = by + press * 2;
    if (!enc) for (int k = 1; k <= 3; k++) { int a0 = G.a; G.a = (int)(a0 * (0.08 + 0.10 * pulse) / k); g_framech(bx - k * 3, yy - k * 3, bw + k * 6, bh + k * 6, 3, 8 + k * 3, fc); G.a = a0; }
    g_fillch(bx, yy, bw, bh, 8, fill);
    g_framech(bx, yy, bw, bh, 3, 8, mixc(fc, fl, (int)(hvv * 256)));
    int sx = bx + (bw - tw - iw) / 2;
    if (rec) g_fill(sx + 2, yy + (bh - 14) / 2, 14, 14, mixc(fc, fl, (int)(hvv * 256)));
    else g_icon(sx, yy + (bh - 18) / 2, &IC_CAM, 2, mixc(fc, fl, (int)(hvv * 256)));
    g_textb(sx + iw, yy + (bh - 7 * sc) / 2 - 1, s, sc, mixc(fc, fl, (int)(hvv * 256)));
    if (!enc) hit(bx, by, bw, bh, ID_SHOOT);
}

void ui_frame(double t, double dt, int Hh) {
    now = t;
    if (bootT0 < 0) bootT0 = t;
    double since = t - bootT0;
    nhits = 0;
    G.a = 256; G.ox = G.oy = 0; g_noclip();
    g_fill(0, 0, WIN_W, Hh, C_BG);
    logsA = approach(logsA, logsOpen ? 1 : 0, 10, dt);
    recA = approach(recA, A.rec == REC_ON ? 1 : 0, 5, dt);
    for (int i = 0; i < ID_MAX; i++) hv[i] = (float)approach(hv[i], i == hoverId ? 1 : 0, 16, dt);
    double boot = eoc(since / 0.7);
    g_framech(4, 4, WIN_W - 8, Hh - 8, 2, 10, C_ORDD);
    {
        float h1 = H(ID_MIN), h2 = H(ID_CLOSE);
        if (h1 > 0.01f) { G.a = (int)(h1 * 256); g_fill(782, 12, 30, 26, C_ORDD); G.a = 256; }
        if (h2 > 0.01f) { G.a = (int)(h2 * 256); g_fill(816, 12, 30, 26, 0x6A1A10); G.a = 256; }
        g_icon(790, 18, &IC_MIN, 2, C_OR); hit(782, 12, 30, 26, ID_MIN);
        g_icon(824, 18, &IC_CLOSE, 2, h2 > 0.5f ? C_RED : C_OR); hit(816, 12, 30, 26, ID_CLOSE);
        g_textb(32, 18, APP_NAME, 2, C_ORD);
        g_icon(140, 18, &IC_CAM, 1, C_ORDD);
    }
    int shx = 0;
    if (t - shakeT < 0.5) shx = (int)lround(sin((t - shakeT) * 60) * 10 * (1 - (t - shakeT) / 0.5));
    G.ox = shx;
    int px = 28, py = 42, pw = 804, ph = 404;
    Canvas sv = G;
    g_clip(px, py, pw, ph);
    draw_bg(px, py, pw, ph);
    if (recA > 0.01) { int a0 = G.a; G.a = (int)(a0 * recA * (0.10 + 0.06 * sin(t * 4))); g_fill(px, py, pw, ph, C_RED); G.a = a0; }
    G.cx0 = sv.cx0; G.cy0 = sv.cy0; G.cx1 = sv.cx1; G.cy1 = sv.cy1;
    {
        int lw = (int)(pw * boot), lh = (int)(ph * boot);
        uint32_t fc = A.rec == REC_ON ? C_RED : C_OR;
        g_fill(px, py, lw, 2, fc); g_fill(px + pw - lw, py + ph - 2, lw, 2, fc);
        g_fill(px, py + ph - lh, 2, lh, fc); g_fill(px + pw - 2, py, 2, lh, fc);
    }
    g_textr(px + pw - 12, py + 10, L"V" APP_VERSION, 1, C_ORD);
    double content = eoc((since - 0.35) / 0.6);
    lcd_render(t, since, dt);
    g_clip(px + 2, py + 2, pw - 4, ph - 4);
    G.a = (int)(256 * content);
    if (G.a > 4) left_panel(56 - (int)((1 - content) * 30), py + 30, t);
    if (G.a > 4) {
        g_textb(446, py + 30, APP_NAME, 4, C_OR);
        int cx = 668;
        wchar_t s[64];
        g_fill(cx, py + 30, 104, 14, A.hotkeyOk ? C_GRND : C_REDD);
        swprintf(s, 64, L"%ls: %ls", T(S_OPT_HOTKEY), hotkey_name(A.hotkey, CAP_REGION));
        g_text(cx + 4, py + 34, s, 1, A.hotkeyOk ? C_GRN : C_RED);
        g_fill(cx, py + 48, 104, 14, A.nhist ? C_GRND : C_ORDD);
        swprintf(s, 64, L"%ls: %d", T(S_TAB_HIST), A.nhist);
        g_text(cx + 4, py + 52, s, 1, A.nhist ? C_GRN : C_ORD);
    }
    int dcx = 616, dy = py + 90;
    if (G.a > 4) device(dcx, dy - (int)((1 - content) * 20), t, A.rec == REC_ON ? C_RED : C_OR);
    if (G.a > 4) {
        big_button(478, py + 280, 276, 56, t);
        const wchar_t *l1 = T(S_OPEN_FOLDER), *l2 = A.rec == REC_ON ? T(S_STOP_REC) : T(S_GIF);
        int w1 = g_textw(l1, 2), w2 = g_textw(l2, 2), gap = 24, lx = 616 - (w1 + w2 + gap) / 2, ly = py + 352;
        link(lx, ly, l1, 2, C_OR, C_ORL, ID_LINK_DIR);
        link(lx + w1 + gap, ly, l2, 2, mixc(C_OR, C_RED, 120), C_RED, ID_LINK_GIF);
    }
    G.a = 256;
    for (int i = 0; i < nparts; i++) {
        Part *p = &parts[i];
        p->life -= (float)dt; p->vy += (float)(620 * dt); p->vx *= (float)(1 - 1.2 * dt);
        p->x += (float)(p->vx * dt); p->y += (float)(p->vy * dt);
        if (p->life <= 0 || p->y > py + ph) { parts[i--] = parts[--nparts]; continue; }
        G.a = p->life < 0.5f ? (int)(p->life * 512) : 256;
        g_fill((int)p->x, (int)p->y, p->s, p->s, p->c);
    }
    G.a = 256;
    G.cx0 = sv.cx0; G.cy0 = sv.cy0; G.cx1 = sv.cx1; G.cy1 = sv.cy1;
    G.ox = 0;
    G.a = (int)(256 * content);
    {
        int y = 456;
        float hvv = H(ID_LOGS);
        g_fillch(28, y, 108, 40, 4, mixc(C_BG, C_ORDD, (int)(hvv * 200)));
        g_framech(28, y, 108, 40, 2, 4, C_OR);
        g_icon(42, y + 16, logsOpen ? &IC_CHEVU : &IC_CHEVD, 2, C_OR);
        g_text(64, y + 13, T(S_LOGS), 2, C_OR);
        hit(28, y, 108, 40, ID_LOGS);
        int sk = A.statusKind;
        uint32_t bc = sk == ST_ERR ? C_REDD : sk == ST_OK ? 0x0C2A0E : C_BAR;
        uint32_t tc = sk == ST_ERR ? C_RED : sk == ST_OK ? C_GRN : sk == ST_WARN ? C_YEL : C_OR;
        g_fill(148, y, 684, 40, bc);
        g_icon(160, y + 11, sk == ST_WARN || sk == ST_ERR ? &IC_WARN : sk == ST_OK ? &IC_CHECK : &IC_INFO, 2, tc);
        const wchar_t *st = A.status;
        int n = (int)((t - A.statusT) * 70);
        wchar_t e[64]; ellipsize(e, st, 52);
        int ex = g_textn(190, y + 13, e, n, 2, tc);
        if (n < (int)wcslen(e) || ((int)(t * 2.5)) & 1) g_fill(ex, y + 13, 10, 14, tc);
    }

    if (Hh > WIN_H0 + 8) {
        int ly = 508, lh = Hh - 508 - 18;
        g_clip(0, 0, WIN_W, Hh - 10);
        g_fill(28, ly, 804, lh, 0x080402);
        g_rect(28, ly, 804, lh, 2, C_ORDD);
        hit(28, ly, 804, lh, ID_LOGAREA);
        int lines = (lh - 34) / 18, cnt = log_count();
        if (logScroll > cnt - lines) logScroll = cnt - lines;
        if (logScroll < 0) logScroll = 0;
        int first = cnt - lines - logScroll; if (first < 0) first = 0;
        Canvas s2 = G;
        g_clip(32, ly + 4, 796, lh - 30);
        for (int i = 0; i < lines && first + i < cnt; i++) {
            const wchar_t *l = log_line(first + i);
            uint32_t c = wcsstr(l, L"[ERR]") ? C_RED : wcsstr(l, L"[ OK]") ? C_GRN : C_OR;
            wchar_t e[72]; ellipsize(e, l, 66);
            g_text(40, ly + 10 + i * 18, e, 2, mixc(C_ORD, c, 200));
        }
        G.cx0 = s2.cx0; G.cy0 = s2.cy0; G.cx1 = s2.cx1; G.cy1 = s2.cy1;
        const wchar_t *ol = T(S_OPEN_LOG);
        int ow = g_textw(ol, 1);
        underline_text(430 - ow / 2, ly + lh - 18, ol, 1, mixc(C_OR, C_ORL, (int)(H(ID_LOG_OPEN) * 256)));
        hit(430 - ow / 2 - 6, ly + lh - 22, ow + 12, 18, ID_LOG_OPEN);
        g_noclip();
    }
    if (mx >= 0) hoverId = ui_hit(mx, my);
}
void ui_set_status(int kind, const wchar_t *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    wchar_t s[256]; vswprintf(s, 256, fmt, ap); va_end(ap);
    if (wcscmp(s, A.status) || kind != A.statusKind) { wcscpy(A.status, s); A.statusKind = kind; A.statusT = now; }
}
void ui_shot_done(int ok) {
    if (ok) { burst(616, 180, 70); plat_beep(1); histSel = -1; }
    else { shakeT = now; plat_beep(0); }
}
static void ready_status(void) {
    if (A.rec) return;
    ui_set_status(A.hotkeyOk ? ST_INFO : ST_WARN, L"%ls: %ls", A.hotkeyOk ? T(S_ST_READY) : T(S_HK_TAKEN), hotkey_name(A.hotkey, CAP_REGION));
}
void ui_ready(void) { ready_status(); }
int ui_logs_open(void) { return logsOpen; }
double ui_logs_anim(void) { return logsA; }
void ui_mouse_move(int x, int y) { mx = x; my = y; hoverId = ui_hit(x, y); }
void ui_mouse_down(int x, int y) { mx = x; my = y; pressId = ui_hit(x, y); }
static void action(int id);
void ui_mouse_up(int x, int y) {
    int id = ui_hit(x, y);
    if (id && id == pressId) action(id);
    pressId = 0;
}
void ui_wheel(int d) {
    int h = ui_hit(mx, my), st = d > 0 ? -1 : 1;
    if (tab == 1 && (h == ID_HGRID || (h >= ID_TH0 && h < ID_MAX))) histScroll += st;
    else { logScroll += d > 0 ? 3 : -3; if (logScroll < 0) logScroll = 0; }
}
void ui_key(int vk) {
    if (vk == 'L') action(ID_LOGS);
    else if (vk == 9) tab = (tab + 1) % 3;
    else if (vk == 13 || vk == ' ') action(ID_SHOOT);
    else if (vk == 27) histSel = -1;
}
void ui_tab(int t) { tab = t; }
static void action(int id) {
    switch (id) {
    case ID_MIN: plat_minimize(); break;
    case ID_CLOSE: plat_close(); break;
    case ID_TAB0: case ID_TAB1: case ID_TAB2: tab = id - ID_TAB0; break;
    case ID_SHOOT: if (A.rec == REC_ON) plat_stop_record(); else if (A.rec == REC_OFF) plat_capture(CAP_REGION); break;
    case ID_MODE0: case ID_MODE1: case ID_MODE2:
        if (A.rec == REC_ON && id == ID_MODE2) plat_stop_record();
        else if (A.rec == REC_OFF) plat_capture(id - ID_MODE0);
        break;
    case ID_LINK_GIF: if (A.rec == REC_ON) plat_stop_record(); else if (A.rec == REC_OFF) plat_capture(CAP_GIF); break;
    case ID_LINK_DIR: case ID_DIR_OPEN: case ID_H_DIR:
        if (id == ID_H_DIR && histSel >= 0 && histSel < A.nhist) plat_show_file(A.hist[histSel].path); else plat_open_dir(A.saveDir);
        break;
    case ID_DELAY0: case ID_DELAY1: case ID_DELAY2: case ID_DELAY3: A.delay = DELAYS[id - ID_DELAY0]; plat_save_settings(); break;
    case ID_LOGS: logsOpen = !logsOpen; break;
    case ID_LOG_OPEN: plat_open_log(); break;
    case ID_OPT_SOUND: A.sound = !A.sound; plat_save_settings(); if (A.sound) plat_beep(1); break;
    case ID_OPT_COPY: A.copyAfter = !A.copyAfter; if (!A.copyAfter && !A.saveAfter) A.saveAfter = 1; plat_save_settings(); break;
    case ID_OPT_SAVE: A.saveAfter = !A.saveAfter; if (!A.copyAfter && !A.saveAfter) A.copyAfter = 1; plat_save_settings(); break;
    case ID_OPT_CURSOR: A.cursor = !A.cursor; plat_save_settings(); break;
    case ID_OPT_TRAY: A.toTray = !A.toTray; plat_save_settings(); break;
    case ID_OPT_AUTO: A.autostart = !A.autostart; plat_set_autostart(A.autostart); plat_save_settings(); break;
    case ID_HOTKEY: {
        if (A.hkRec) { plat_hk_record(0); ready_status(); break; }
        int n = HK_COUNT + (A.hkVk ? 1 : 0);
        plat_set_hotkey((A.hotkey + 1) % n); plat_save_settings(); ready_status(); break;
    }
    case ID_HK_ADD:
        if (A.hkRec) { plat_hk_record(0); ready_status(); }
        else { plat_hk_record(1); ui_set_status(ST_WARN, L"%ls", T(S_HK_PRESS)); }
        break;
    case ID_LANG_RU: case ID_LANG_EN: case ID_LANG_ZH: A.lang = id - ID_LANG_RU; plat_save_settings(); ready_status(); break;
    case ID_DIR_CHANGE: plat_pick_dir(); break;
    case ID_H_OPEN: if (histSel >= 0 && histSel < A.nhist) plat_open_file(A.hist[histSel].path); break;
    case ID_H_COPY: if (histSel >= 0 && histSel < A.nhist) plat_copy_shot(histSel); break;
    default:
        if (id >= ID_TH0 && id < ID_MAX) {
            int i = histScroll * 3 + id - ID_TH0;
            if (i < A.nhist) { if (histSel == i) plat_open_file(A.hist[i].path); else histSel = i; }
        }
    }
}

void toast_draw(uint32_t *px, int w, int h, double t, const Shot *s, const wchar_t *title) {
    g_init(px, w, h);
    G.a = 256; G.ox = G.oy = 0;
    g_fill(0, 0, w, h, C_PANEL);
    g_framech(0, 0, w, h, 2, 6, C_OR);
    int tx = 10, ty = (h - TH_H) / 2;
    if (s) thumb(tx, ty, s, 0, 0);
    int x = tx + TH_W + 14;
    g_icon(x, 14, &IC_CHECK, 2, C_GRN);
    g_text(x + 24, 15, title, 2, C_GRN);
    if (s) {
        wchar_t e[40], sz[24], d[48];
        ellipsize(e, s->name, (w - x - 10) / 6);
        g_text(x, 40, e, 1, C_ORL);
        fmt_size(sz, 24, s->bytes);
        swprintf(d, 48, L"%dX%d · %ls", s->w, s->h, s->bytes ? sz : L"");
        g_text(x, 54, d, 1, C_ORD);
    }
    int bar = (int)((w - 8) * (t < 0 ? 0 : t > 1 ? 1 : 1 - t));
    g_fill(4, h - 5, bar, 2, C_ORD);
}

void recbar_draw(uint32_t *px, int w, int h, double t, int hover) {
    g_init(px, w, h);
    G.a = 256; G.ox = G.oy = 0;
    g_fill(0, 0, w, h, C_PANEL);
    g_framech(0, 0, w, h, 2, 4, C_RED);
    if (((int)(t * 2.5)) & 1) g_fill(10, h / 2 - 5, 10, 10, C_RED); else g_rect(10, h / 2 - 5, 10, 10, 2, C_RED);
    double el = t;
    wchar_t s[48]; swprintf(s, 48, L"REC %d:%02d · %d", (int)el / 60, (int)el % 60, A.recFrames);
    g_text(28, h / 2 - 7, s, 2, C_RED);
    int bw = g_textw(T(S_REC_STOP), 2) + 34, bx = w - bw - 6;
    g_fill(bx, 5, bw, h - 10, hover ? 0x6A1A10 : C_REDD);
    g_rect(bx, 5, bw, h - 10, 2, C_RED);
    g_fill(bx + 9, h / 2 - 5, 10, 10, C_RED);
    g_text(bx + 26, h / 2 - 7, T(S_REC_STOP), 2, C_RED);
}
int recbar_width(void) { return 28 + g_textw(L"REC 0:00 · 000", 2) + 20 + g_textw(T(S_REC_STOP), 2) + 34 + 10; }
