#include "editor.h"
#include "gfx.h"
#include "app.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

#define C_OR   0xFF8A1E
#define C_ORL  0xFFB060
#define C_ORD  0xA0561A
#define C_ORDD 0x4A2608
#define C_PAN  0x0B0603
#define C_GRN  0x4BE65A
#define C_RED  0xFF4B3A

#define MAXA 256
static const uint32_t PAL[6] = {0xFF3B30, 0xFFD60A, 0x34C759, 0x0A84FF, 0xFFFFFF, 0x1C1C1E};
static const int TOOLS[9] = {AN_ARROW, AN_RECT, AN_ELLIPSE, AN_LINE, AN_PEN, AN_MARK, AN_BLUR, AN_TEXT, AN_STEP};
static const int TOOL_KEYS[9] = {'A', 'R', 'O', 'L', 'P', 'M', 'B', 'T', 'N'};

enum { DR_NONE, DR_NEW, DR_MOVE, DR_HANDLE, DR_DRAW };
enum { B_TOOL0 = 1, B_COL0 = B_TOOL0 + 9, B_SZ0 = B_COL0 + 6, B_UNDO = B_SZ0 + 3, B_REDO, B_PIN, B_SAVE, B_COPY, B_CLOSE, B_REC, B_MAX };

static Img scr, comp, dimg;
static Img *viewp;
static Rc wins[512]; static int nwins;
static Rc mons[16]; static int nmons;
static int gif, us, state;
static Annot ann[MAXA]; static int nann, ntot;
static Annot cur; static int drawing, texting;
static int tool = -1, colIdx, sizeIdx = 1;
static int hasSel, sx0, sy0, sx1, sy1;
static int drag, dragH, dx0, dy0, ox0, oy0, ox1, oy1, moved;
static int mx = -1, my = -1, hoverWin = -1;
static double now, msgT = -10, selT = -10;
static wchar_t msg[64];
static uint32_t pickCol; static int pickPending;
typedef struct { int x, y, w, h, id; } Btn;
static Btn btns[40]; static int nbtn, hoverBtn;
static int tbx, tby, tbw, tbh;

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static int iclamp(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

static void dim_region(int x0, int y0, int x1, int y1) {
    x0 = imax(x0, 0); y0 = imax(y0, 0); x1 = imin(x1, comp.w); y1 = imin(y1, comp.h);
    for (int y = y0; y < y1; y++) {
        uint32_t *s = comp.px + (size_t)y * comp.w, *d = dimg.px + (size_t)y * comp.w;
        for (int x = x0; x < x1; x++) { uint32_t c = s[x]; d[x] = (c >> 1 & 0x7F7F7F) + (c >> 3 & 0x1F1F1F) - (c >> 2 & 0x3F3F3F) + 0x020100; }
    }
}
static void recompose(void) {
    memcpy(comp.px, scr.px, sizeof(uint32_t) * (size_t)scr.w * scr.h);
    for (int i = 0; i < nann; i++) an_render(&comp, &scr, &ann[i], 0, 0);
    dim_region(0, 0, comp.w, comp.h);
}
static void free_ann(Annot *a) { free(a->pts); a->pts = NULL; a->npts = 0; }

void ed_begin(Img *s, const Rc *w, int nw, const Rc *m, int nm, int gifMode, int scale) {
    scr = *s;
    comp.w = dimg.w = s->w; comp.h = dimg.h = s->h;
    comp.px = malloc(sizeof(uint32_t) * (size_t)s->w * s->h);
    dimg.px = malloc(sizeof(uint32_t) * (size_t)s->w * s->h);
    nwins = imin(nw, 512); memcpy(wins, w, sizeof(Rc) * nwins);
    nmons = imin(nm, 16); memcpy(mons, m, sizeof(Rc) * nmons);
    if (!nmons) { mons[0] = (Rc){0, 0, s->w, s->h}; nmons = 1; }
    gif = gifMode; us = scale < 1 ? 1 : scale; state = ED_RUN;
    nann = ntot = 0; drawing = texting = 0; tool = -1; hasSel = 0; drag = DR_NONE; hoverWin = -1;
    msgT = -10; pickPending = 0; nbtn = 0; hoverBtn = 0;
    memset(&cur, 0, sizeof cur);
    recompose();
}
void ed_end(void) {
    for (int i = 0; i < ntot; i++) free_ann(&ann[i]);
    free_ann(&cur);
    free(comp.px); free(dimg.px); comp.px = dimg.px = NULL;
}
int ed_state(void) { return state; }
Img *ed_image(void) { return &comp; }
void ed_selection(Rc *r) { r->x = sx0; r->y = sy0; r->w = sx1 - sx0; r->h = sy1 - sy0; }
int ed_take_color(uint32_t *c) { if (!pickPending) return 0; pickPending = 0; *c = pickCol; return 1; }

static int mon_at(int x, int y) {
    for (int i = 0; i < nmons; i++) if (x >= mons[i].x && y >= mons[i].y && x < mons[i].x + mons[i].w && y < mons[i].y + mons[i].h) return i;
    return 0;
}
static void set_sel(int a, int b, int c, int d) {
    sx0 = iclamp(imin(a, c), 0, scr.w); sx1 = iclamp(imax(a, c), 0, scr.w);
    sy0 = iclamp(imin(b, d), 0, scr.h); sy1 = iclamp(imax(b, d), 0, scr.h);
    hasSel = sx1 - sx0 >= 2 && sy1 - sy0 >= 2;
}
void ed_select(int x0, int y0, int x1, int y1) { set_sel(x0, y0, x1, y1); selT = now; }
void ed_set_tool(int t) { tool = t; }
void ed_add(const Annot *a) {
    if (nann >= MAXA) return;
    for (int i = nann; i < ntot; i++) free_ann(&ann[i]);
    ann[nann] = *a;
    if (a->npts) { ann[nann].pts = malloc(sizeof(int16_t) * 2 * a->npts); memcpy(ann[nann].pts, a->pts, sizeof(int16_t) * 2 * a->npts); }
    an_render(&comp, &scr, &ann[nann], 0, 0);
    int x0, y0, x1, y1; an_bounds(&ann[nann], &x0, &y0, &x1, &y1);
    dim_region(x0, y0, x1, y1);
    ntot = ++nann;
}
static int next_step(void) { int n = 1; for (int i = 0; i < nann; i++) if (ann[i].type == AN_STEP && ann[i].num >= n) n = ann[i].num + 1; return n; }
static void commit(void) {
    if (cur.type == AN_TEXT && !cur.text[0]) { free_ann(&cur); return; }
    int big = cur.type == AN_PEN || cur.type == AN_TEXT || cur.type == AN_STEP || abs(cur.x1 - cur.x0) + abs(cur.y1 - cur.y0) >= 4;
    if (big) ed_add(&cur);
    free_ann(&cur);
}
static void end_text(int keep) {
    if (!texting) return;
    texting = 0;
    if (keep) commit(); else free_ann(&cur);
}
static void undo(void) { end_text(1); if (nann > 0) { nann--; recompose(); } }
static void redo(void) { if (nann < ntot) { nann++; recompose(); } }

static int handle_at(int x, int y) {
    if (!hasSel || gif == 2) return -1;
    int hs = 6 * us;
    int hx[8] = {sx0, (sx0 + sx1) / 2, sx1, sx1, sx1, (sx0 + sx1) / 2, sx0, sx0};
    int hy[8] = {sy0, sy0, sy0, (sy0 + sy1) / 2, sy1, sy1, sy1, (sy0 + sy1) / 2};
    for (int k = 0; k < 8; k++) if (abs(x - hx[k]) <= hs && abs(y - hy[k]) <= hs) return k;
    return -1;
}
static int in_sel(int x, int y) { return hasSel && x >= sx0 && x < sx1 && y >= sy0 && y < sy1; }
static int btn_at(int x, int y) {
    for (int i = 0; i < nbtn; i++) if (x >= btns[i].x && y >= btns[i].y && x < btns[i].x + btns[i].w && y < btns[i].y + btns[i].h) return btns[i].id;
    return 0;
}
static int win_at(int x, int y) {
    for (int i = 0; i < nwins; i++) if (x >= wins[i].x && y >= wins[i].y && x < wins[i].x + wins[i].w && y < wins[i].y + wins[i].h) return i;
    return -1;
}

static void flash(const wchar_t *s) { wcsncpy(msg, s, 63); msg[63] = 0; msgT = now; }
static void action(int id) {
    if (id >= B_TOOL0 && id < B_TOOL0 + 9) { end_text(1); int t = TOOLS[id - B_TOOL0]; tool = tool == t ? -1 : t; return; }
    if (id >= B_COL0 && id < B_COL0 + 6) { colIdx = id - B_COL0; if (texting) cur.color = PAL[colIdx]; return; }
    if (id >= B_SZ0 && id < B_SZ0 + 3) { sizeIdx = id - B_SZ0; if (texting) cur.size = sizeIdx; return; }
    switch (id) {
    case B_UNDO: undo(); break;
    case B_REDO: redo(); break;
    case B_PIN: end_text(1); state = ED_PIN; break;
    case B_SAVE: end_text(1); state = ED_SAVE; break;
    case B_COPY: end_text(1); state = ED_COPY; break;
    case B_CLOSE: end_text(0); state = ED_CANCEL; break;
    case B_REC: state = ED_REC; break;
    }
}

void ed_mouse_move(int x, int y) {
    mx = x; my = y;
    hoverBtn = drag == DR_NONE ? btn_at(x, y) : 0;
    if (!hasSel && drag == DR_NONE) hoverWin = win_at(x, y);
    if (drag == DR_NEW) {
        if (abs(x - dx0) > 3 || abs(y - dy0) > 3) moved = 1;
        if (moved) set_sel(dx0, dy0, x + 1, y + 1);
    } else if (drag == DR_MOVE) {
        int w = ox1 - ox0, h = oy1 - oy0;
        int nx = iclamp(ox0 + x - dx0, 0, scr.w - w), ny = iclamp(oy0 + y - dy0, 0, scr.h - h);
        sx0 = nx; sy0 = ny; sx1 = nx + w; sy1 = ny + h;
    } else if (drag == DR_HANDLE) {
        int a = ox0, b = oy0, c = ox1, d = oy1, ddx = x - dx0, ddy = y - dy0;
        if (dragH == 0 || dragH == 6 || dragH == 7) a += ddx;
        if (dragH == 2 || dragH == 3 || dragH == 4) c += ddx;
        if (dragH == 0 || dragH == 1 || dragH == 2) b += ddy;
        if (dragH == 4 || dragH == 5 || dragH == 6) d += ddy;
        set_sel(a, b, c, d);
    } else if (drag == DR_DRAW && drawing) {
        int px = iclamp(x, 0, scr.w - 1), py = iclamp(y, 0, scr.h - 1);
        if (cur.type == AN_PEN) {
            int n = cur.npts;
            if (n < AN_MAXPTS && (abs(px - cur.pts[n * 2 - 2]) + abs(py - cur.pts[n * 2 - 1]) >= 2)) { cur.pts[n * 2] = (int16_t)px; cur.pts[n * 2 + 1] = (int16_t)py; cur.npts++; }
        } else { cur.x1 = px; cur.y1 = py; }
    }
}
void ed_mouse_down(int x, int y, int right) {
    mx = x; my = y;
    if (right) {
        if (texting) { end_text(0); return; }
        if (hasSel && nann && !gif) { tool = -1; return; }
        if (hasSel && !gif) { hasSel = 0; tool = -1; return; }
        if (hasSel && gif) { hasSel = 0; return; }
        state = ED_CANCEL; return;
    }
    int b = btn_at(x, y);
    if (b) { action(b); return; }
    if (texting) {
        int tx0, ty0, tx1, ty1; an_bounds(&cur, &tx0, &ty0, &tx1, &ty1);
        end_text(1);
    }
    int h = handle_at(x, y);
    if (h >= 0) { drag = DR_HANDLE; dragH = h; dx0 = x; dy0 = y; ox0 = sx0; oy0 = sy0; ox1 = sx1; oy1 = sy1; return; }
    if (hasSel && tool >= 0 && !gif) {
        memset(&cur, 0, sizeof cur);
        cur.type = tool; cur.color = PAL[colIdx]; cur.size = sizeIdx;
        cur.x0 = cur.x1 = x; cur.y0 = cur.y1 = y;
        if (tool == AN_MARK && colIdx == 0) cur.color = PAL[1];
        if (tool == AN_TEXT) { texting = 1; return; }
        if (tool == AN_STEP) { cur.num = next_step(); ed_add(&cur); return; }
        if (tool == AN_PEN) { cur.pts = malloc(sizeof(int16_t) * 2 * AN_MAXPTS); cur.pts[0] = (int16_t)x; cur.pts[1] = (int16_t)y; cur.npts = 1; }
        drawing = 1; drag = DR_DRAW; return;
    }
    if (in_sel(x, y) && gif != 2) { drag = DR_MOVE; dx0 = x; dy0 = y; ox0 = sx0; oy0 = sy0; ox1 = sx1; oy1 = sy1; return; }
    if (gif == 2) return;
    drag = DR_NEW; dx0 = x; dy0 = y; moved = 0;
}
void ed_mouse_up(int x, int y) {
    mx = x; my = y;
    if (drag == DR_NEW && !moved) {
        int w = win_at(x, y);
        Rc r = w >= 0 ? wins[w] : mons[mon_at(x, y)];
        set_sel(r.x, r.y, r.x + r.w, r.y + r.h);
        selT = now;
    } else if (drag == DR_NEW) selT = now;
    if (drag == DR_DRAW && drawing) { drawing = 0; commit(); }
    drag = DR_NONE;
    hoverBtn = btn_at(x, y);
}
void ed_dblclick(int x, int y) {
    if (in_sel(x, y) && tool < 0 && !texting) state = gif ? ED_REC : ED_DONE;
}
void ed_wheel(int d) {
    if (texting || tool >= 0) { sizeIdx = iclamp(sizeIdx + (d > 0 ? 1 : -1), 0, 2); if (texting) cur.size = sizeIdx; }
}
void ed_key(int vk, int ctrl, int shift) {
    if (texting) {
        if (vk == 27) end_text(0);
        else if (vk == 13 && !shift) end_text(1);
        return;
    }
    if (vk == 27) { if (drawing) { drawing = 0; drag = DR_NONE; free_ann(&cur); return; } state = ED_CANCEL; return; }
    if (vk == 13) { if (hasSel) state = gif ? ED_REC : ED_DONE; return; }
    if (ctrl) {
        if (vk == 'Z' && shift) redo();
        else if (vk == 'Z') undo();
        else if (vk == 'Y') redo();
        else if (vk == 'C' && hasSel && !gif) state = ED_COPY;
        else if (vk == 'S' && hasSel && !gif) state = shift ? ED_SAVEAS : ED_SAVE;
        else if (vk == 'A') { Rc m = mons[mon_at(mx, my)]; set_sel(m.x, m.y, m.x + m.w, m.y + m.h); selT = now; }
        return;
    }
    if (vk == 'C' && mx >= 0 && my >= 0 && mx < scr.w && my < scr.h) {
        pickCol = comp.px[(size_t)my * comp.w + mx] & 0xFFFFFF; pickPending = 1;
        wchar_t s[64]; swprintf(s, 64, L"#%06X %ls", pickCol, T(S_ED_COPIED)); flash(s);
        return;
    }
    if (hasSel && vk >= 0x25 && vk <= 0x28 && gif != 2) {
        int ddx = vk == 0x25 ? -1 : vk == 0x27 ? 1 : 0, ddy = vk == 0x26 ? -1 : vk == 0x28 ? 1 : 0;
        if (shift) set_sel(sx0, sy0, sx1 + ddx, sy1 + ddy);
        else if (sx0 + ddx >= 0 && sx1 + ddx <= scr.w && sy0 + ddy >= 0 && sy1 + ddy <= scr.h) { sx0 += ddx; sx1 += ddx; sy0 += ddy; sy1 += ddy; }
        return;
    }
    if (gif) return;
    for (int i = 0; i < 9; i++) if (vk == TOOL_KEYS[i] && hasSel) { tool = tool == TOOLS[i] ? -1 : TOOLS[i]; return; }
    if (vk == 'V' || vk == ' ') { tool = -1; return; }
    if (vk >= '1' && vk <= '6') { colIdx = vk - '1'; return; }
    if (vk == 0xDB) sizeIdx = imax(sizeIdx - 1, 0);
    if (vk == 0xDD) sizeIdx = imin(sizeIdx + 1, 2);
    if (vk == 0x2E || vk == 8) undo();
}
void ed_char(unsigned c) {
    if (!texting) return;
    int n = (int)wcslen(cur.text);
    if (c == 8) { if (n) cur.text[n - 1] = 0; return; }
    if (c == 13) { if (n < 126) { cur.text[n] = L'\n'; cur.text[n + 1] = 0; } return; }
    if (c < 32 || c == 127) return;
    if (n < 126) { cur.text[n] = (wchar_t)c; cur.text[n + 1] = 0; }
}

int ed_cursor(void) {
    if (drag == DR_MOVE) return CUR_MOVE;
    if (drag == DR_NEW || drag == DR_DRAW) return CUR_CROSS;
    int h = drag == DR_HANDLE ? dragH : handle_at(mx, my);
    if (h >= 0) return h == 0 || h == 4 ? CUR_NWSE : h == 2 || h == 6 ? CUR_NESW : h == 1 || h == 5 ? CUR_NS : CUR_WE;
    if (btn_at(mx, my)) return CUR_HAND;
    if (texting || (tool == AN_TEXT && in_sel(mx, my))) return CUR_IBEAM;
    if (tool >= 0 && hasSel) return CUR_CROSS;
    if (in_sel(mx, my) && gif != 2) return CUR_MOVE;
    return CUR_CROSS;
}

static void chip(int x, int y, const wchar_t *s, int sc, uint32_t fg, uint32_t bg) {
    int w = g_textw(s, sc) + 8 * us, h = 7 * sc + 8 * us;
    g_fill(x, y, w, h, bg);
    g_rect(x, y, w, h, us, fg);
    g_text(x + 4 * us, y + 4 * us, s, sc, fg);
}
static void addbtn(int x, int y, int w, int h, int id) { if (nbtn < 40) btns[nbtn++] = (Btn){x, y, w, h, id}; }

static const Icon *tool_icon(int i) {
    static const Icon *ic[9] = {&IC_ARROWD, &IC_BOX, &IC_OVAL, &IC_LINE, &IC_PEN, &IC_MARK, &IC_BLUR, &IC_TEXT, &IC_STEP};
    return ic[i];
}
static const int TOOL_S[9] = {S_TOOL_ARROW, S_TOOL_RECT, S_TOOL_ELLIPSE, S_TOOL_LINE, S_TOOL_PEN, S_TOOL_MARK, S_TOOL_BLUR, S_TOOL_TEXT, S_TOOL_STEP};

static void toolbar(void) {
    nbtn = 0;
    int B = 30 * us, H = 34 * us, sep = 8 * us, pad = 4 * us;
    int n = gif ? 0 : 9 + 6 + 3 + 2 + 4;
    int w = gif ? 0 : n * B + 4 * sep + pad * 2;
    int recW = 0;
    if (gif) { recW = g_textw(T(S_ED_REC), 2 * us) + 40 * us; w = pad * 2 + recW + 6 * us + B; }
    Rc m = mons[mon_at((sx0 + sx1) / 2, (sy0 + sy1) / 2)];
    int x = sx1 - w, y = sy1 + 8 * us;
    if (y + H > m.y + m.h) y = sy0 - H - 8 * us;
    if (y < m.y) y = sy1 - H - 8 * us;
    if (x < m.x) x = m.x + 4 * us;
    if (x + w > m.x + m.w) x = m.x + m.w - w - 4 * us;
    tbx = x; tby = y; tbw = w; tbh = H;
    g_fillch(x, y, w, H, 4 * us, C_PAN);
    g_framech(x, y, w, H, 2 * us, 4 * us, C_OR);
    int bx = x + pad, by = y + 2 * us, bh = H - 4 * us;
    if (gif) {
        int hv = hoverBtn == B_REC;
        g_fill(bx, by + us, recW, bh - 2 * us, hv ? 0x6A1A10 : 0x3A0B07);
        int r0 = (int)(now * 2) & 1;
        g_icon(bx + 8 * us, by + (bh - 9 * 2 * us) / 2 + us, &IC_REC, 2 * us, r0 ? C_RED : 0xC02A1E);
        g_text(bx + 30 * us, by + (bh - 14 * us) / 2 + us, T(S_ED_REC), 2 * us, C_RED);
        addbtn(bx, by, recW, bh, B_REC);
        bx += recW + 6 * us;
        int hc = hoverBtn == B_CLOSE;
        if (hc) g_fill(bx, by + us, B, bh - 2 * us, C_ORDD);
        g_icon(bx + (B - 18 * us) / 2, by + (bh - 18 * us) / 2 + us, &IC_CLOSE, 2 * us, C_OR);
        addbtn(bx, by, B, bh, B_CLOSE);
        return;
    }
    for (int i = 0; i < 9; i++) {
        int on = tool == TOOLS[i], hv = hoverBtn == B_TOOL0 + i;
        if (on) g_fill(bx + us, by + us, B - 2 * us, bh - 2 * us, C_OR);
        else if (hv) g_fill(bx + us, by + us, B - 2 * us, bh - 2 * us, C_ORDD);
        g_icon(bx + (B - 18 * us) / 2, by + (bh - 18 * us) / 2, tool_icon(i), 2 * us, on ? C_PAN : hv ? C_ORL : C_OR);
        addbtn(bx, by, B, bh, B_TOOL0 + i);
        bx += B;
    }
    g_fill(bx + sep / 2 - us / 2, by + 6 * us, us, bh - 12 * us, C_ORDD); bx += sep;
    for (int i = 0; i < 6; i++) {
        int on = colIdx == i, hv = hoverBtn == B_COL0 + i, s = 14 * us;
        int cx = bx + (B - s) / 2, cy = by + (bh - s) / 2;
        if (on) g_rect(cx - 3 * us, cy - 3 * us, s + 6 * us, s + 6 * us, us, 0xFFFFFF);
        else if (hv) g_rect(cx - 3 * us, cy - 3 * us, s + 6 * us, s + 6 * us, us, C_ORD);
        g_fill(cx, cy, s, s, PAL[i]);
        g_rect(cx, cy, s, s, us, 0x000000);
        addbtn(bx, by, B, bh, B_COL0 + i);
        bx += B;
    }
    g_fill(bx + sep / 2 - us / 2, by + 6 * us, us, bh - 12 * us, C_ORDD); bx += sep;
    for (int i = 0; i < 3; i++) {
        int on = sizeIdx == i, hv = hoverBtn == B_SZ0 + i, r = (2 + i * 2) * us;
        if (on) g_fill(bx + us, by + us, B - 2 * us, bh - 2 * us, C_ORDD);
        uint32_t c = on ? C_ORL : hv ? C_OR : C_ORD;
        int cx = bx + B / 2, cy = by + bh / 2;
        for (int j = -r; j <= r; j++) { int hw = (int)sqrt((double)r * r - j * j); g_fill(cx - hw, cy + j, hw * 2 + 1, 1, c); }
        addbtn(bx, by, B, bh, B_SZ0 + i);
        bx += B;
    }
    g_fill(bx + sep / 2 - us / 2, by + 6 * us, us, bh - 12 * us, C_ORDD); bx += sep;
    const Icon *ai[6] = {&IC_UNDO, &IC_REDO, &IC_PIN, &IC_SAVE, &IC_COPY, &IC_CLOSE};
    int ids[6] = {B_UNDO, B_REDO, B_PIN, B_SAVE, B_COPY, B_CLOSE};
    for (int i = 0; i < 6; i++) {
        if (i == 2) { g_fill(bx + sep / 2 - us / 2, by + 6 * us, us, bh - 12 * us, C_ORDD); bx += sep; }
        int hv = hoverBtn == ids[i];
        int dis = (i == 0 && !nann && !texting) || (i == 1 && nann >= ntot);
        uint32_t c = dis ? C_ORDD : i == 4 ? C_GRN : i == 5 && hv ? C_RED : hv ? C_ORL : C_OR;
        if (hv && !dis) g_fill(bx + us, by + us, B - 2 * us, bh - 2 * us, i == 4 ? 0x0E3A14 : C_ORDD);
        g_icon(bx + (B - 18 * us) / 2, by + (bh - 18 * us) / 2, ai[i], 2 * us, c);
        addbtn(bx, by, B, bh, ids[i]);
        bx += B;
    }
    if (hoverBtn) {
        const wchar_t *tip = NULL; wchar_t tb[64];
        int id = hoverBtn;
        if (id >= B_TOOL0 && id < B_TOOL0 + 9) { swprintf(tb, 64, L"%ls  %lc", T(TOOL_S[id - B_TOOL0]), (wchar_t)TOOL_KEYS[id - B_TOOL0]); tip = tb; }
        else if (id >= B_COL0 && id < B_COL0 + 6) { swprintf(tb, 64, L"%ls  %d", T(S_ED_COLOR), id - B_COL0 + 1); tip = tb; }
        else if (id == B_UNDO) tip = L"CTRL+Z"; else if (id == B_REDO) tip = L"CTRL+Y";
        else if (id == B_PIN) tip = T(S_ACT_PIN);
        else if (id == B_SAVE) { swprintf(tb, 64, L"%ls  CTRL+S", T(S_ACT_SAVE)); tip = tb; }
        else if (id == B_COPY) { swprintf(tb, 64, L"%ls  CTRL+C", T(S_ACT_COPY)); tip = tb; }
        else if (id == B_CLOSE) { swprintf(tb, 64, L"%ls  ESC", T(S_ACT_CLOSE)); tip = tb; }
        if (tip) {
            int bxx = 0; for (int i = 0; i < nbtn; i++) if (btns[i].id == id) bxx = btns[i].x;
            int tw = g_textw(tip, us) + 8 * us, ty = tby < sy0 ? tby - 18 * us : tby + H + 4 * us;
            if (ty + 16 * us > scr.h) ty = tby - 18 * us;
            chip(iclamp(bxx, 0, scr.w - tw), ty, tip, us, C_OR, C_PAN);
        }
    }
}

static void magnifier(void) {
    if (mx < 0 || my < 0 || mx >= scr.w || my >= scr.h) return;
    int N = 11, Z = 8 * us, S = N * Z;
    int x = mx + 24 * us, y = my + 24 * us;
    Rc m = mons[mon_at(mx, my)];
    if (x + S + 4 * us > m.x + m.w) x = mx - 24 * us - S;
    if (y + S + 34 * us > m.y + m.h) y = my - 24 * us - S - 30 * us;
    g_fill(x - 3 * us, y - 3 * us, S + 6 * us, S + 6 * us, C_PAN);
    for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) {
        int px = mx - N / 2 + i, py = my - N / 2 + j;
        uint32_t c = px >= 0 && py >= 0 && px < scr.w && py < scr.h ? comp.px[(size_t)py * comp.w + px] : 0x000000;
        g_fill(x + i * Z, y + j * Z, Z, Z, c);
    }
    int a = G.a; G.a = 70;
    for (int k = 1; k < N; k++) { g_fill(x + k * Z, y, 1, S, 0x000000); g_fill(x, y + k * Z, S, 1, 0x000000); }
    G.a = a;
    g_rect(x + (N / 2) * Z - us, y + (N / 2) * Z - us, Z + 2 * us, Z + 2 * us, us, 0xFFFFFF);
    g_rect(x + (N / 2) * Z - 2 * us, y + (N / 2) * Z - 2 * us, Z + 4 * us, Z + 4 * us, us, 0x000000);
    g_framech(x - 3 * us, y - 3 * us, S + 6 * us, S + 6 * us, 2 * us, 3 * us, C_OR);
    uint32_t c = comp.px[(size_t)my * comp.w + mx] & 0xFFFFFF;
    wchar_t s[48];
    swprintf(s, 48, L"%d,%d", mx - m.x, my - m.y);
    int ty = y + S + 6 * us;
    g_fill(x - 3 * us, ty, S + 6 * us, 26 * us, C_PAN);
    g_rect(x - 3 * us, ty, S + 6 * us, 26 * us, us, C_ORD);
    g_text(x + 2 * us, ty + 4 * us, s, us, C_OR);
    swprintf(s, 48, L"#%06X", c);
    g_fill(x + 2 * us, ty + 15 * us, 7 * us, 7 * us, c);
    g_rect(x + 2 * us, ty + 15 * us, 7 * us, 7 * us, us, C_ORD);
    g_text(x + 12 * us, ty + 15 * us, s, us, C_ORL);
}

static void copy_rows(Img *v, const Img *src, int x0, int y0, int x1, int y1) {
    x0 = imax(x0, 0); y0 = imax(y0, 0); x1 = imin(x1, v->w); y1 = imin(y1, v->h);
    if (x1 <= x0) return;
    for (int y = y0; y < y1; y++) memcpy(v->px + (size_t)y * v->w + x0, src->px + (size_t)y * src->w + x0, sizeof(uint32_t) * (x1 - x0));
}

void ed_frame(Img *v, double t) {
    now = t; viewp = v;
    memcpy(v->px, dimg.px, sizeof(uint32_t) * (size_t)v->w * v->h);
    g_init(v->px, v->w, v->h);
    G.a = 256; G.ox = G.oy = 0;
    if (!hasSel) {
        if (drag == DR_NONE && hoverWin >= 0) {
            Rc r = wins[hoverWin];
            copy_rows(v, &comp, r.x, r.y, r.x + r.w, r.y + r.h);
            int ph = (int)(t * 30);
            g_hdash(r.x, r.y, r.w, 2 * us, 6 * us, 4 * us, ph, C_OR); g_hdash(r.x, r.y + r.h - 2 * us, r.w, 2 * us, 6 * us, 4 * us, -ph, C_OR);
            g_vdash(r.x, r.y, r.h, 2 * us, 6 * us, 4 * us, -ph, C_OR); g_vdash(r.x + r.w - 2 * us, r.y, r.h, 2 * us, 6 * us, 4 * us, ph, C_OR);
            wchar_t s[40]; swprintf(s, 40, L"%d x %d", r.w, r.h);
            chip(r.x + 4 * us, r.y + 4 * us, s, us, C_OR, C_PAN);
        }
        if (mx >= 0) {
            int a = G.a; G.a = 110;
            g_fill(0, my, v->w, us, C_OR); g_fill(mx, 0, us, v->h, C_OR);
            G.a = a;
        }
        Rc m = mons[mon_at(mx < 0 ? 0 : mx, my < 0 ? 0 : my)];
        const wchar_t *h = T(gif ? S_ED_HINT_GIF : S_ED_HINT_SEL);
        int sc = 2 * us, w = g_textw(h, sc) + 48 * us;
        int hx = m.x + (m.w - w) / 2, hy = m.y + 24 * us;
        g_fillch(hx, hy, w, 36 * us, 4 * us, C_PAN);
        g_framech(hx, hy, w, 36 * us, 2 * us, 4 * us, C_OR);
        g_icon(hx + 10 * us, hy + 9 * us, gif ? &IC_REC : &IC_CROP, 2 * us, gif ? C_RED : C_OR);
        g_text(hx + 38 * us, hy + 11 * us, h, sc, C_OR);
        const wchar_t *tips = T(S_ED_TIPS);
        g_textc(m.x + m.w / 2, hy + 44 * us, tips, us, C_ORD);
        magnifier();
    } else {
        copy_rows(v, &comp, sx0, sy0, sx1, sy1);
        if (drawing) {
            Canvas sv = G;
            an_render(v, &comp, &cur, 0, 0);
            G = sv;
            if (cur.type != AN_PEN && cur.type != AN_MARK && cur.type != AN_BLUR) (void)0;
        }
        if (texting) {
            an_render(v, &comp, &cur, 0, 0);
            int sc = cur.size + 2, lines = 0, lastw = 0;
            const wchar_t *p = cur.text, *ls = p;
            for (; *p; p++) if (*p == L'\n') { lines++; ls = p + 1; }
            wchar_t lb[130]; wcsncpy(lb, ls, 129); lb[129] = 0;
            lastw = g_textw(lb, sc);
            int cx = cur.x0 + lastw + (lb[0] ? 2 : 0), cy = cur.y0 + lines * 9 * sc;
            if (((int)(t * 2.4)) & 1) g_fill(cx, cy - sc, sc, 9 * sc, cur.color);
            int a = G.a; G.a = 90; g_rect(cur.x0 - 4, cur.y0 - 4 - sc, imax(lastw, 40) + 12, (lines + 1) * 9 * sc + 8, 1, C_OR); G.a = a;
        }
        if (dimg.px && v->h > 0) {
            int ph = (int)(t * 24);
            uint32_t fc = gif ? C_RED : C_OR;
            int w = sx1 - sx0, h = sy1 - sy0;
            g_hdash(sx0 - us, sy0 - us, w + 2 * us, us, 6 * us, 4 * us, ph, fc); g_hdash(sx0 - us, sy1, w + 2 * us, us, 6 * us, 4 * us, -ph, fc);
            g_vdash(sx0 - us, sy0 - us, h + 2 * us, us, 6 * us, 4 * us, -ph, fc); g_vdash(sx1, sy0 - us, h + 2 * us, us, 6 * us, 4 * us, ph, fc);
            if (gif != 2) {
                int hx[8] = {sx0, (sx0 + sx1) / 2, sx1, sx1, sx1, (sx0 + sx1) / 2, sx0, sx0};
                int hy[8] = {sy0, sy0, sy0, (sy0 + sy1) / 2, sy1, sy1, sy1, (sy0 + sy1) / 2};
                int hs = 4 * us;
                for (int k = 0; k < 8; k++) { g_fill(hx[k] - hs - us, hy[k] - hs - us, hs * 2 + 2 * us, hs * 2 + 2 * us, 0x000000); g_fill(hx[k] - hs, hy[k] - hs, hs * 2, hs * 2, fc); }
            }
            wchar_t s[40]; swprintf(s, 40, L"%d x %d", w, h);
            int cy = sy0 - 20 * us; if (cy < 0) cy = sy0 + 6 * us;
            chip(sx0, cy, s, us, fc, C_PAN);
            if (drag == DR_NONE || drag == DR_DRAW) toolbar(); else nbtn = 0;
            if (drag == DR_NEW || drag == DR_HANDLE) magnifier();
        }
    }
    if (t - msgT < 1.6) {
        Rc m = mons[mon_at(mx < 0 ? 0 : mx, my < 0 ? 0 : my)];
        int w = g_textw(msg, 2 * us) + 24 * us, x = m.x + (m.w - w) / 2, y = m.y + m.h / 2 - 20 * us;
        int a = G.a; G.a = t - msgT > 1.2 ? (int)(256 * (1.6 - (t - msgT)) / 0.4) : 256;
        g_fillch(x, y, w, 34 * us, 4 * us, C_PAN);
        g_framech(x, y, w, 34 * us, 2 * us, 4 * us, C_GRN);
        g_text(x + 12 * us, y + 10 * us, msg, 2 * us, C_GRN);
        G.a = a;
    }
    (void)selT;
}
