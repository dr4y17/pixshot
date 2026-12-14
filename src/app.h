#pragma once
#include <stdint.h>
#include <wchar.h>

#define APP_NAME    L"PIXSHOT"
#define APP_VERSION L"1.0.0"

#define WIN_W   860
#define WIN_H0  540
#define LOGS_H  236

#define MAX_HIST 48
#define TH_W 96
#define TH_H 60

typedef struct {
    wchar_t path[520]; wchar_t name[128];
    int w, h, kind, ok, thumbOk; uint64_t bytes;
    uint32_t thumb[TH_W * TH_H];
} Shot;

enum { ST_INFO, ST_OK, ST_WARN, ST_ERR };
enum { CAP_REGION, CAP_FULL, CAP_GIF };
enum { K_PNG, K_GIF };
enum { REC_OFF, REC_ON, REC_ENC };
enum { HK_PRTSC, HK_CTRLSHIFT, HK_ALTSHIFT, HK_COUNT, HK_CUSTOM = HK_COUNT };

typedef struct {
    int lang, sound, copyAfter, saveAfter, cursor, toTray, autostart, hotkey, hotkeyOk, delay, hkMod, hkVk, hkRec;
    wchar_t saveDir[520];
    Shot hist[MAX_HIST]; int nhist;
    uint8_t lastThumb[64][128]; int lastOk, lastW, lastH, lastAct; double lastT;
    volatile int rec; double recT0; volatile int recFrames; int recW, recH; volatile int encDone, encTotal;
    double cdEnd; int cdMode;
    wchar_t status[256]; int statusKind; double statusT;
    double shotFlashT;
} App;

extern App A;

void log_add(const wchar_t *tag, const wchar_t *fmt, ...);
int  log_count(void);
const wchar_t *log_line(int i);

void plat_minimize(void);
void plat_close(void);
void plat_capture(int mode);
void plat_stop_record(void);
void plat_pick_dir(void);
void plat_open_dir(const wchar_t *dir);
void plat_open_file(const wchar_t *path);
void plat_show_file(const wchar_t *path);
void plat_copy_shot(int i);
void plat_open_log(void);
void plat_save_settings(void);
void plat_beep(int kind);
void plat_set_hotkey(int idx);
void plat_hk_record(int on);
const wchar_t *hk_custom_name(int mode);
void plat_set_autostart(int on);
const wchar_t *hotkey_name(int idx, int mode);

void ui_init(void);
void ui_frame(double t, double dt, int h);
int  ui_hit(int x, int y);
void ui_mouse_move(int x, int y);
void ui_mouse_down(int x, int y);
void ui_mouse_up(int x, int y);
void ui_wheel(int delta);
void ui_key(int vk);
void ui_set_status(int kind, const wchar_t *fmt, ...);
void ui_shot_done(int ok);
int  ui_logs_open(void);
double ui_logs_anim(void);

enum {
    S_TAB_CAP, S_TAB_HIST, S_TAB_OPT,
    S_REGION, S_FULL, S_GIF, S_DELAY, S_SEC, S_OFF,
    S_SHOOT, S_STOP_REC, S_OPEN_FOLDER, S_LOGS, S_OPEN_LOG,
    S_HIST_EMPTY, S_OPT_DIR, S_OPT_CHANGE, S_OPT_OPEN, S_OPT_HOTKEY, S_OPT_AFTER, S_OPT_COPY, S_OPT_SAVE,
    S_OPT_CURSOR, S_OPT_TRAY, S_OPT_AUTO, S_OPT_SOUND, S_OPT_LANG, S_HK_TAKEN, S_HK_PRESS, S_HK_SET, S_HK_BAD,
    S_LCD_READY, S_LCD_SAVED, S_LCD_COPIED, S_LCD_REC, S_LCD_ENC, S_LCD_ERR,
    S_ST_READY, S_ST_SAVED, S_ST_COPIED, S_ST_SAVED_COPIED, S_ST_CANCEL, S_ST_REC, S_ST_ENC, S_ST_GIF_SAVED, S_ST_ERR_SAVE, S_ST_TRAY,
    S_ED_HINT_SEL, S_ED_HINT_GIF, S_ED_COLOR, S_ED_COPIED, S_ED_REC, S_ED_TIPS,
    S_TOOL_ARROW, S_TOOL_RECT, S_TOOL_ELLIPSE, S_TOOL_LINE, S_TOOL_PEN, S_TOOL_MARK, S_TOOL_BLUR, S_TOOL_TEXT, S_TOOL_STEP,
    S_ACT_UNDO, S_ACT_REDO, S_ACT_PIN, S_ACT_SAVE, S_ACT_COPY, S_ACT_CLOSE, S_ACT_SAVEAS,
    S_TOAST_COPIED, S_TOAST_SAVED, S_TOAST_GIF, S_TRAY_SHOT, S_TRAY_FULL, S_TRAY_GIF, S_TRAY_OPEN, S_TRAY_EXIT,
    S_REC_STOP, S_COUNT
};
const wchar_t *T(int id);
#define L3(ru, en, zh) (A.lang == 2 ? (zh) : A.lang == 1 ? (en) : (ru))
void ui_ready(void);
void ui_tab(int t);
void toast_draw(uint32_t *px, int w, int h, double t, const Shot *s, const wchar_t *title);
void recbar_draw(uint32_t *px, int w, int h, double t, int hover);
int  recbar_width(void);
void lcd_set_thumb(const uint32_t *px, int w, int h, int stride);
void make_thumb(const uint32_t *px, int w, int h, int stride, uint32_t *out);
