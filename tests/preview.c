#include "../src/app.h"
#include "../src/gfx.h"
#include "../src/img.h"
#include "../src/editor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

static wchar_t logs[64][200];
static int nl;
void log_add(const wchar_t *tag, const wchar_t *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    wchar_t m[160]; vswprintf(m, 160, fmt, ap); va_end(ap);
    swprintf(logs[nl % 64], 200, L"[12:%02d:%02d] [%ls] %ls", nl / 6, (nl * 7) % 60, tag, m);
    nl++;
}
int log_count(void) { return nl < 64 ? nl : 64; }
const wchar_t *log_line(int i) { return logs[i]; }
void plat_minimize(void) {}
void plat_close(void) {}
void plat_capture(int m) { (void)m; }
void plat_stop_record(void) {}
void plat_pick_dir(void) {}
void plat_open_dir(const wchar_t *d) { (void)d; }
void plat_open_file(const wchar_t *d) { (void)d; }
void plat_show_file(const wchar_t *d) { (void)d; }
void plat_copy_shot(int i) { (void)i; }
void plat_open_log(void) {}
void plat_save_settings(void) {}
void plat_beep(int k) { (void)k; }
void plat_set_hotkey(int i) { A.hotkey = i; }
void plat_set_autostart(int on) { (void)on; }

#define DW 860
#define DH 540
static uint32_t fb[WIN_W * (WIN_H0 + LOGS_H)];
static uint32_t desk[DW * DH], view[DW * DH];
static const char *outdir;
void plat_hk_record(int on) { (void)on; }
const wchar_t *hk_custom_name(int mode) { (void)mode; return L"F9"; }
static int animOn, animN;
static double Tm, animNext;

static void save_px(const char *name, const uint32_t *px, int w, int h) {
    char fn[512]; snprintf(fn, sizeof fn, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(fn, "wb");
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) { uint32_t c = px[i]; fputc(c >> 16, f); fputc((c >> 8) & 255, f); fputc(c & 255, f); }
    fclose(f);
}
static void save(const char *name, int h) { save_px(name, fb, WIN_W, h); }
static void anim_tick(const uint32_t *px) {
    if (animOn && Tm >= animNext) { char n[32]; snprintf(n, 32, "anim_%04d", animN++); save_px(n, px, DW, DH); animNext += 1 / 15.0; }
}
static void run(double dur, int h) {
    for (double e = 0; e < dur; e += 1 / 60.0) {
        Tm += 1 / 60.0;
        g_init(fb, WIN_W, h);
        ui_frame(Tm, 1 / 60.0, h);
        anim_tick(fb);
    }
}
static void ed_run(double dur) {
    Img v = {view, DW, DH};
    for (double e = 0; e < dur; e += 1 / 60.0) { Tm += 1 / 60.0; ed_frame(&v, Tm); anim_tick(view); }
}
static void ed_drag(int x0, int y0, int x1, int y1, double dur) {
    ed_mouse_move(x0, y0); ed_mouse_down(x0, y0, 0);
    int n = (int)(dur * 60);
    Img v = {view, DW, DH};
    for (int i = 1; i <= n; i++) {
        double p = (double)i / n; p = p * p * (3 - 2 * p);
        ed_mouse_move(x0 + (int)((x1 - x0) * p), y0 + (int)((y1 - y0) * p));
        Tm += 1 / 60.0; ed_frame(&v, Tm); anim_tick(view);
    }
    ed_mouse_up(x1, y1);
}
static void ed_glide(int x0, int y0, int x1, int y1, double dur) {
    int n = (int)(dur * 60);
    Img v = {view, DW, DH};
    for (int i = 1; i <= n; i++) {
        double p = (double)i / n; p = p * p * (3 - 2 * p);
        ed_mouse_move(x0 + (int)((x1 - x0) * p), y0 + (int)((y1 - y0) * p));
        Tm += 1 / 60.0; ed_frame(&v, Tm); anim_tick(view);
    }
}

static void win(int x, int y, int w, int h, const wchar_t *title, uint32_t accent) {
    g_fill(x + 6, y + 8, w, h, 0x000000);
    int a = G.a; G.a = 90; g_fill(x + 3, y + 4, w, h, 0x000000); G.a = a;
    g_fill(x, y, w, h, 0xF4F1EC);
    g_fill(x, y, w, 26, 0xE2DDD5);
    g_fill(x, y + 26, w, 1, 0xC9C2B6);
    g_text(x + 12, y + 9, title, 1, 0x3A332B);
    for (int k = 0; k < 3; k++) g_fill(x + w - 20 - k * 18, y + 9, 9, 9, k ? 0xB5ADA0 : accent);
}
static void build_desktop(void) {
    g_init(desk, DW, DH);
    G.a = 256; G.ox = G.oy = 0; g_noclip();
    for (int y = 0; y < DH; y++) for (int x = 0; x < DW; x++) {
        double u = (double)x / DW, v = (double)y / DH;
        int r = (int)(18 + 40 * u + 20 * v), g = (int)(38 + 30 * (1 - u) + 10 * v), b = (int)(70 + 60 * (1 - v));
        desk[y * DW + x] = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    }
    for (int k = 0; k < 40; k++) { int x = (k * 211) % DW, y = (k * 97) % (DH - 60); g_fill(x, y, 2, 2, 0x8FA8D8); }
    win(40, 40, 380, 280, L"NOTES.TXT", 0xE0533F);
    const wchar_t *lines[] = {L"SPRINT 14 - PLAN", L"", L"1. FIX LOGIN TIMEOUT", L"2. NEW CHART COLORS", L"3. RELEASE NOTES V2.4", L"4. REVIEW: EXPORT TO CSV", L"", L"CUSTOMER CALL: THU 15:00", L"BUDGET: 12 400"};
    for (int i = 0; i < 9; i++) g_text(56, 80 + i * 22, lines[i], 1, i == 0 ? 0xC0392B : 0x3A332B);
    win(380, 150, 440, 300, L"SALES DASHBOARD", 0x2E86DE);
    g_text(400, 192, L"REVENUE BY MONTH", 2, 0x2C3E50);
    static const int vals[8] = {62, 80, 71, 95, 88, 120, 134, 170};
    for (int i = 0; i < 8; i++) {
        int bh = vals[i], bx = 410 + i * 48;
        g_fill(bx, 420 - bh, 30, bh, i == 7 ? 0x27AE60 : 0x5DADE2);
        wchar_t m[8]; swprintf(m, 8, L"M%d", i + 1);
        g_textc(bx + 15, 428, m, 1, 0x566573);
    }
    g_fill(400, 420, 400, 1, 0x95A5A6);
    g_fill(0, DH - 34, DW, 34, 0x101418);
    g_fill(0, DH - 34, DW, 1, 0x2A323A);
    for (int i = 0; i < 6; i++) g_fill(330 + i * 36, DH - 26, 22, 18, i == 2 ? 0xFF8A1E : 0x3A4450);
    g_text(DW - 60, DH - 21, L"12:40", 1, 0xC8D0D8);
}

static void base(int lang) {
    memset(&A, 0, sizeof A); A.lang = lang; A.sound = 1; A.copyAfter = 1; A.saveAfter = 1; A.cursor = 1; A.toTray = 1;
    A.hotkey = 0; A.hotkeyOk = 1;
    wcscpy(A.saveDir, L"C:\\Users\\User\\Pictures\\PixShot");
    ui_init();
}
static void add_hist(const uint32_t *px, int w, int h, int stride, int kind, const wchar_t *name, uint64_t bytes) {
    memmove(&A.hist[1], &A.hist[0], sizeof(Shot) * A.nhist);
    Shot *s = &A.hist[0]; memset(s, 0, sizeof *s);
    wcscpy(s->name, name); swprintf(s->path, 520, L"C:\\Users\\User\\Pictures\\PixShot\\%ls", name);
    s->w = w; s->h = h; s->kind = kind; s->ok = 1; s->bytes = bytes;
    make_thumb(px, w, h, stride, s->thumb); s->thumbOk = 1;
    A.nhist++;
}
static void fill_hist(void) {
    add_hist(desk + 40 * DW + 40, 380, 280, DW, K_PNG, L"PixShot_2026-12-11_10-02-11.png", 48210);
    add_hist(desk, DW, DH, DW, K_PNG, L"PixShot_2026-12-12_09-15-40.png", 233000);
    add_hist(desk + 150 * DW + 380, 440, 300, DW, K_GIF, L"PixShot_2026-12-12_18-20-05.gif", 1840000);
    add_hist(desk + 60 * DW + 300, 300, 200, DW, K_PNG, L"PixShot_2026-12-13_11-47-52.png", 61200);
    add_hist(desk + 150 * DW + 380, 440, 300, DW, K_PNG, L"PixShot_2026-12-13_12-40-08.png", 74300);
}
static Rc wins[3] = {{380, 150, 440, 300}, {40, 40, 380, 280}, {0, DH - 34, DW, 34}};
static Rc mons[1] = {{0, 0, DW, DH}};
extern void ed_set_tool(int t);

static void annotate_scene(int animate) {
    Img s = {desk, DW, DH};
    ed_begin(&s, wins, 3, mons, 1, 0, 1);
    if (animate) {
        ed_mouse_move(120, 300);
        ed_run(0.3);
        ed_glide(120, 300, 200, 160, 0.7);
        ed_run(0.6);
        ed_glide(200, 160, 392, 168, 0.5);
        ed_run(0.3);
        ed_drag(392, 168, 808, 440, 1.0);
        ed_run(0.6);
        ed_key('A', 0, 0); ed_run(0.2);
        ed_drag(560, 220, 742, 268, 0.6);
        ed_run(0.3);
        ed_key('R', 0, 0);
        ed_drag(728, 244, 784, 426, 0.6);
        ed_run(0.3);
        ed_key('N', 0, 0);
        ed_mouse_move(756, 238); ed_mouse_down(756, 238, 0); ed_mouse_up(756, 238); ed_run(0.3);
        ed_mouse_move(420, 230); ed_mouse_down(420, 230, 0); ed_mouse_up(420, 230); ed_run(0.3);
        ed_key('T', 0, 0);
        ed_mouse_move(446, 214); ed_mouse_down(446, 214, 0); ed_mouse_up(446, 214);
        const wchar_t *txt = L"+42% Q4!";
        for (const wchar_t *p = txt; *p; p++) { ed_char(*p); ed_run(0.09); }
        ed_key(13, 0, 0); ed_run(0.4);
        ed_key('B', 0, 0);
        ed_drag(560, 186, 700, 206, 0.4);
        ed_key('V', 0, 0);
        ed_glide(700, 206, 760, 455, 0.4);
        ed_run(0.8);
    } else {
        ed_select(392, 168, 808, 440);
        Annot a = {AN_ARROW, 0xFF3B30, 1, 560, 220, 742, 268}; ed_add(&a);
        a = (Annot){AN_RECT, 0xFF3B30, 1, 728, 244, 784, 426}; ed_add(&a);
        a = (Annot){AN_STEP, 0xFF3B30, 1, 756, 238, 0, 0}; a.num = 1; ed_add(&a);
        a = (Annot){AN_STEP, 0xFF3B30, 1, 420, 230, 0, 0}; a.num = 2; ed_add(&a);
        a = (Annot){AN_TEXT, 0xFF3B30, 1, 446, 214, 0, 0}; wcscpy(a.text, L"+42% Q4!"); ed_add(&a);
        a = (Annot){AN_BLUR, 0, 1, 560, 186, 700, 206}; ed_add(&a);
        ed_set_tool(AN_ARROW);
        ed_mouse_move(300, 470);
        ed_run(0.5);
    }
}

int main(int argc, char **argv) {
    outdir = argc > 1 ? argv[1] : ".";
    font_init();
    build_desktop();
    const char *suf[3] = {"ru", "en", "zh"};

    animOn = 1; animNext = 0;
    base(1); fill_hist(); Tm = 0; run(2.6, WIN_H0);
    A.cdEnd = Tm + 2.0; run(2.0, WIN_H0); A.cdEnd = 0;
    annotate_scene(1);
    {
        Rc r; ed_selection(&r); Img *im = ed_image();
        const uint32_t *base0 = im->px + r.y * im->w + r.x;
        lcd_set_thumb(base0, r.w, r.h, im->w);
        add_hist(base0, r.w, r.h, im->w, K_PNG, L"PixShot_2026-12-13_12-41-30.png", 81233);
        A.lastOk = 1; A.lastW = r.w; A.lastH = r.h; A.lastAct = 2; A.lastT = Tm;
        ui_set_status(ST_OK, L"%ls: PixShot_2026-12-13_12-41-30.png", T(S_ST_SAVED_COPIED));
        ui_shot_done(1);
        ed_end();
    }
    run(3.2, WIN_H0);
    ui_tab(1); run(2.0, WIN_H0);
    animOn = 0;

    for (int L = 0; L < 3; L++) {
        char n[64];
        base(L); fill_hist(); Tm += 10; run(2.5, WIN_H0); snprintf(n, 64, "main_%s", suf[L]); save(n, WIN_H0);
        ui_tab(1); run(0.6, WIN_H0); snprintf(n, 64, "history_%s", suf[L]); save(n, WIN_H0);
        ui_tab(2); run(0.6, WIN_H0); snprintf(n, 64, "settings_%s", suf[L]); save(n, WIN_H0);
        ui_tab(0);
        A.rec = REC_ON; A.recT0 = Tm - 7.3; A.recFrames = 109; A.recW = 416; A.recH = 272;
        ui_set_status(ST_WARN, L"%ls · 416X272", T(S_ST_REC)); run(1.0, WIN_H0); snprintf(n, 64, "rec_%s", suf[L]); save(n, WIN_H0);
        A.rec = REC_ENC; A.encTotal = 109; A.encDone = 64; run(0.6, WIN_H0); snprintf(n, 64, "enc_%s", suf[L]); save(n, WIN_H0);
        A.rec = REC_OFF;
        A.cdEnd = Tm + 2.6; run(0.5, WIN_H0); snprintf(n, 64, "countdown_%s", suf[L]); save(n, WIN_H0); A.cdEnd = 0;
        {
            Img s = {desk, DW, DH};
            ed_begin(&s, wins, 3, mons, 1, 0, 1);
            ed_mouse_move(250, 180); ed_run(0.5);
            snprintf(n, 64, "select_%s", suf[L]); save_px(n, view, DW, DH);
            ed_end();
            annotate_scene(0);
            snprintf(n, 64, "edit_%s", suf[L]); save_px(n, view, DW, DH);
            ed_end();
            ed_begin(&s, wins, 3, mons, 1, 1, 1);
            ed_select(392, 168, 808, 440); ed_mouse_move(600, 300); ed_run(0.5);
            snprintf(n, 64, "gifsel_%s", suf[L]); save_px(n, view, DW, DH);
            ed_end();
        }
        static uint32_t tp[330 * 84], rb[600 * 36];
        toast_draw(tp, 330, 84, 0.3, &A.hist[0], T(S_TOAST_SAVED));
        snprintf(n, 64, "toast_%s", suf[L]); save_px(n, tp, 330, 84);
        A.recFrames = 152;
        int rw = recbar_width();
        recbar_draw(rb, rw, 36, 10.4, 0);
        snprintf(n, 64, "recbar_%s", suf[L]); save_px(n, rb, rw, 36);
    }
    printf("%d frames\n", animN);
    return 0;
}
